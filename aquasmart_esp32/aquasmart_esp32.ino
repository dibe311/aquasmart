#include <esp_task_wdt.h>
#include "aqs_common.h"
#include "aqs_actuators.h"
#include "aqs_sensors.h"
#include "aqs_display.h"
#include "aqs_network.h"
#include "aqs_ota.h"

uint32_t nextReport = 0;

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n==============================================");
  Serial.println("  AQUASMART IOT - AUTO FEEDER & SENSOR TEST   ");
  Serial.println("==============================================");

  // v1.1.1: task watchdog 30 detik (API IDF 5.x / ESP32 core 4.0.0).
  // Kalau loop macet > 30 detik, watchdog panic + reboot. Di-feed tiap
  // iterasi loop() dan di dalam loop download OTA (aqs_ota.h).
  esp_task_wdt_config_t wdtCfg = {
    .timeout_ms = 30000,
    .idle_core_mask = 0,
    .trigger_panic = true,
  };
  if (esp_task_wdt_init(&wdtCfg) == ESP_OK) {
    esp_task_wdt_add(NULL);  // daftarkan task loop (setup berjalan di task yang sama)
  } else {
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
  handleOtaSerial();          // v1.1.0: 'U' cek update, 'V' status OTA, 'P' pompa, 'F' pakan
  sampleSensors(now);         // semua sensor dibaca tanpa menahan loop
  // v1.1.1: selama katup feeder terbuka, JANGAN jalankan networkTick/otaTick —
  // updateFeeder() harus selalu jalan tepat waktu supaya katup menutup di
  // 1,5 detik (networkTick/otaTick bisa menahan loop sampai hitungan detik).
  if (!feederOpen) {
    networkTick(now);           // kirim telemetri ke backend tiap 10 detik (kalau WiFi tersambung)
    otaTick(now);               // v1.1.1: validasi TRIAL, rollback, cek update 03:00 WIB
  }
  esp_task_wdt_reset();       // feed watchdog tiap iterasi loop

  if (due(now, nextReport)) {
    nextReport = now + REPORT_INTERVAL_MS;
    report(now);
    updateDisplay(now);
  }
}
