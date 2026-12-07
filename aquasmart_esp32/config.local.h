#pragma once

// Semua pengaturan pin dan parameter ada di sini. Ubah di file ini saja.
// Versi firmware + konstanta OTA pindah ke version.h (v1.1.1).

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
// Jadwal pakan produksi (default): jam 07:00 & 17:00 WIB, butuh NTP sinkron.
// FEED_INTERVAL_MS hanya dipakai kalau FEED_USE_INTERVAL = true (mode tes).
constexpr uint32_t FEED_INTERVAL_MS = 100000;  // pakan otomatis tiap 100 detik (mode tes)
constexpr int  FEED_HOUR_1        = 7;        // slot pakan pertama (WIB)
constexpr int  FEED_HOUR_2        = 17;       // slot pakan kedua (WIB)
constexpr bool FEED_USE_INTERVAL   = true;     // v1.1.4: TETAP interval 100 detik (keputusan Dimas 2026-12-04 01:29)

// ================= PORTAL WIFI (v1.2.0) =================
// Portal setup WiFi ala HP/laptop: ESP scan jaringan, buka hotspot sendiri,
// user pilih jaringan + isi password lewat browser. Nyala otomatis kalau
// offline > PORTAL_OFFLINE_SECS, atau paksa lewat Serial 'W'.
constexpr char PORTAL_AP_SSID[] = "AquaSmart-Setup";  // hotspot setup (terbuka)
constexpr uint32_t PORTAL_OFFLINE_SECS = 60;          // nyala otomatis setelah offline 60 detik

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
// API_BASE saat ini domain sandbox instabox.tech (kemungkinan sementara).
// Kalau backend pindah domain, ganti API_BASE di sini (atau provisioning NVS,
// kunci "api") — sertifikat di ROOT_CA mungkin juga perlu disesuaikan.
constexpr char API_BASE[] = "https://8080-agq2swa3jeubkqdzpr77ayjfri.instabox.tech";
constexpr char NTP_SERVER[] = "pool.ntp.org";
// Bundel DUA root CA (v1.1.1): Amazon Root CA 1 (untuk *.instabox.tech) +
// ISRG Root X1 (Let's Encrypt, untuk domain lain yang pakai LE).
// Override NVS ota_url untuk pengujian juga HARUS https.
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
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw
TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh
cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4
WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu
ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY
MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc
h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+
0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U
A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW
T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH
B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC
B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv
KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn
OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn
jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw
qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI
rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV
HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq
hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL
ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ
3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK
NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5
ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur
TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC
jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc
oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq
4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA
mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d
emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=
-----END CERTIFICATE-----)PEM";
constexpr bool ALLOW_PRIVATE_LAN_HTTP = false;
constexpr bool DEVELOPMENT_INSECURE_TLS = false;
// Jarak dari muka sensor ultrasonik ke dasar kolam. UKUR dan sesuaikan!
constexpr float TANK_HEIGHT_CM = 50.0f;
constexpr uint32_t TELEMETRY_INTERVAL_MS = 10000;  // kirim telemetri tiap 10 detik
