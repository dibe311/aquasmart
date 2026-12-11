#include <esp_task_wdt.h>
#include "aqs_common.h"
#include "aqs_actuators.h"
#include "aqs_sensors.h"
#include "aqs_display.h"
#include "aqs_network.h"
#include "aqs_portal.h"   // v1.2.0: portal setup WiFi (scan + pilih + password)
#include "aqs_ota.h"
#include "aqs_commands.h"   // v1.3.0: polling perintah dashboard (ota_check)

uint32_t nextReport = 0;
bool wdtActive = false;  // true kalau task loop berhasil didaftarkan ke task watchdog

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n==============================================");
  Serial.println("  AQUASMART IOT - AUTO FEEDER & SENSOR TEST   ");
  Serial.println("==============================================");

  // v1.1.1: task watchdog 30 detik (API IDF 5.x / ESP32 core 4.0.0).
  // Kalau loop macet > 30 detik, watchdog panic + reboot. Di-feed tiap
  // iterasi loop() dan di dalam loop download OTA (aqs_ota.h).
  // PERBAIKAN 2026-12-03: IDF sudah menginisialisasi WDT saat boot, jadi
  // esp_task_wdt_init() gagal (ESP_ERR_INVALID_STATE) dan add() tidak pernah
  // jalan — reset() lalu error "task not found" tiap iterasi. Pakai
  // reconfigure (jalan walau WDT sudah aktif), dan daftarkan task loop
  // TANPA menunggu init berhasil.
  esp_task_wdt_config_t wdtCfg = {
    .timeout_ms = 30000,
    .idle_core_mask = 0,
    .trigger_panic = true,
  };
  if (esp_task_wdt_reconfigure(&wdtCfg) != ESP_OK) {
    esp_task_wdt_init(&wdtCfg);  // WDT belum terinisialisasi sama sekali
  }
  wdtActive = (esp_task_wdt_add(NULL) == ESP_OK);  // daftarkan task loop
  if (!wdtActive) {
    Serial.println("[WDT] Gagal mengaktifkan task watchdog.");
  }

  initActuators();   // relay dulu agar pompa tidak berkedip saat boot
  initSensors();
  initDisplay();
  initNetwork();     // WiFi + backend (dari versi 16 Nov); sensor tetap jalan kalau belum dikonfigurasi
  otaBoot();         // v1.1.1: load state TRIAL / deteksi rollback (state dari NVS)
}

void loop() {
  uint32_t now = millis();

  updateFeeder(now);          // tutup katup tepat waktu + jadwal pakan otomatis
  handleOtaSerial();          // v1.1.0: 'U' cek update, 'V' status OTA, 'S' status WiFi, 'D' diagnosis, 'P' pompa, 'F' pakan
  sampleSensors(now);         // semua sensor dibaca tanpa menahan loop
  // v1.1.1: selama katup feeder terbuka, JANGAN jalankan networkTick/otaTick —
  // updateFeeder() harus selalu jalan tepat waktu supaya katup menutup di
  // 1,5 detik (networkTick/otaTick bisa menahan loop sampai hitungan detik).
  if (!feederOpen) {
    networkTick(now);           // kirim telemetri ke backend tiap 10 detik (kalau WiFi tersambung)
    otaTick(now);               // v1.1.1: validasi TRIAL, rollback, cek update 03:00 WIB
    commandsTick(now);          // v1.3.0: polling perintah dashboard (ota_check)
  }
  portalTick(now);              // v1.2.0: portal setup WiFi (cepat, scan async — katup tetap tepat waktu)
  if (wdtActive) esp_task_wdt_reset();  // feed watchdog tiap iterasi loop

  if (due(now, nextReport)) {
    nextReport = now + REPORT_INTERVAL_MS;
    report(now);
    updateDisplay(now, wifiLcdLine0(), wifiLcdLine1());  // v1.4.1: halaman ke-3 = status WiFi
  }
}
