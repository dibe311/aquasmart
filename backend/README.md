# Backend: pengiriman firmware OTA (draft, belum deploy)

File `firmware_delivery.py` adalah blueprint Flask untuk desain hybrid
(GitHub build -> backend antar). Belum dipasang ke backend live — pasang
dengan langkah di bawah, uji dulu dengan curl, baru umumkan ke perangkat.

## Pasang

1. Salin `firmware_delivery.py` ke repo backend (sejajar `app/`).
2. Di `app/__init__.py` (atau tempat blueprint lain didaftarkan):
   ```python
   from firmware_delivery import firmware_bp, init_firmware_delivery
   app.register_blueprint(firmware_bp)
   # Sambungkan validator kunci perangkat yang SAMA dengan endpoint telemetri:
   init_firmware_delivery(app, validate_device_key=validasi_kunci_milikmu)
   ```
   Tanpa validator, semua endpoint firmware menjawab 503 (fail-closed).
3. Env (di docker-compose / systemd backend):
   - `FIRMWARE_DIR=/data/firmware` (cache .bin + reports.jsonl + cache manifest)
   - `GITHUB_REPO=dibe311/aquasmart`
   - `PILOT_DEVICES=AQS-KOLAM-01` (pisah koma)
   - `SOAK_DAYS=14`
   - `PUBLIC_BASE_URL=https://8080-....instabox.tech` (opsional, tapi sebaiknya
     diset — lihat "Di belakang reverse proxy" di bawah)
   - `FIRMWARE_ADMIN_TOKEN=<isi-token-acak>` (wajib untuk `GET /api/firmware/status`;
     generate dengan `openssl rand -hex 16`, simpan di secret manager / env
     backend, jangan ditulis di repo)
4. Restart backend, lalu uji:
   ```bash
   curl "https://<backend>/api/firmware/manifest?device_id=AQS-KOLAM-01&fw=1.1.0" \
     -H "X-Device-Key: <key perangkat>"
   curl "https://<backend>/api/firmware/bin/1.1.0?device_id=AQS-KOLAM-01" \
     -H "X-Device-Key: <key perangkat>" -o /tmp/firmware.bin
   curl "https://<backend>/api/firmware/status" \
     -H "X-Admin-Token: <isi-token-acak>"
   ```
   Catatan: URL `.bin` di dalam manifest sudah berisi `?device_id=...`
   otomatis — perangkat mengunduh dari URL itu apa adanya, tanpa menambah
   parameter sendiri. Contoh curl `.bin` di atas menyertakan `device_id`
   karena endpoint itu menolak request tanpa device yang valid (401).

## Di belakang reverse proxy

Kalau backend berjalan di belakang reverse proxy (mis. InstaBox), set
`PUBLIC_BASE_URL` ke URL publik backend supaya URL `.bin` di manifest
menunjuk alamat yang benar, bukan host internal. Selain itu pasang ProxyFix
di app supaya `request.host_url` (fallback kalau `PUBLIC_BASE_URL` tidak
diset) membaca host/proto yang benar dari header proxy:

```python
from werkzeug.middleware.proxy_fix import ProxyFix
app.wsgi_app = ProxyFix(app.wsgi_app, x_for=1, x_proto=1, x_host=1)
```

## Promosi stable setelah soak

Stable **tidak naik otomatis**. Alurnya:

1. Release baru (mis. 1.1.1) dibuat: CI memanggil `make_manifest.py` seperti
   biasa — pilot langsung dapat 1.1.1, fleet tetap di stable lama selama
   masa soak (14 hari sejak tanggal rilis di GitHub).
2. Setelah 14 hari dan pilot sehat, promosikan 1.1.1 menjadi stable **saat
   release berikutnya dibuat**: CI memanggil `make_manifest.py` dengan
   `--stable <versi-yang-sudah-lolos-soak>`, contoh:
   ```bash
   python3 tools/make_manifest.py --bin firmware.bin --version 1.1.2 \
     --repo dibe311/aquasmart --prev-manifest manifest-lama.json \
     --stable 1.1.1 --out manifest.json
   ```
   (Opsi `--promote-stable` adalah alias dari `--stable`.)
   Kalau versi yang dipromosikan tidak ditemukan di manifest lama dan bukan
   versi baru, script keluar dengan error — periksa ejaan versinya.
3. Kalau belum ada release berikutnya dan stable harus naik sekarang juga,
   jalankan `make_manifest.py` ulang dengan `--bin` yang sama dan
   `--stable <versi>`, lalu unggah manifest hasilnya sebagai asset release
   (atau commit ke tempat manifest dibaca CI) — intinya satu cara yang sama:
   promosi selalu lewat `make_manifest.py --stable`, bukan edit manifest
   manual.

## Catatan keamanan

- `GET /api/firmware/bin/<version>` hanya melayani versi yang diizinkan
  untuk perangkat itu: stable selalu boleh; latest hanya untuk pilot, atau
  untuk fleet kalau masa soak sudah lewat. Versi lain dijawab 403. Versi
  harus berbentuk `X.Y.Z` (selain itu 400). Hash sha256 `.bin` diverifikasi
  dengan manifest sebelum disimpan di cache.
- `GET /api/firmware/status` butuh header `X-Admin-Token` yang sama dengan
  env `FIRMWARE_ADMIN_TOKEN`. Kalau env belum diset, endpoint menjawab 503;
  token salah dijawab 401.
- Kalau GitHub tidak bisa dihubungi, backend memakai cache manifest terakhir
  yang tersimpan di disk dan menandai respons manifest dengan `"stale": true`.
  Kalau tidak ada cache sama sekali, jawabannya 502.

## Yang belum dikerjakan (TODO)

- Pindahkan `reports.jsonl` ke tabel `firmware_reports` di Postgres.
- Kartu laporan update di dashboard frontend (baca `GET /api/firmware/status`,
  tampilkan changelog bahasa sederhana dari `CHANGELOG`).
- Isi `CHANGELOG` di `firmware_delivery.py` tiap release dengan bahasa
  sederhana untuk petani (contoh: "Perangkat sekarang bisa diperbarui
  sendiri lewat internet. Tidak ada yang berubah di cara pakai.").
- Aturan "tunda update saat alert kritis": cek status alert perangkat di
  `manifest()` sebelum mengembalikan `latest` (saat ini belum ada — perangkat
  tetap menerima versi baru walau ada alert; rollback otomatis tetap jalan
  kalau health check gagal).
