#include "aqs_common.h"
#include "aqs_actuators.h"
#include "aqs_sensors.h"
#include "aqs_display.h"
#include "aqs_network.h"

uint32_t nextReport = 0;

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n==============================================");
  Serial.println("  AQUASMART IOT - AUTO FEEDER & SENSOR TEST   ");
  Serial.println("==============================================");

  initActuators();   // relay dulu agar pompa tidak berkedip saat boot
  initSensors();
  initDisplay();
  initNetwork();     // WiFi + backend (dari versi 16 Nov); sensor tetap jalan kalau belum dikonfigurasi
}

void loop() {
  uint32_t now = millis();

  updateFeeder(now);          // tutup katup tepat waktu + jadwal pakan otomatis
  handleSerialCommand();      // 'P' pompa, 'F' pakan
  sampleSensors(now);         // semua sensor dibaca tanpa menahan loop
  networkTick(now);           // kirim telemetri ke backend tiap 10 detik (kalau WiFi tersambung)

  if (due(now, nextReport)) {
    nextReport = now + REPORT_INTERVAL_MS;
    report(now);
    updateDisplay(now);
  }
}
