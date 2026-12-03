# OTA AquaSmart v1.1.1 — Desain

Update firmware lewat udara untuk petani (gaptek): **full otomatis, terjadwal,
plus laporan**. Petani tidak pencet apa-apa. Desain diputuskan 3 Des 2026,
diperbarui ke v1.1.1 (lihat Changelog di bawah).

## Changelog v1.1.1

### Kritis
- **Bug 401 manifest**: URL `.bin` di manifest kini berisi `?device_id=` sehingga download perangkat tidak lagi ditolak 401.
- **Health check suhu**: health check suhu kini tanpa syarat `tempFound` — sensor suhu dicabut berarti health check gagal (bukan lolos diam-diam).
- **Stall timeout download**: download OTA dibatalkan kalau server diam 20 detik (stall timeout), firmware lama tetap jalan.
- **Overfeed pakan**: `networkTick`/`otaTick` dilewati saat feeder terbuka, sehingga feeder tetap menutup tepat 1,5 detik walau backend lambat.
- **Reboot paksa WiFi dihapus**: `ESP.restart()` saat WiFi offline > 5 menit dihapus — WiFi mati tidak lagi me-reboot perangkat.

### Penting — firmware
- **TRIAL tidak macet**: cek manifest saat TRIAL diizinkan kalau `latest > pending`, sehingga TRIAL tidak terjebak menunggu.
- **Trial attempts**: attempts hanya naik di jalur health-check (bukan tiap boot); health gagal → reboot ~30 detik supaya attempts maju.
- **Rollback backoff**: rollback memakai backoff eksponensial 60 detik → 5 menit → 15 menit → 60 menit (disimpan di NVS).
- **Redirect + HTTPS**: redirect OTA dimatikan dan OTA wajib HTTPS.
- **Jitter cek**: cek 03:00 WIB dijitter 0–30 menit dari hash device ID supaya fleet tidak menyerbu server bersamaan.
- **SHA-256**: download diverifikasi SHA-256 (`Update.setSHA256()` bawaan core) berdampingan dengan MD5.

### Penting — backend
- **Soak fail-closed**: `released_at` rusak/kosong → fleet tetap di stable (bukan malah dapat versi baru).
- **Traversal + allowlist**: validasi versi regex `\d+\.\d+\.\d+` dan allowlist per perangkat; path traversal (`/bin/..`) ditolak.
- **Race + hash**: `_ensure_bin` memakai temp unik + lock + verifikasi SHA-256.
- **Promosi stable**: `make_manifest.py` punya `--promote-stable`/`--stable`; tanpa opsi, stable = stable manifest sebelumnya (kalau tidak ada = latest) — tidak lagi otomatis stable = latest sebelumnya.
- **Auth /status**: `/status` butuh header `X-Admin-Token` == env `FIRMWARE_ADMIN_TOKEN`, dan hanya membaca maksimal 200 baris terakhir `reports.jsonl`.
- **Fallback cache**: manifest di-cache di disk sebagai fallback dan ditandai stale saat dipakai.

### Konfigurasi / CI
- **Jadwal pakan NTP**: pakan terjadwal 07:00 & 17:00 WIB via NTP + `lastfeed` di NVS; mode interval tetap ada via flag (untuk pengujian).
- **ROOT_CA bundel**: ROOT_CA berisi bundel Amazon Root CA 1 + ISRG Root X1.
- **Permissions CI**: `permissions: contents: write` hanya di job release; level atas dan job compile `contents: read`.
- **Pin library**: library di-pin ke versi yang terbukti compile lolos (ArduinoJson 7.4.3, OneWire 2.3.8, DallasTemperature 4.0.6, ESP32Servo 3.2.1, LiquidCrystal I2C 1.1.2); core tetap esp32:esp32@4.0.0.
- **Split config**: `FW_VERSION` + konstanta OTA pindah ke `aquasmart_esp32/version.h`; `config.example.h` (di-commit, placeholder) + `config.local.h` (placeholder saja, masuk `.gitignore` ke depan); sketch include `config.local.h` kalau ada, fallback `config.example.h`.

