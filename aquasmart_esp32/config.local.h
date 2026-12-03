#pragma once

// Semua pengaturan pin dan parameter ada di sini. Ubah di file ini saja.

// ================= PIN =================
// Pin yang dipakai: 13 14 25 26 27 32 33 34 35. GPIO12 sengaja TIDAK dipakai (strapping pin, bisa gagal boot).
constexpr int PIN_RELAY_POMPA = 26;   // Relay pompa 12V (dipindah dari 14)
constexpr int PIN_SERVO_PAKAN = 13;   // Servo SG90 feeder (dipindah dari 18)
constexpr int PIN_DS18B20     = 14;   // Suhu DS18B20 (1-Wire), dipindah dari D4
constexpr int PIN_TURBIDITY   = 34;   // Turbidity (ADC1, input saja)
constexpr int PIN_TDS         = 35;   // TDS (ADC1, input saja)
constexpr int PIN_LCD_SDA     = 32;   // LCD I2C SDA (dipindah dari 21)
constexpr int PIN_LCD_SCL     = 33;   // LCD I2C SCL (dipindah dari 22)
constexpr int PIN_TRIG        = 27;   // HC-SR04 TRIG (D27)
constexpr int PIN_ECHO        = 25;   // HC-SR04 ECHO (D25), WAJIB pembagi tegangan 5V -> 3.3V

// ================= AKTIFKAN / MATIKAN PERANGKAT =================
// Ubah ke false untuk perangkat yang belum dipasang, supaya tidak menghasilkan error.
constexpr bool ENABLE_LCD         = true;
constexpr bool ENABLE_FEEDER      = true;
constexpr bool ENABLE_PUMP        = true;
constexpr bool ENABLE_TEMPERATURE = true;
constexpr bool ENABLE_TURBIDITY   = true;
constexpr bool ENABLE_TDS         = true;
constexpr bool ENABLE_ULTRASONIC  = true;

// ================= RELAY & SERVO =================
constexpr bool RELAY_ACTIVE_LOW   = true;
constexpr bool PUMP_ON_AT_BOOT    = true;   // sirkulasi pompa langsung ON saat boot
constexpr int  SERVO_CLOSED_DEG   = 0;
constexpr int  SERVO_OPEN_DEG     = 60;
constexpr uint32_t FEED_OPEN_MS     = 1500;    // katup terbuka 1,5 detik
constexpr uint32_t FEED_INTERVAL_MS = 60000;   // pakan otomatis tiap 1 menit

// ================= INTERVAL =================
constexpr uint32_t REPORT_INTERVAL_MS = 2000;  // Serial + LCD tiap 2 detik

// ================= LCD =================
constexpr uint8_t LCD_FALLBACK_ADDRESS = 0x27; // dipakai bila scan I2C tidak menemukan 0x27/0x3F

