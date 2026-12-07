#pragma once

// v1.3.0: polling perintah dashboard + ACK (Cek Update).
// Memakai ulang netRequestApi() dari aqs_network.h — GET bila payload kosong,
// POST JSON + header X-Device-Key otomatis. Dijalankan dari loop() hanya saat
// feeder tidak terbuka (gate yang sama dengan networkTick/otaTick) supaya
// penutupan feeder 1,5 detik tetap tepat waktu.
#include <Arduino.h>
#include <ArduinoJson.h>
#include "aqs_common.h"
#include "aqs_network.h"
#include "aqs_ota.h"

uint32_t cmdNextPoll = 0;

bool commandsAck(const String &cmdId, const char *status) {
  JsonDocument body;
  body["status"] = status;
  String payload;
  serializeJson(body, payload);
  String response;
  String path = "/api/device/devices/" + cfgDeviceId + "/commands/" + cmdId + "/ack";
  int http = netRequestApi(path, payload, response);
  Serial.printf("[CMD] ACK %s -> %s (HTTP %d)\n", cmdId.c_str(), status, http);
  return http == 200;
}

void commandsHandleOtaCheck(const String &cmdId) {
  OtaDecision d;
  int r = otaDecideUpdate(d);
  // ACK setelah keputusan manifest, BUKAN setelah download selesai:
  // perintah kedaluwarsa 300 detik, download ~1,2 MB bisa lebih lama.
  // Hasil OTA sendiri dilaporkan lewat otaReport() yang sudah ada.
  commandsAck(cmdId, r < 0 ? "failed" : "succeeded");
  if (r == 1) otaApplyUpdate(d);
}

void commandsPoll() {
  if (!netOnline() || otaBusy) return;
  String response;
  int http = netRequestApi("/api/device/devices/" + cfgDeviceId + "/commands", "", response);
  if (http != 200) {
    if (http > 0) Serial.printf("[CMD] Poll gagal HTTP %d\n", http);
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, response)) {
    Serial.println("[CMD] Poll: JSON rusak.");
    return;
  }
  if (!doc["commands"].is<JsonArray>()) return;
  for (JsonObject c : doc["commands"].as<JsonArray>()) {
    String actuator = String(c["actuator"] | "");
    String id = String(c["id"] | "");
    if (id.length() == 0) continue;
    if (actuator == "ota_check") {
      commandsHandleOtaCheck(id);
    } else {
      Serial.printf("[CMD] %s (%s) diabaikan — belum didukung firmware.\n",
                    id.c_str(), actuator.c_str());
    }
  }
}

void commandsTick(uint32_t now) {
  if (!netConfigured || !due(now, cmdNextPoll)) return;
  cmdNextPoll = now + CMD_POLL_INTERVAL_MS;
  commandsPoll();
}
