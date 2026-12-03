"""Blueprint pengiriman firmware OTA AquaSmart (DRAFT — siap deploy, belum live).

Desain hybrid yang disepakati 3 Des 2026:
- GitHub Actions compile sketch -> Release berisi firmware.bin + manifest.json
  (sumber kebenaran versi).
- Backend ini yang menyajikan manifest + .bin ke perangkat, supaya ada
  kontrol per-perangkat: pilot dulu, soak 14 hari, baru fleet; perangkat yang
  lagi alert kritis bisa ditunda; versi tiap perangkat terlacak; changelog
  berbahasa Indonesia tampil di dashboard.

Cara pasang (lihat backend/README.md):
  from backend.firmware_delivery import firmware_bp, init_firmware_delivery
  app.register_blueprint(firmware_bp)
  init_firmware_delivery(app)   # wajib: tanpa ini endpoint 503 (fail-closed)

Endpoint:
  GET  /api/firmware/manifest?device_id=..&fw=..
  GET  /api/firmware/bin/<version>
  POST /api/firmware/report   {device_id, fw_version, event, version, ...}
  GET  /api/firmware/status   (untuk kartu laporan di dashboard)

Keamanan: manifest + .bin HANYA dilayani kalau X-Device-Key valid — validasi
disambungkan lewat init_firmware_delivery(validate_device_key=...), memakai
fungsi yang sama dengan endpoint telemetri. Tanpa validator, endpoint 503.
"""
import json
import os
import time
import urllib.request
from datetime import datetime, timedelta, timezone

from flask import Blueprint, current_app, jsonify, request, send_file

firmware_bp = Blueprint("firmware", __name__, url_prefix="/api/firmware")

# Changelog bahasa sederhana untuk petani — tampil di dashboard, bukan istilah teknis.
CHANGELOG = {
    # "1.1.0": "Perangkat sekarang bisa diperbarui sendiri lewat internet. Tidak ada yang berubah di cara pakai.",
}

PILOT_DEVICES_DEFAULT = {"AQS-KOLAM-01"}
SOAK_DAYS_DEFAULT = 14

_state = {"validate_device_key": None, "manifest_cache": None, "manifest_at": 0.0}


def init_firmware_delivery(app, validate_device_key=None):
    """Sambungkan validator kunci perangkat (fungsi yang sama dengan telemetri).

    validate_device_key(device_id, key) -> bool. Wajib diisi; kalau None,
    semua endpoint firmware menjawab 503.
    """
    _state["validate_device_key"] = validate_device_key


def _cfg(key, default):
    return os.environ.get(key, default)


def _firmware_dir():
    d = _cfg("FIRMWARE_DIR", "/data/firmware")
    os.makedirs(d, exist_ok=True)
    return d


def _pilot_devices():
    return {x.strip() for x in _cfg("PILOT_DEVICES", "AQS-KOLAM-01").split(",") if x.strip()}


def _soak_days():
    try:
        return int(_cfg("SOAK_DAYS", str(SOAK_DAYS_DEFAULT)))
    except ValueError:
        return SOAK_DAYS_DEFAULT


def _require_device():
    """(device_id, key) dari request; 401 kalau kunci tidak valid, 503 kalau
    validator belum disambungkan (fail-closed)."""
    validator = _state["validate_device_key"]
    if validator is None:
        return None, (jsonify({"error": "firmware auth belum dikonfigurasi"}), 503)
    device_id = request.args.get("device_id") or (request.get_json(silent=True) or {}).get("device_id")
    key = request.headers.get("X-Device-Key", "")
    if not device_id or not validator(device_id, key):
        return None, (jsonify({"error": "unauthorized"}), 401)
    return device_id, None


def _github_manifest():
    """Ambil manifest release terbaru dari GitHub (cache 1 jam di memori)."""
    now = time.time()
    if _state["manifest_cache"] and now - _state["manifest_at"] < 3600:
        return _state["manifest_cache"]
    repo = _cfg("GITHUB_REPO", "dibe311/aquasmart")
    api_url = f"https://api.github.com/repos/{repo}/releases/latest"
    req = urllib.request.Request(api_url, headers={"Accept": "application/vnd.github+json",
                                                  "User-Agent": "aquasmart-backend"})
    with urllib.request.urlopen(req, timeout=15) as r:
        release = json.load(r)
    manifest_url = None
    for asset in release.get("assets", []):
        if asset.get("name") == "manifest.json":
            manifest_url = asset.get("browser_download_url")
    if not manifest_url:
        raise RuntimeError("release terbaru tidak punya manifest.json")
    with urllib.request.urlopen(manifest_url, timeout=30) as r:
        manifest = json.load(r)
    manifest["_released_at"] = release.get("published_at")
    _state["manifest_cache"] = manifest
    _state["manifest_at"] = now
    return manifest


