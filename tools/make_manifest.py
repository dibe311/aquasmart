#!/usr/bin/env python3
"""Buat manifest.json OTA AquaSmart dari file .bin hasil compile.

Dipakai workflow .github/workflows/firmware.yml saat release tag v*.
- Hitung md5/sha256/size dari firmware.bin.
- "stable" diambil dari manifest release sebelumnya (bila ada); kalau ini
  release OTA pertama, stable = latest.
- URL .bin mengarah ke asset release GitHub (backend mengambilnya dari sini
  dan menyajikannya ulang ke perangkat — perangkat tidak pernah kena redirect
  GitHub secara langsung).

Pakai: python3 tools/make_manifest.py --bin firmware.bin --version 1.1.0 \
         --repo dibe311/aquasmart --prev-manifest manifest-lama.json \
         --out manifest.json
"""
import argparse
import hashlib
import json
import sys


def sha_file(path, algo):
    h = hashlib.new(algo)
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--prev-manifest", default=None)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    tag = "v" + args.version
    base = f"https://github.com/{args.repo}/releases/download/{tag}"
    latest = {
        "version": args.version,
        "url": base + "/firmware.bin",
        "md5": sha_file(args.bin, "md5"),
        "sha256": sha_file(args.bin, "sha256"),
        "size": __import__("os").path.getsize(args.bin),
    }
    stable = dict(latest)
    if args.prev_manifest:
        try:
            with open(args.prev_manifest) as f:
                prev = json.load(f)
            if isinstance(prev.get("latest"), dict) and prev["latest"].get("version"):
                stable = prev["latest"]
        except (OSError, ValueError) as e:
            print(f"peringatan: manifest lama tidak bisa dibaca ({e}), stable = latest",
                  file=sys.stderr)
    manifest = {"board": "esp32", "latest": latest, "stable": stable}
    with open(args.out, "w") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    print(f"manifest {args.out}: latest={latest['version']} "
          f"stable={stable['version']} size={latest['size']} md5={latest['md5']}")


if __name__ == "__main__":
    main()
