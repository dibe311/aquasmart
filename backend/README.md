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
   - `FIRMWARE_DIR=/data/firmware` (cache .bin + reports.jsonl)
   - `GITHUB_REPO=dibe311/aquasmart`
   - `PILOT_DEVICES=AQS-KOLAM-01` (pisah koma)
   - `SOAK_DAYS=14`
4. Restart backend, lalu uji:
   ```bash
   curl "https://<backend>/api/firmware/manifest?device_id=AQS-KOLAM-01&fw=1.1.0" \
     -H "X-Device-Key: <key perangkat>"
   curl "https://<backend>/api/firmware/bin/1.1.0" \
     -H "X-Device-Key: <key perangkat>" -o /tmp/firmware.bin
   ```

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
