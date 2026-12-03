#pragma once

// WiFi, TLS dan kontrak server AquaSmart.
// Telemetri hanya dikirim setelah jam NTP sinkron, supaya created_at valid.
// Versi ini hanya MENGIRIM data ke backend (telemetri). Perintah jarak jauh
// dari dashboard (feeder/aerator) belum diaktifkan.
// Diambil dari aqs_network.h v2 (16 Nov 2026) + satu perbaikan: turbidity_mapping_percent
// sekarang memakai clarityPercent() dari aqs_sensors.h. Pemetaan lama (100 * (1 - sensorMv/5000))
// skalanya terbalik: air jernih (Serial 94,3%) terbaca 0% di backend.
//
// v1.1.0: kredensial dibaca dari NVS (namespace "aquasmart") bila ada, dengan
// config.local.h sebagai fallback. Jadi firmware hasil CI (tanpa kredensial)
// tetap jalan di perangkat yang sudah di-provisioning sekali via USB.
// NVS ditulis oleh sketch tools/provision_nvs — JANGAN kirim kredensial lewat chat.
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_random.h>
#include <math.h>
#include <time.h>
#include "aqs_common.h"
#include "aqs_sensors.h"

String netSessionId, netPendingTelemetry;
bool netConfigured = false, netConnectedBefore = false;
uint32_t netNextNetwork = 0, netNextTelemetry = 0, netNextWifi = 0, netOfflineAt = 0;
uint32_t netFailures = 0;
int netLastTelemetryStatus = 0;

// ---- Konfigurasi runtime (NVS dulu, config.local.h sebagai fallback) ----
String cfgSsid, cfgPass, cfgDeviceKey, cfgDeviceId, cfgApiBase, cfgOtaUrlOverride;
bool cfgFromNvs = false;

void loadConfigFromNvs() {
  cfgSsid = String(WIFI_SSID);
  cfgPass = String(WIFI_PASSWORD);
  cfgDeviceKey = String(DEVICE_KEY);
  cfgDeviceId = String(DEVICE_ID);
  cfgApiBase = String(API_BASE);
  cfgOtaUrlOverride = "";
  Preferences prefs;
  if (!prefs.begin("aquasmart", true)) return;
  auto take = [&](const char *key, String &out) {
    String v = prefs.getString(key, "");
    if (v.length()) { out = v; cfgFromNvs = true; }
  };
  take("ssid", cfgSsid);
  take("pass", cfgPass);
  take("key", cfgDeviceKey);
  take("id", cfgDeviceId);
  take("api", cfgApiBase);
  take("ota_url", cfgOtaUrlOverride);
  prefs.end();
}

// URL manifest OTA: override NVS bila ada, kalau tidak host backend + path manifest.
// Override NVS (kunci ota_url) HARUS https — otaHttpGet menolak http://.
String netOtaManifestUrl() {
  if (cfgOtaUrlOverride.length()) return cfgOtaUrlOverride;
  return cfgApiBase + String(OTA_MANIFEST_PATH);
}

static const char *netAnalogPrefix[CH_COUNT] = {"turbidity", "tds"};

// Jeda coba ulang: 1 detik, naik 2x tiap gagal, mentok 60 detik + jitter.
uint32_t netRetryInterval(uint32_t failures) {
  uint32_t shift = failures < 6 ? failures : 6;
  return (1000UL << shift) + (esp_random() % 1000);
}

bool netPrivateHttp() {
  String base(cfgApiBase);
  if (!ALLOW_PRIVATE_LAN_HTTP || !base.startsWith("http://")) return false;
  String host = base.substring(7); int colon = host.indexOf(':');
  if (colon >= 0) host = host.substring(0, colon);
  IPAddress ip;
  if (!ip.fromString(host)) return false;
  return ip[0] == 10 || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) || (ip[0] == 192 && ip[1] == 168);
}