### Kecil
- **`handleSerialCommand()` mati dihapus**: fungsi serial yang sudah tidak dipakai dihapus dari sketch.
- **Provision tanpa panjang password**: `provision_nvs` tidak lagi menampilkan panjang password.
- **NVS tidak terenkripsi**: didokumentasikan sebagai risiko (lihat "Risiko: NVS tidak terenkripsi" di bawah).
- **Klaim telemetri diperbaiki**: selama download OTA loop terblokir — telemetri tertunda, bukan "jalan terus".
- **TDS kompensasi suhu**: pembacaan TDS dikompensasi suhu ~2%/°C ke 25 °C.
- **Watchdog**: task watchdog 30 detik.

## Alur

1. Edit sketch -> push ke `main`.
2. GitHub Actions compile; saat tag `vX.Y.Z` dibuat, workflow bikin Release
   berisi `firmware.bin` + `manifest.json` (latest + stable, md5, sha256, size).
3. Backend mengambil manifest + `.bin` dari Release dan menyajikannya ke
   perangkat (`backend/firmware_delivery.py`).
4. ESP mengecek manifest **tiap hari jam 03:00 WIB** (+ tiap boot setelah NTP
   sinkron). Ada versi lebih baru (semver, hanya naik) -> download `.bin`,
   MD5 + SHA-256 diverifikasi selama penulisan, reboot ke **TRIAL**.
5. TRIAL: health check (WiFi tersambung, heap >= 12.000, suhu DS18B20 terbaca,
   analog 0–3.300 mV). Lolos -> **VALID**. Gagal / crash 3x boot -> otomatis
   **rollback** ke versi stable + versi gagal di-blacklist.
6. Dashboard menampilkan kartu laporan bahasa sederhana
   ("Diperbarui ke v1.1.1 jam 03:12 — yang baru: ...").

## Aturan rollout

- **Pilot dulu**: `AQS-KOLAM-01` (+ 1–2 kolam) langsung dapat versi baru.
- **Soak 14 hari**: fleet baru dapat versi baru setelah 14 hari sejak rilis.
- Selama update **aerator/pompa TETAP NYALA** (safe state AquaSmart) dan
  feeder dijeda. Selama download OTA, loop terblokir — telemetri tertunda
  sampai download selesai (bukan jalan terus); pompa tetap ON, feeder parkir.
- Backend bisa menunda update untuk perangkat yang sedang alert kritis
  (TODO di blueprint).

## Promosi stable

Stable **TIDAK naik otomatis**. Setelah soak 14 hari + pilot sehat, stable
dipromosikan secara eksplisit dengan menjalankan
`make_manifest.py --promote-stable <versi>` saat membuat manifest release
BERIKUTNYA (atau sesuai README backend). Tanpa `--stable`, stable di manifest
baru = stable dari manifest sebelumnya (kalau belum ada = latest).

## Jadwal pakan

- **Produksi**: pakan terjadwal 07:00 & 17:00 WIB via NTP; pemberian terakhir
  dicatat sebagai `lastfeed` di NVS (tahan reboot).
- **Mode interval**: tetap tersedia via flag, untuk pengujian (bukan produksi).

## File

| File | Isi |
|---|---|
| `aquasmart_esp32/` | Sketch v1.1.1 (`.ino` + `aqs_*.h`, `aqs_ota.h` baru) |
| `aquasmart_esp32/version.h` | `FW_VERSION` ("1.1.1") + konstanta OTA: `OTA_MANIFEST_PATH`, `OTA_BOARD`, `OTA_CHECK_HOUR_WIB`, `OTA_MAX_TRIAL_BOOTS`, `OTA_HEALTH_MIN_HEAP`, `OTA_CHECK_ON_BOOT` |
| `aquasmart_esp32/config.example.h` | Template config (di-commit, placeholder) — dipakai sebagai fallback kalau `config.local.h` tidak ada |
| `aquasmart_esp32/config.local.h` | Config lokal (placeholder saja di repo; berisi kredensial lokal, masuk `.gitignore` ke depan) |
| `tools/provision_nvs/` | Sketch sekali pakai: tulis WiFi + device key ke NVS via Serial |
| `tools/make_manifest.py` | Generator `manifest.json` untuk CI (`--prev-manifest`, `--promote-stable`/`--stable`) |
| `.github/workflows/firmware.yml` | CI: compile check + release `.bin` + manifest |
| `backend/firmware_delivery.py` | Blueprint Flask: manifest + `.bin` + rollout + laporan (draft) |

