#pragma once

// OTA pull v1.1.0 — model P2 + P3 modul praktikum OTA.
// Alur: cek manifest harian jam 03:00 WIB (+ tiap boot) -> versi baru? -> download
// .bin -> MD5 diverifikasi selama penulisan -> reboot ke TRIAL -> health check
// lolos jadi VALID, gagal/crash 3x boot otomatis rollback ke versi stable.
// Safe state AquaSmart: pompa/aerator TETAP NYALA selama update (ikan butuh
// oksigen) dan feeder parkir tertutup + dijeda. Beda dari proyek lain yang
// mematikan semua aktuator.
// Kelemahan yang diakui (sama seperti modul P3): rollback butuh server —
// kalau firmware baru crash sebelum WiFi tersambung, rollback tidak bisa
// jalan dan perangkat harus di-flash ulang via USB.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <MD5Builder.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include "aqs_common.h"
#include "aqs_network.h"
#include "aqs_actuators.h"
#include "aqs_sensors.h"

// Slot OTA board ini 1.310.720 byte (partisi Default 4MB with spiffs).
constexpr uint32_t OTA_MAX_BIN_SIZE = 1310720UL;

// ---- State (Preferences namespace "ota", tetap ada walau reboot) ----
String otaPending = "", otaLastGood = "", otaBlacklist = "";
int otaAttempts = 0;
bool otaRollbackNeeded = false;
bool otaBusy = false, otaHealthDone = false, otaBootChecked = false;
int otaLastCheckDayWib = -1;

void otaLoadState() {
  Preferences prefs;
  if (!prefs.begin("ota", true)) return;
  otaPending = prefs.getString("pending", "");
  otaAttempts = prefs.getInt("attempts", 0);
  otaLastGood = prefs.getString("lastgood", "");
  otaBlacklist = prefs.getString("blacklist", "");
  otaRollbackNeeded = prefs.getBool("rbneed", false);
  otaLastCheckDayWib = prefs.getInt("lastday", -1);
  prefs.end();
}

void otaSaveState() {
  Preferences prefs;
  if (!prefs.begin("ota", false)) return;
  prefs.putString("pending", otaPending);
  prefs.putInt("attempts", otaAttempts);
  prefs.putString("lastgood", otaLastGood);
  prefs.putString("blacklist", otaBlacklist);
  prefs.putBool("rbneed", otaRollbackNeeded);
  prefs.putInt("lastday", otaLastCheckDayWib);
  prefs.end();
}

bool otaIsBlacklisted(const String &v) {
  if (v.length() == 0 || otaBlacklist.length() == 0) return false;
  return otaBlacklist.indexOf("," + v + ",") >= 0;
}

// ---- Semver MAJOR.MINOR.PATCH (hanya naik yang diterima) ----
bool otaParseVer(const String &s, int out[3]) {
  return sscanf(s.c_str(), "%d.%d.%d", &out[0], &out[1], &out[2]) == 3;
}