int netRequestApi(const String &path, const String &payload, String &response) {
  WiFiClient plain;
  WiFiClientSecure secure;
  HTTPClient http;
  String base(cfgApiBase);
  if (base.startsWith("https://")) {
    if (DEVELOPMENT_INSECURE_TLS) secure.setInsecure();
    else secure.setCACert(ROOT_CA);
    secure.setHandshakeTimeout(3);
    if (!http.begin(secure, base + path)) return -1;
  } else {
    if (!netPrivateHttp() || !http.begin(plain, base + path)) return -1;
  }
  http.setConnectTimeout(2000); http.setTimeout(2000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.useHTTP10(true);
  http.addHeader("X-Device-Key", cfgDeviceKey);
  http.addHeader("Content-Type", "application/json");
  int status = payload.length() ? http.POST(payload) : http.GET();
  response = "";
  if (status > 0) {
    auto stream = http.getStreamPtr(); uint32_t began = millis();
    while ((http.connected() || stream->available()) && millis() - began < 2000) {
      while (stream->available()) {
        if (response.length() >= 8192) { http.end(); return -2; }
        response += char(stream->read());
      }
      delay(1);
    }
  }
  http.end(); return status;
}

void netBuildTelemetry() {
  JsonDocument body;
  time_t utc = time(nullptr); char timestamp[24]; struct tm tmUtc;
  gmtime_r(&utc, &tmUtc); strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%SZ", &tmUtc);
  body["device_id"] = cfgDeviceId; body["created_at"] = timestamp;
  body["provenance"] = "device"; body["simulation"] = false; body["source"] = "hardware";
  body["source_session"] = netSessionId;
  body["temperature"] = nullptr;
  body["temperature_status"] = ENABLE_TEMPERATURE ? "disconnected" : "unverified";
  if (isfinite(temperature)) { body["temperature"] = temperature; body["temperature_status"] = "ok"; }
  for (int i = 0; i < CH_COUNT; ++i) {
    body[String(netAnalogPrefix[i]) + "_adc"] = nullptr; body[String(netAnalogPrefix[i]) + "_mv"] = nullptr;
    if (analogEnabled[i] && adcReady && filteredMv[i] <= 3300) {
      body[String(netAnalogPrefix[i]) + "_adc"] = filteredRaw[i];
      body[String(netAnalogPrefix[i]) + "_mv"] = filteredMv[i];
    }
  }
  body["turbidity_sensor_mv"] = nullptr; body["turbidity_mapping_percent"] = nullptr;
  if (!body["turbidity_mv"].isNull()) {
    // Asumsi: sensor disuplai 5V dan sinyalnya lewat pembagi tegangan (faktor 0,6),
    // jadi tegangan asli sensor = ADC mV / 0,6. Kalau sensor disuplai 3V3 langsung
    // tanpa pembagi, hapus "/ 0.6f" di bawah ini.
    float sensorMv = filteredMv[CH_TURBIDITY] / 0.6f;
    body["turbidity_sensor_mv"] = sensorMv;
    // PERBAIKAN 26 Nov: pakai clarityPercent() (sama dengan yang tampil di Serial/LCD).
    // Pemetaan lama di sini skalanya terbalik dan mentok 0 saat air jernih.
    body["turbidity_mapping_percent"] = clarityPercent();
  }
  body["water_distance_cm"] = nullptr; body["tank_height_cm"] = nullptr;
  float distance = waterDistanceCm();
  if (ENABLE_ULTRASONIC && isfinite(distance)) {
    body["water_distance_cm"] = round(double(distance) * 10.0) / 10.0;
    body["tank_height_cm"] = double(TANK_HEIGHT_CM);
  }
  body["ph_sensor"] = "soil_placeholder"; body["calibrated"] = false;
  netPendingTelemetry = ""; serializeJson(body, netPendingTelemetry);
}

void initNetwork() {
  loadConfigFromNvs();
  netConfigured = cfgSsid != "GANTI_SEBELUM_UPLOAD"
    && cfgPass != "GANTI_SEBELUM_UPLOAD"
    && cfgDeviceKey != "GANTI_SEBELUM_UPLOAD"
    && cfgDeviceId != "GANTI_SEBELUM_UPLOAD"
    && cfgApiBase.indexOf("GANTI_SEBELUM_UPLOAD") < 0;
  if (cfgApiBase.startsWith("https://") && !DEVELOPMENT_INSECURE_TLS
      && String(ROOT_CA).indexOf("BEGIN CERTIFICATE") < 0) netConfigured = false;
  if (DEVELOPMENT_INSECURE_TLS) Serial.println("PERINGATAN: verifikasi identitas TLS DIMATIKAN. Hanya untuk pengembangan.");
  netSessionId = "esp32-" + String(uint32_t(ESP.getEfuseMac()), HEX) + "-" + String(esp_random(), HEX);
  // WiFi.begin() cukup SEKALI di sini. setAutoReconnect(true) membuat stack
  // WiFi mencoba nyambung sendiri berulang kali; memanggil begin() lagi saat
  // percobaan masih jalan justru membatalkannya ("sta is connecting, cannot
  // set config") dan board tidak pernah sempat connect.
  if (netConfigured) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  }
  netOfflineAt = millis();
  Serial.println(netConfigured
    ? (cfgFromNvs ? "Konfigurasi jaringan termuat (dari NVS)." : "Konfigurasi jaringan termuat.")
    : "Konfigurasi jaringan belum lengkap: isi WIFI_SSID, WIFI_PASSWORD dan DEVICE_KEY di config.local.h atau provisioning NVS. Sensor tetap jalan.");
}

