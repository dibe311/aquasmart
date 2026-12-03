# OTA AquaSmart v1.1.0 — Desain

Update firmware lewat udara untuk petani (gaptek): **full otomatis, terjadwal,
plus laporan**. Petani tidak pencet apa-apa. Desain diputuskan 3 Des 2026.

## Alur

1. Edit sketch -> push ke `main`.
2. GitHub Actions compile; saat tag `vX.Y.Z` dibuat, workflow bikin Release
   berisi `firmware.bin` + `manifest.json` (latest + stable, md5, sha256, size).
3. Backend mengambil manifest + `.bin` dari Release dan menyajikannya ke
   perangkat (`backend/firmware_delivery.py`).
4. ESP mengecek manifest **tiap hari jam 03:00 WIB** (+ tiap boot setelah NTP
   sinkron). Ada versi lebih baru (semver, hanya naik) -> download `.bin`,
   MD5 diverifikasi selama penulisan, reboot ke **TRIAL**.
5. TRIAL: health check (WiFi tersambung, heap >= 12.000, suhu DS18B20 terbaca,
   analog 0–3.300 mV). Lolos -> **VALID**. Gagal / crash 3x boot -> otomatis
   **rollback** ke versi stable + versi gagal di-blacklist.
6. Dashboard menampilkan kartu laporan bahasa sederhana
   ("Diperbarui ke v1.1.0 jam 03:12 — yang baru: ...").

## Aturan rollout

- **Pilot dulu**: `AQS-KOLAM-01` (+ 1–2 kolam) langsung dapat versi baru.
- **Soak 14 hari**: fleet baru dapat versi baru setelah 14 hari sejak rilis.
- Selama update **aerator/pompa TETAP NYALA** (safe state AquaSmart) dan
  feeder dijeda. Telemetri jalan terus.
- Backend bisa menunda update untuk perangkat yang sedang alert kritis
  (TODO di blueprint).

## File

| File | Isi |
|---|---|
| `aquasmart_esp32/` | Sketch v1.1.0 (`.ino` + `aqs_*.h`, `aqs_ota.h` baru) |
| `aquasmart_esp32/config.local.h` | `FW_VERSION`, path manifest, jam cek, batas TRIAL |
| `tools/provision_nvs/` | Sketch sekali pakai: tulis WiFi + device key ke NVS via Serial |
| `tools/make_manifest.py` | Generator `manifest.json` untuk CI |
| `.github/workflows/firmware.yml` | CI: compile check + release `.bin` + manifest |
| `backend/firmware_delivery.py` | Blueprint Flask: manifest + `.bin` + rollout + laporan (draft) |

## Kredensial (NVS, bukan di kode)

`config.local.h` di repo hanya berisi placeholder. Kredensial asli
(SSID, password WiFi, device key) ditulis **sekali via USB** dengan sketch
`tools/provision_nvs` (ketik di Serial Monitor, tidak pernah tampil kembali,
tidak pernah lewat chat/git). Firmware CI tidak mengandung kredensial apa pun.

## Batas yang harus diingat

- `.bin` harus muat di slot OTA **1.310.720 byte**. v1.1.0 = 1.214.480 byte
  (92%) — sisa ~94 KB. Jangan tambah library besar tanpa cek ukuran.
- `FW_VERSION` di kode HARUS sama dengan tag release — CI menolak kalau beda.
- Rollback butuh server: kalau firmware baru crash sebelum WiFi tersambung,
  rollback tidak bisa jalan — perangkat harus di-flash ulang via USB.
  (Kelemahan yang sama diakui modul P3; mitigasi: pilot + soak + health check.)
- HC-SR04 sengaja BUKAN gerbang health check (sensornya intermiten) — hanya
  peringatan di log.

## Urutan naik versi (pertama kali)

1. Flash `tools/provision_nvs` via USB, isi SSID/PASS/KEY/ID/API.
2. Flash `aquasmart_esp32` v1.1.0 via USB (bootstrap — v1.0.0 belum punya
   kode OTA, jadi update pertama tidak bisa datang dari udara).
3. Deploy `backend/firmware_delivery.py` ke backend (lihat `backend/README.md`).
4. Cek Serial: `V` (status OTA), `U` (cek update manual).
5. Buat tag `v1.1.0` -> CI bikin Release. Perangkat sudah di v1.1.0 jadi
   tidak download ulang.
6. Bukti OTA: ubah sesuatu kecil -> tag `v1.1.1` -> perangkat pilot
   download sendiri jam 03:00 (atau `U` manual) -> TRIAL -> VALID.

## Uji yang harus dilewati (sebelum fleet)

- [ ] Tidak ada versi baru -> tidak download, log "Sudah versi terbaru."
- [ ] v1.1.1 rilis -> pilot download, MD5 cocok, TRIAL -> VALID.
- [ ] Manifest MD5 diubah (uji rusak) -> ditolak, firmware lama tetap jalan.
- [ ] Manifest versi lebih rendah (downgrade) -> ditolak.
- [ ] Manifest board salah -> ditolak.
- [ ] Cabut daya saat download ~50% -> firmware lama tetap jalan.
- [ ] Health check gagal (mis. sensor dicabut) -> tetap TRIAL, rollback
      setelah 3x boot ke stable.