## Kredensial (NVS, bukan di kode)

`config.local.h` di repo hanya berisi placeholder. Kredensial asli
(SSID, password WiFi, device key) ditulis **sekali via USB** dengan sketch
`tools/provision_nvs` (ketik di Serial Monitor, tidak pernah tampil kembali,
tidak pernah lewat chat/git). Firmware CI tidak mengandung kredensial apa pun.

## API_BASE (sandbox)

`API_BASE` saat ini adalah domain sandbox `instabox.tech` — kemungkinan
sementara, bukan alamat final. Cara mengganti: edit `API_BASE` di
`config.local.h` ATAU provisioning NVS (perintah `API`). Kalau backend pindah
CA, perbarui juga `ROOT_CA`: saat ini bundel Amazon Root CA 1 + ISRG Root X1;
kalau pindah ke CA lain, tambah sertifikat root CA tersebut ke `ROOT_CA`.

## Risiko: NVS tidak terenkripsi

Kredensial (SSID/PASS/KEY) tersimpan **plaintext di flash** (NVS tanpa
enkripsi). Siapa pun yang memegang fisik chip bisa membaca isinya dengan
`esptool`. Flash encryption TIDAK dipakai karena dilarang modul praktikum
(permanen, berisiko brick). Mitigasi: jangan biarkan perangkat di tempat umum
tanpa pengawasan; rotate device key kalau perangkat hilang/dicuri.

## Batas keamanan: MD5+SHA-256 bukan signing

MD5 + SHA-256 hanya melindungi dari file **rusak**, BUKAN dari file
**palsu**: siapa pun yang menguasai akun GitHub/backend bisa mendorong
firmware. Signing asimetris (ECDSA) adalah langkah lanjutan, BUKAN di rilis
ini.

## Catatan FreeRTOS

Perbaikan overfeed saat ini adalah skip `networkTick`/`otaTick` saat feeder
terbuka. Opsi yang lebih rapi — jaringan di task FreeRTOS terpisah — adalah
pekerjaan lanjutan, belum di rilis ini.

## Batas yang harus diingat

- `.bin` harus muat di slot OTA **1.310.720 byte**. v1.1.1 = 1.220.688 byte
  (93%, program storage 1.220.527 byte, RAM 54.644 byte) — sisa ~90 KB
  (v1.1.0 = 1.214.480 byte, 92%). Jangan tambah library besar tanpa cek ukuran.
- `FW_VERSION` di kode HARUS sama dengan tag release — CI menolak kalau beda.
- Rollback butuh server: kalau firmware baru crash sebelum WiFi tersambung,
  rollback tidak bisa jalan — perangkat harus di-flash ulang via USB.
  (Kelemahan yang sama diakui modul P3; mitigasi: pilot + soak + health check.)
- HC-SR04 sengaja BUKAN gerbang health check (sensornya intermiten) — hanya
  peringatan di log.

## Urutan naik versi (pertama kali)

1. Flash `tools/provision_nvs` via USB, isi SSID/PASS/KEY/ID/API.
2. Flash `aquasmart_esp32` v1.1.1 via USB (bootstrap — v1.0.0 belum punya
   kode OTA, jadi update pertama tidak bisa datang dari udara).
3. Deploy `backend/firmware_delivery.py` ke backend (lihat `backend/README.md`).
4. Cek Serial: `V` (status OTA), `U` (cek update manual).
5. Buat tag `v1.1.1` -> CI bikin Release. Perangkat sudah di v1.1.1 jadi
   tidak download ulang.
6. Bukti OTA: ubah sesuatu kecil -> tag `v1.1.2` -> perangkat pilot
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
- [ ] Sensor suhu dicabut -> health check gagal -> reboot ~30 detik ->
      rollback setelah 3x boot ke stable.
- [ ] Download `.bin` dari manifest harus 200 (regresi bug 401).
- [ ] GET `/bin/..` ditolak.
- [ ] `/status` tanpa token ditolak.
- [ ] Manifest dengan `released_at` rusak -> fleet tetap stable.
- [ ] Download macet (server diam 20 detik) -> abort, firmware lama jalan.
- [ ] WiFi mati 20 menit saat TRIAL -> TIDAK blacklist.
- [ ] Feeder tetap menutup tepat 1,5 detik saat backend lambat.