def _bin_path(version):
    return os.path.join(_firmware_dir(), version, "firmware.bin")


def _ensure_bin(version):
    """Pastikan .bin versi itu ada di disk; kalau belum, unduh dari GitHub Release."""
    path = _bin_path(version)
    if os.path.exists(path):
        return path
    repo = _cfg("GITHUB_REPO", "dibe311/aquasmart")
    url = f"https://github.com/{repo}/releases/download/v{version}/firmware.bin"
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    req = urllib.request.Request(url, headers={"User-Agent": "aquasmart-backend"})
    with urllib.request.urlopen(req, timeout=120) as r, open(tmp, "wb") as f:
        while True:
            chunk = r.read(65536)
            if not chunk:
                break
            f.write(chunk)
    os.replace(tmp, path)
    return path


@firmware_bp.get("/manifest")
def manifest():
    device_id, err = _require_device()
    if err:
        return err
    try:
        m = _github_manifest()
    except Exception as e:  # noqa: BLE001 — perangkat hanya butuh jawaban yang jujur
        current_app.logger.warning("gagal ambil manifest GitHub: %s", e)
        return jsonify({"error": "manifest tidak tersedia"}), 502
    latest = dict(m.get("latest") or {})
    stable = dict(m.get("stable") or {})
    if not latest.get("version"):
        return jsonify({"error": "manifest rusak"}), 502
    # Rollout: pilot langsung dapat versi baru; fleet menunggu masa soak.
    group = "pilot" if device_id in _pilot_devices() else "fleet"
    available_at = None
    if group == "fleet":
        released = m.get("_released_at")
        if released:
            try:
                rel_dt = datetime.fromisoformat(released.replace("Z", "+00:00"))
                available_at = (rel_dt + timedelta(days=_soak_days())).isoformat()
                if datetime.now(timezone.utc) < rel_dt + timedelta(days=_soak_days()):
                    latest = dict(stable)  # selama soak, fleet tetap di stable
            except ValueError:
                pass
    # Tulis ulang URL .bin ke backend sendiri (perangkat tidak kena redirect GitHub).
    for entry in (latest, stable):
        if entry.get("version"):
            entry["url"] = (
                request.host_url.rstrip("/") + f"/api/firmware/bin/{entry['version']}"
            )
    out = {
        "board": m.get("board", "esp32"),
        "latest": latest,
        "stable": stable,
        "rollout": {"group": group, "available_at": available_at},
        "changelog": CHANGELOG.get(latest.get("version", ""), ""),
    }
    return jsonify(out)


@firmware_bp.get("/bin/<version>")
def firmware_bin(version):
    device_id, err = _require_device()
    if err:
        return err
    if not all(c.isalnum() or c in ".-" for c in version):
        return jsonify({"error": "versi tidak valid"}), 400
    try:
        path = _ensure_bin(version)
    except Exception as e:  # noqa: BLE001
        current_app.logger.warning("gagal ambil .bin %s: %s", version, e)
        return jsonify({"error": ".bin tidak tersedia"}), 502
    return send_file(path, mimetype="application/octet-stream",
                     as_attachment=True, download_name="firmware.bin")


@firmware_bp.post("/report")
def firmware_report():
    device_id, err = _require_device()
    if err:
        return err
    data = request.get_json(silent=True) or {}
    record = {
        "ts": datetime.now(timezone.utc).isoformat(),
        "device_id": device_id,
        "fw_version": data.get("fw_version"),
        "event": data.get("event"),
        "version": data.get("version"),
        "pending": data.get("pending"),
        "attempts": data.get("attempts"),
    }
    # TODO: pindahkan ke tabel firmware_reports di Postgres (saat ini JSONL).
    log_path = os.path.join(_firmware_dir(), "reports.jsonl")
    with open(log_path, "a") as f:
        f.write(json.dumps(record) + "\n")
    current_app.logger.info("laporan firmware: %s", record)
    return jsonify({"ok": True})


@firmware_bp.get("/status")
def firmware_status():
    """Ringkasan laporan terakhir per perangkat — untuk kartu laporan dashboard."""
    log_path = os.path.join(_firmware_dir(), "reports.jsonl")
    last = {}
    try:
        with open(log_path) as f:
            for line in f:
                try:
                    rec = json.loads(line)
                except ValueError:
                    continue
                last[rec.get("device_id", "?")] = rec
    except OSError:
        pass
    return jsonify({"devices": last})