bool netOnline() { return netConnectedBefore && WiFi.status() == WL_CONNECTED; }

void networkTick(uint32_t now) {
  if (!netConfigured) return;
  bool connected = WiFi.status() == WL_CONNECTED;
  if (!connected) {
    if (netConnectedBefore) {
      netOfflineAt = now; netConnectedBefore = false;
      Serial.println("[WIFI] Koneksi terputus, mencoba lagi...");
    }
    // Tidak ada WiFi.begin() lagi di sini: begin() sudah sekali di initNetwork
    // dan auto-reconnect stack yang mengurus percobaan ulangnya. Memanggil
    // disconnect()+begin() berulang adalah sumber error "sta is connecting,
    // cannot set config".
    // v1.1.1: backstop "offline > 5 menit -> ESP.restart()" DIHAPUS. Restart
    // paksa saat WiFi mati justru membunuh sensor/aktuator yang masih jalan
    // dan bisa mengulang loop reboot tanpa pernah memperbaiki WiFi.
    // netOfflineAt hanya untuk diagnostik (log tiap 60 detik di bawah).
    static uint32_t lastOfflineLog = 0;
    if (now - lastOfflineLog >= 60000UL) {
      lastOfflineLog = now;
      Serial.printf("[WIFI] Masih offline %lu detik, menunggu auto-reconnect...\n",
                    (unsigned long)((now - netOfflineAt) / 1000));
    }
    return;
  }
  if (!netConnectedBefore) {
    netConnectedBefore = true; netFailures = 0;
    Serial.printf("WiFi tersambung, IP %s\n", WiFi.localIP().toString().c_str());
    configTime(0, 0, NTP_SERVER);
    netNextNetwork = now;
  }
  // Jangan kirim apa pun sebelum jam NTP sinkron (created_at harus valid).
  if (time(nullptr) < 1704067200 || !due(now, netNextNetwork)) return;
  if (netPendingTelemetry.length() || due(now, netNextTelemetry)) {
    if (!netPendingTelemetry.length()) netBuildTelemetry();
    String response;
    int status = netRequestApi("/api/devices/" + cfgDeviceId + "/telemetry",
                               netPendingTelemetry, response);
    netLastTelemetryStatus = status;
    if (status == 201 || status == 409 || status == 422) {
      netPendingTelemetry = "";
      netNextTelemetry = millis() + TELEMETRY_INTERVAL_MS;
      netFailures = 0; netNextNetwork = millis() + 2000;
      Serial.printf("[BACKEND] Telemetri terkirim (%d).\n", status);
      if (status == 422) Serial.println("[BACKEND] Server menolak payload (422). Tidak dikirim ulang.");
    } else {
      netFailures++;
      if (status == 401) Serial.println("[BACKEND] Kunci perangkat salah (401). Cek DEVICE_KEY di config.local.h atau NVS.");
      else Serial.printf("[BACKEND] Gagal kirim (%d), coba lagi...\n", status);
      netNextNetwork = millis() + netRetryInterval(netFailures);
    }
  }
}