int otaCmpVer(const String &a, const String &b) {
  int pa[3] = {0, 0, 0}, pb[3] = {0, 0, 0};
  if (!otaParseVer(a, pa) || !otaParseVer(b, pb)) return 0;
  for (int i = 0; i < 3; ++i) {
    if (pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
  }
  return 0;
}

// Host dari sebuah URL (tanpa skema/port/path) — untuk memutuskan apakah
// X-Device-Key boleh dikirim. Kunci perangkat HANYA untuk backend sendiri.
String otaUrlHost(const String &url) {
  int s = url.indexOf("://");
  String rest = s >= 0 ? url.substring(s + 3) : url;
  int slash = rest.indexOf('/');
  if (slash >= 0) rest = rest.substring(0, slash);
  int colon = rest.indexOf(':');
  if (colon >= 0) rest = rest.substring(0, colon);
  return rest;
}

// ---- HTTP GET absolut (manifest + .bin), TLS pakai ROOT_CA yang sama ----
// X-Device-Key hanya dikirim kalau host-nya sama dengan backend (jangan
// bocorkan kunci ke server lain, mis. saat manifest ditimpa ke URL uji).
bool otaHttpGet(const String &url, HTTPClient &http, WiFiClientSecure &secure, WiFiClient &plain) {
  if (url.startsWith("https://")) {
    if (DEVELOPMENT_INSECURE_TLS) secure.setInsecure();
    else secure.setCACert(ROOT_CA);
    secure.setHandshakeTimeout(5);
    if (!http.begin(secure, url)) return false;
  } else {
    if (!http.begin(plain, url)) return false;
  }
  if (otaUrlHost(url) == otaUrlHost(cfgApiBase)) {
    http.addHeader("X-Device-Key", cfgDeviceKey);
  }
  http.setConnectTimeout(5000);
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  return true;
}

bool otaFetchManifest(JsonDocument &doc, String &err) {
  String url = netOtaManifestUrl() + "?device_id=" + cfgDeviceId + "&fw=" + String(FW_VERSION);
  WiFiClientSecure secure;
  WiFiClient plain;
  HTTPClient http;
  if (!otaHttpGet(url, http, secure, plain)) { err = "http.begin gagal"; return false; }
  int status = http.GET();
  if (status != 200) { err = "manifest HTTP " + String(status); http.end(); return false; }
  String body = http.getString();
  http.end();
  DeserializationError e = deserializeJson(doc, body);
  if (e) { err = "manifest JSON rusak"; return false; }
  return true;
}

// Laporan ke backend (best effort — gagal kirim tidak mengulang).
void otaReport(const String &event, const String &version) {
  if (!netOnline()) return;
  JsonDocument body;
  body["device_id"] = cfgDeviceId;
  body["fw_version"] = FW_VERSION;
  body["event"] = event;
  body["version"] = version;
  body["pending"] = otaPending;
  body["attempts"] = otaAttempts;
  String payload;
  serializeJson(body, payload);
  String response;
  int status = netRequestApi("/api/firmware/report", payload, response);
  Serial.printf("[OTA] Laporan %s (%s) -> HTTP %d\n", event.c_str(), version.c_str(), status);
}

// ---- Safe state: pompa TETAP NYALA, feeder parkir + dijeda ----
void otaEnterSafeState() {
  otaBusy = true;
  setPompa(true);
  if (feederEnabled() && feederOpen) {
    feeder.write(SERVO_CLOSED_DEG);
    feederOpen = false;
  }
  Serial.println("[OTA] Safe state: pompa TETAP NYALA, feeder ditutup & dijeda.");
}

// ---- Download .bin dengan verifikasi MD5 selama penulisan ----
bool otaDownloadAndFlash(const char *url, const char *md5, uint32_t size, const String &version) {
  if (size == 0 || size > OTA_MAX_BIN_SIZE) {
    Serial.println("[OTA] Ukuran .bin tidak muat di slot OTA.");
    return false;
  }
  WiFiClientSecure secure;
  WiFiClient plain;
  HTTPClient http;
  if (!otaHttpGet(String(url), http, secure, plain)) {
    Serial.println("[OTA] http.begin gagal.");
    return false;
  }
  int status = http.GET();
  if (status != 200) {
    Serial.printf("[OTA] Download HTTP %d\n", status);
    http.end();
    return false;
  }
  int contentLen = http.getSize();
  if (contentLen > 0 && (uint32_t)contentLen != size) {
    Serial.println("[OTA] Ukuran .bin beda dari manifest.");
    http.end();
    return false;
  }
  if (!Update.begin(size)) {
    Serial.println("[OTA] Update.begin gagal.");
    http.end();
    return false;
  }
  MD5Builder md5b;
  md5b.begin();
  WiFiClient *stream = http.getStreamPtr();
  uint8_t buf[1024];
  size_t written = 0;
  uint32_t lastPrint = millis();
  while (http.connected() && written < size) {
    size_t avail = stream->available();
    if (avail) {
      size_t n = stream->readBytes(buf, avail > sizeof(buf) ? sizeof(buf) : avail);
      md5b.add(buf, n);
      if (Update.write(buf, n) != n) {
        Serial.println("[OTA] Update.write gagal.");
        Update.abort();
        http.end();
        return false;
      }
      written += n;
      if (millis() - lastPrint > 1000) {
        lastPrint = millis();
        Serial.printf("[OTA] Download %u/%u byte\n", written, size);
      }
    } else {
      delay(1);
    }
    yield();
  }
  http.end();
  if (written != size) {
    Serial.println("[OTA] Download tidak lengkap.");
    Update.abort();
    return false;
  }
  md5b.calculate();
  String got = md5b.toString();
  if (!got.equalsIgnoreCase(String(md5))) {
    Serial.printf("[OTA] MD5 tidak cocok (dapat %s).\n", got.c_str());
    Update.abort();
    return false;
  }
  if (!Update.end()) {
    Serial.println("[OTA] Update.end gagal.");
    return false;
  }
  Serial.printf("[OTA] Firmware %s terpasang, reboot ke TRIAL.\n", version.c_str());
  return true;
}

// ---- Health check proyek (P3): WiFi + heap + sensor yang benar-benar jalan ----
bool otaHealthCheck() {
  if (!netOnline()) return false;
  if (ESP.getFreeHeap() < OTA_HEALTH_MIN_HEAP) return false;
  if (ENABLE_TEMPERATURE && tempFound && !isfinite(temperature)) return false;
  if (!adcReady) return false;
  for (int i = 0; i < CH_COUNT; ++i) {
    if (analogEnabled[i] && (filteredMv[i] < 0 || filteredMv[i] > 3300)) return false;
  }
  // HC-SR04 diketahui intermiten — hanya peringatan, bukan gerbang gagal.
  if (ENABLE_ULTRASONIC && !isfinite(waterDistanceCm())) {
    Serial.println("[OTA] Peringatan: ultrasonik tidak terbaca (bukan gerbang gagal).");
  }
  return true;
}

void otaCheckNow() {
  if (otaBusy || !netOnline()) return;
  if (otaRollbackNeeded) {
    Serial.println("[OTA] Rollback tertunda didahulukan.");
    return;
  }
  if (otaPending.length() && otaPending != otaLastGood) {
    Serial.println("[OTA] Masih TRIAL, cek update ditunda.");
    return;
  }
  JsonDocument doc;
  String err;
  if (!otaFetchManifest(doc, err)) {
    Serial.println("[OTA] " + err);
    return;
  }
  if (String(doc["board"] | "") != String(OTA_BOARD)) {
    Serial.println("[OTA] Manifest bukan untuk board ini.");
    return;
  }
  JsonObject latest = doc["latest"];
  String ver = latest["version"] | "";
  if (otaCmpVer(ver, String(FW_VERSION)) <= 0) {
    Serial.println("[OTA] Sudah versi terbaru.");
    return;
  }
  if (otaIsBlacklisted(ver)) {
    Serial.println("[OTA] Versi " + ver + " di-blacklist, dilewati.");
    return;
  }
  Serial.println("[OTA] Versi baru tersedia: " + ver);
  otaEnterSafeState();
  bool ok = otaDownloadAndFlash(latest["url"] | "", latest["md5"] | "",
                                latest["size"] | 0u, ver);
  otaBusy = false;
  if (ok) {
    otaPending = ver;
    otaAttempts = 0;
    otaSaveState();
    otaReport("updated", ver);
    delay(500);
    ESP.restart();
  } else {
    otaReport("failed", ver);
    setPompa(true);
  }
}

void otaRollback() {
  JsonDocument doc;
  String err;
  if (!otaFetchManifest(doc, err)) {
    Serial.println("[OTA] Rollback gagal: " + err);
    return;
  }
  JsonObject stable = doc["stable"];
  String ver = stable["version"] | "";
  if (ver.length() == 0) {
    Serial.println("[OTA] Manifest tidak punya versi stable.");
    return;
  }
  Serial.println("[OTA] Rollback ke stabil " + ver);
  otaEnterSafeState();
  bool ok = otaDownloadAndFlash(stable["url"] | "", stable["md5"] | "",
                                stable["size"] | 0u, ver);
  otaBusy = false;
  if (ok) {
    otaPending = ver;
    otaLastGood = ver;
    otaRollbackNeeded = false;
    otaSaveState();
    otaReport("rollback", ver);
    delay(500);
    ESP.restart();
  } else {
    otaReport("rollback_failed", ver);
    setPompa(true);
  }
}

// Dipanggil di setup() setelah initNetwork(): hitung boot TRIAL, tandai rollback.
void otaBoot() {
  otaLoadState();
  if (otaLastGood.length() == 0) {
    otaLastGood = String(FW_VERSION);
    otaSaveState();
  }
  if (otaPending.length() && otaPending != otaLastGood) {
    otaAttempts++;
    otaSaveState();
    Serial.printf("[OTA] Boot TRIAL %s (percobaan ke-%d).\n", otaPending.c_str(), otaAttempts);
    if (otaAttempts > OTA_MAX_TRIAL_BOOTS) {
      Serial.println("[OTA] TRIAL gagal 3x, rollback ke stabil dijadwalkan.");
      otaBlacklist += "," + otaPending + ",";
      otaPending = "";
      otaRollbackNeeded = true;
      otaSaveState();
    }
  } else if (otaPending.length() && otaPending == otaLastGood) {
    otaPending = "";
    otaSaveState();
  }
}

// Dipanggil tiap loop(): validasi TRIAL, rollback tertunda, cek harian 03:00 WIB.
void otaTick(uint32_t now) {
  if (otaBusy || !netConfigured) return;
  if (otaRollbackNeeded && netOnline()) {
    otaRollback();
    return;
  }
  // Validasi TRIAL sekali per boot, setelah 60 detik + WiFi tersambung.
  if (otaPending.length() && otaPending != otaLastGood && !otaHealthDone
      && now > 60000UL && netOnline()) {
    otaHealthDone = true;
    if (otaHealthCheck()) {
      otaLastGood = otaPending;
      otaPending = "";
      otaSaveState();
      otaReport("valid", otaLastGood);
      Serial.println("[OTA] Health check lolos — versi " + otaLastGood + " VALID.");
    } else {
      Serial.println("[OTA] Health check GAGAL — tetap TRIAL sampai boot berikutnya.");
    }
    return;
  }
  if (!netOnline() || time(nullptr) < 1704067200) return;
  // Cek saat boot (sekali, setelah NTP sinkron).
  if (OTA_CHECK_ON_BOOT && !otaBootChecked) {
    otaBootChecked = true;
    otaCheckNow();
    return;
  }
  // Cek harian jam 03:00 WIB (WIB = UTC+7).
  time_t epoch = time(nullptr) + 7 * 3600;
  int dayWib = (int)(epoch / 86400);
  int hourWib = (int)((epoch % 86400) / 3600);
  if (hourWib == OTA_CHECK_HOUR_WIB && dayWib != otaLastCheckDayWib) {
    otaLastCheckDayWib = dayWib;
    otaSaveState();
    otaCheckNow();
  }
}

// Perintah Serial: 'U' cek update sekarang, 'V' tampilkan status OTA.
void handleOtaSerial() {
  while (Serial.available() > 0) {
    char cmd = Serial.read();
    if (cmd == 'U' || cmd == 'u') {
      Serial.println("[OTA] Cek update manual...");
      otaCheckNow();
    } else if (cmd == 'V' || cmd == 'v') {
      Serial.printf("[OTA] FW %s | pending=%s | attempts=%d | lastGood=%s | blacklist=%s | rollback=%s | manifest=%s\n",
                    FW_VERSION, otaPending.c_str(), otaAttempts, otaLastGood.c_str(),
                    otaBlacklist.c_str(), otaRollbackNeeded ? "ya" : "tidak",
                    netOtaManifestUrl().c_str());
    } else {
      // Bukan perintah OTA — kembalikan ke buffer perintah lain (P/F).
      // Serial tidak bisa "unread", jadi simpan dan proses di sini:
      if (cmd == 'P' || cmd == 'p') {
        if (!pumpEnabled()) { Serial.println("[KONTROL] Pompa dinonaktifkan di config."); continue; }
        setPompa(!pompaStatus);
        Serial.printf("[KONTROL] Status Pompa: %s\n", pompaStatus ? "MENYALA" : "MATI");
      } else if (cmd == 'F' || cmd == 'f') {
        if (!feederEnabled()) { Serial.println("[KONTROL] Feeder dinonaktifkan di config."); continue; }
        beriPakan();
      }
    }
  }
}
