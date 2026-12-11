#pragma once

// Versi firmware + konstanta OTA AquaSmart — di-commit, tidak berisi kredensial.
// Dipisah dari config.local.h (v1.1.1) supaya pengaturan perangkat (pin,
// kredensial, jadwal) tidak tercampur dengan identitas versi firmware.
// aqs_common.h SELALU include file ini, dengan atau tanpa config.local.h.

// FW_VERSION HARUS sama dengan versi di manifest — kalau beda, ESP download ulang terus.
constexpr char FW_VERSION[] = "1.4.4";  // v1.4.4: feed watchdog di diagnosis + request (cegah reboot)

constexpr uint32_t CMD_POLL_INTERVAL_MS = 30000UL;  // v1.3.0: polling perintah dashboard tiap 30 detik

// Manifest diambil dari backend sendiri (path di bawah, host ikut API_BASE).
// Bisa ditimpa dari NVS (kunci ota_url) untuk pengujian — override HARUS https,
// URL http:// ditolak otaHttpGet.
constexpr char OTA_MANIFEST_PATH[] = "/api/firmware/manifest";
constexpr char OTA_BOARD[] = "esp32";
constexpr int OTA_CHECK_HOUR_WIB = 3;      // cek update tiap hari jam 03:00 WIB (+ jitter, lihat aqs_ota.h)
constexpr int OTA_MAX_TRIAL_BOOTS = 3;     // gagal 3x boot -> rollback ke stabil
constexpr uint32_t OTA_HEALTH_MIN_HEAP = 12000;
constexpr bool OTA_CHECK_ON_BOOT = true;   // cek juga tiap boot (setelah NTP sinkron)