// ================= JARINGAN / BACKEND (dari versi 16 Nov) =================
// Isi WIFI_SSID, WIFI_PASSWORD dan DEVICE_KEY sebelum upload. DEVICE_ID, API_BASE
// dan ROOT_CA sudah terisi. JANGAN bagikan file ini setelah diisi.
constexpr char WIFI_SSID[] = "GANTI_SEBELUM_UPLOAD";
constexpr char WIFI_PASSWORD[] = "GANTI_SEBELUM_UPLOAD";
constexpr char DEVICE_ID[] = "AQS-KOLAM-01";
constexpr char DEVICE_KEY[] = "GANTI_SEBELUM_UPLOAD";
// No trailing slash. Hostname harus cocok dengan sertifikat TLS server.
constexpr char API_BASE[] = "https://8080-agq2swa3jeubkqdzpr77ayjfri.instabox.tech";
constexpr char NTP_SERVER[] = "pool.ntp.org";
constexpr char ROOT_CA[] = R"PEM(-----BEGIN CERTIFICATE-----
MIIEkjCCA3qgAwIBAgITBn+USionzfP6wq4rAfkI7rnExjANBgkqhkiG9w0BAQsF
ADCBmDELMAkGA1UEBhMCVVMxEDAOBgNVBAgTB0FyaXpvbmExEzARBgNVBAcTClNj
b3R0c2RhbGUxJTAjBgNVBAoTHFN0YXJmaWVsZCBUZWNobm9sb2dpZXMsIEluYy4x
OzA5BgNVBAMTMlN0YXJmaWVsZCBTZXJ2aWNlcyBSb290IENlcnRpZmljYXRlIEF1
dGhvcml0eSAtIEcyMB4XDTE1MDUyNTEyMDAwMFoXDTM3MTIzMTAxMDAwMFowOTEL
MAkGA1UEBhMCVVMxDzANBgNVBAoTBkFtYXpvbjEZMBcGA1UEAxMQQW1hem9uIFJv
b3QgQ0EgMTCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBALJ4gHHKeNXj
ca9HgFB0fW7Y14h29Jlo91ghYPl0hAEvrAIthtOgQ3pOsqTQNroBvo3bSMgHFzZM
9O6II8c+6zf1tRn4SWiw3te5djgdYZ6k/oI2peVKVuRF4fn9tBb6dNqcmzU5L/qw
IFAGbHrQgLKm+a/sRxmPUDgH3KKHOVj4utWp+UhnMJbulHheb4mjUcAwhmahRWa6
VOujw5H5SNz/0egwLX0tdHA114gk957EWW67c4cX8jJGKLhD+rcdqsq08p8kDi1L
93FcXmn/6pUCyziKrlA4b9v7LWIbxcceVOF34GfID5yHI9Y/QCB/IIDEgEw+OyQm
jgSubJrIqg0CAwEAAaOCATEwggEtMA8GA1UdEwEB/wQFMAMBAf8wDgYDVR0PAQH/
BAQDAgGGMB0GA1UdDgQWBBSEGMyFNOy8DJSULghZnMeyEE4KCDAfBgNVHSMEGDAW
gBScXwDfqgHXMCs4iKK4bUqc8hGRgzB4BggrBgEFBQcBAQRsMGowLgYIKwYBBQUH
MAGGImh0dHA6Ly9vY3NwLnJvb3RnMi5hbWF6b250cnVzdC5jb20wOAYIKwYBBQUH
MAKGLGh0dHA6Ly9jcnQucm9vdGcyLmFtYXpvbnRydXN0LmNvbS9yb290ZzIuY2Vy
MD0GA1UdHwQ2MDQwMqAwoC6GLGh0dHA6Ly9jcmwucm9vdGcyLmFtYXpvbnRydXN0
LmNvbS9yb290ZzIuY3JsMBEGA1UdIAQKMAgwBgYEVR0gADANBgkqhkiG9w0BAQsF
AAOCAQEAYjdCXLwQtT6LLOkMm2xF4gcAevnFWAu5CIw+7bMlPLVvUOTNNWqnkzSW
MiGpSESrnO09tKpzbeR/FoCJbM8oAxiDR3mjEH4wW6w7sGDgd9QIpuEdfF7Au/ma
eyKdpwAJfqxGF4PcnCZXmTA5YpaP7dreqsXMGz7KQ2hsVxa81Q4gLv7/wmpdLqBK
bRRYh5TmOTFffHPLkIhqhBGWJ6bt2YFGpn6jcgAKUj6DiAdjd4lpFw85hdKrCEVN
0FE6/V1dN2RMfjCyVSRCnTawXZwXgWHxyvkQAiSr6w10kY17RSlQOYiypok1JR4U
akcjMS9cmvqtmg5iUaQqqcT5NJ0hGA==
-----END CERTIFICATE-----)PEM";
constexpr bool ALLOW_PRIVATE_LAN_HTTP = false;
constexpr bool DEVELOPMENT_INSECURE_TLS = false;
// Jarak dari muka sensor ultrasonik ke dasar kolam. UKUR dan sesuaikan!
constexpr float TANK_HEIGHT_CM = 50.0f;
constexpr uint32_t TELEMETRY_INTERVAL_MS = 10000;  // kirim telemetri tiap 10 detik

// ================= OTA v1.1.0 =================
// FW_VERSION HARUS sama dengan versi di manifest — kalau beda, ESP download ulang terus.
constexpr char FW_VERSION[] = "1.1.0";
// Manifest diambil dari backend sendiri (path di bawah, host ikut API_BASE).
// Bisa ditimpa dari NVS (kunci ota_url) untuk pengujian, mis. server HTTP lokal.
constexpr char OTA_MANIFEST_PATH[] = "/api/firmware/manifest";
constexpr char OTA_BOARD[] = "esp32";
constexpr int OTA_CHECK_HOUR_WIB = 3;      // cek update tiap hari jam 03:00 WIB
constexpr int OTA_MAX_TRIAL_BOOTS = 3;     // gagal 3x boot -> rollback ke stabil
constexpr uint32_t OTA_HEALTH_MIN_HEAP = 12000;
constexpr bool OTA_CHECK_ON_BOOT = true;   // cek juga tiap boot (setelah NTP sinkron)
