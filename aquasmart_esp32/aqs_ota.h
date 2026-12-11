#pragma once

// OTA pull v1.1.1 — model P2 + P3 modul praktikum OTA.
// Alur: cek manifest harian jam 03:00 WIB (+ tiap boot) -> versi baru? -> download
// .bin -> MD5 + SHA-256 diverifikasi selama penulisan -> reboot ke TRIAL ->
// health check lolos jadi VALID, gagal 3x boot otomatis rollback ke versi stable.
// Safe state AquaSmart: pompa/aerator TETAP NYALA selama update (ikan butuh
// oksigen) dan feeder parkir tertutup + dijeda. Beda dari proyek lain yang
// mematikan semua aktuator.
// Kelemahan yang diakui (sama seperti modul P3): rollback butuh server —
// kalau firmware baru crash sebelum WiFi tersambung, rollback tidak bisa
// jalan dan perangkat harus di-flash ulang via USB.
// OTA HANYA lewat https (manifest + .bin); URL http:// ditolak otaHttpGet.
// v1.1.1: FW_VERSION + konstanta OTA pindah ke version.h; attempts hanya
// dihitung saat health check benar-benar jalan; rollback pakai backoff.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <MD5Builder.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>
#include <time.h>
#include "aqs_common.h"
#include "aqs_network.h"
#include "aqs_actuators.h"
#include "aqs_sensors.h"

// Slot OTA board ini 1.310.720 byte (partisi Default 4MB with spiffs).
constexpr uint32_t OTA_MAX_BIN_SIZE = 1310720UL;
// Download dibatalkan kalau tidak ada data masuk selama ini (stall timeout).
constexpr uint32_t OTA_DOWNLOAD_STALL_MS = 20000UL;
// Jeda sebelum reboot setelah health check TRIAL gagal (supaya attempts maju).
constexpr uint32_t OTA_TRIAL_FAIL_REBOOT_MS = 30000UL;

// ---- State (Preferences namespace "ota", tetap ada walau reboot) ----
String otaPending = "", otaLastGood = "", otaBlacklist = "";
int otaAttempts = 0;
bool otaRollbackNeeded = false;
bool otaBusy = false, otaHealthDone = false, otaBootChecked = false;
int otaLastCheckDayWib = -1;
// Backoff rollback: rbstep 0..3, rbnext = nilai millis() saat boleh coba lagi.
// SKEMA WAKTU: rbnext disimpan sebagai millis(), BUKAN epoch — sengaja satu
// skema supaya tidak bergantung NTP (rollback justru dibutuhkan saat jaringan
// bermasalah). Konsekuensi: setelah reboot, nilai ini berarti "tunggu sampai
// uptime mencapai nilai itu" — retry tertunda, konservatif dan aman.
// Perbandingan pakai due() agar tahan wrap millis() ~49 hari.
int otaRbStep = 0;
uint32_t otaRbNext = 0;
// Reboot terjadwal setelah health check TRIAL gagal (0 = tidak ada).
uint32_t otaRebootAt = 0;

// Delay backoff rollback per langkah: 60 dtk, 5 mnt, 15 mnt, 60 mnt (cap).
uint32_t otaRbDelayMs(int step) {
  switch (step) {
    case 0: return 60000UL;
    case 1: return 300000UL;
    case 2: return 900000UL;
    default: return 3600000UL;
  }
}

void otaLoadState() {
  Preferences prefs;
  if (!prefs.begin("ota", true)) return;
  otaPending = prefs.getString("pending", "");
  otaAttempts = prefs.getInt("attempts", 0);
  otaLastGood = prefs.getString("lastgood", "");
  otaBlacklist = prefs.getString("blacklist", "");
  otaRollbackNeeded = prefs.getBool("rbneed", false);
  otaLastCheckDayWib = prefs.getInt("lastday", -1);
  otaRbStep = prefs.getInt("rbstep", 0);
  otaRbNext = prefs.getUInt("rbnext", 0);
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
  prefs.putInt("rbstep", otaRbStep);
  prefs.putUInt("rbnext", otaRbNext);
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
// OTA HANYA lewat https: URL http:// ditolak di sini (return false).
// X-Device-Key hanya dikirim kalau host-nya sama dengan backend DAN skema
// https (http sudah ditolak di atas, jadi kondisi ini selalu terpenuhi —
// ditulis eksplisit supaya niatnya jelas, jangan bocorkan kunci ke server lain,
// mis. saat manifest ditimpa ke URL uji).
bool otaHttpGet(const String &url, HTTPClient &http, WiFiClientSecure &secure) {
  if (!url.startsWith("https://")) {
    Serial.println("[OTA] OTA butuh https — URL http ditolak.");
    return false;
  }
  if (DEVELOPMENT_INSECURE_TLS) secure.setInsecure();
  else secure.setCACert(ROOT_CA);
  secure.setHandshakeTimeout(10);  // v1.4.3: 5 -> 10 (alasan sama seperti netRequestApi)
  if (!http.begin(secure, url)) return false;
  if (url.startsWith("https://") && otaUrlHost(url) == otaUrlHost(cfgApiBase)) {
    http.addHeader("X-Device-Key", cfgDeviceKey);
  }
  http.setConnectTimeout(5000);
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  return true;
}

bool otaFetchManifest(JsonDocument &doc, String &err) {
  String url = netOtaManifestUrl() + "?device_id=" + cfgDeviceId + "&fw=" + String(FW_VERSION);
  WiFiClientSecure secure;
  HTTPClient http;
  if (!otaHttpGet(url, http, secure)) { err = "http.begin gagal / bukan https"; return false; }
  esp_task_wdt_reset();  // v1.4.4: GET bisa blokir sampai 15 dtk
  int status = http.GET();
  esp_task_wdt_reset();
  if (status != 200) { err = "manifest HTTP " + String(status) + " (" + http.errorToString(status) + ")"; http.end(); return false; }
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

// ---- Download .bin dengan verifikasi MD5 + SHA-256 selama penulisan ----
// sha256 boleh string kosong (manifest lama tanpa sha256): cek SHA dilewati,
// MD5 tetap wajib. Kalau sha256 ada dan tidak cocok -> abort seperti MD5 gagal.
// CATATAN: verifikasi SHA-256 TIDAK memakai mbedtls/sha256.h langsung — header
// itu tidak ada di ESP32 core 4.0.0 (mbedTLS 4.x, API legacy dihapus; header
// juga tidak ada di include path sketch). Sebagai gantinya dipakai
// Update.setSHA256() bawaan core: hashing streaming yang sama (seluruh payload,
// cakupan identik dengan MD5), dievaluasi saat Update.end(), dan gagal dengan
// UPDATE_ERROR_SHA256 kalau tidak cocok.
bool otaDownloadAndFlash(const char *url, const char *md5, const char *sha256,
                         uint32_t size, const String &version) {
  if (size == 0 || size > OTA_MAX_BIN_SIZE) {
    Serial.println("[OTA] Ukuran .bin tidak muat di slot OTA.");
    return false;
  }
  WiFiClientSecure secure;
  HTTPClient http;
  if (!otaHttpGet(String(url), http, secure)) {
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
  bool useSha = sha256 != nullptr && sha256[0] != '\0';
  if (useSha && !Update.setSHA256(sha256)) {
    // setSHA256 false = string bukan 64 karakter hex -> manifest tidak valid.
    Serial.println("[OTA] SHA-256 manifest tidak valid (bukan 64 karakter hex).");
    Update.abort();
    http.end();
    return false;
  }
  MD5Builder md5b;
  md5b.begin();
  WiFiClient *stream = http.getStreamPtr();
  uint8_t buf[1024];
  size_t written = 0;
  uint32_t lastPrint = millis();
  uint32_t lastDataAt = millis();
  // Kondisi (connected || available): data yang masih di buffer tetap dibaca
  // walau koneksi sudah menutup. Stall timeout 20 detik tanpa data -> abort.
  while ((http.connected() || stream->available()) && written < size) {
    if (wdtActive) esp_task_wdt_reset();  // feed watchdog selama download (bisa makan waktu)
    size_t avail = stream->available();
    if (avail) {
      lastDataAt = millis();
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
      if (millis() - lastDataAt > OTA_DOWNLOAD_STALL_MS) {
        Serial.println("[OTA] Download macet 20 detik tanpa data, dibatalkan.");
        Update.abort();
        http.end();
        return false;
      }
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
  // Update.end() sekaligus mengevaluasi SHA-256 (kalau setSHA256 dipakai).
  if (!Update.end()) {
    if (useSha && Update.getError() == UPDATE_ERROR_SHA256) {
      Serial.println("[OTA] SHA-256 tidak cocok.");
    } else {
      Serial.printf("[OTA] Update.end gagal (error %u).\n", Update.getError());
    }
    return false;
  }
  if (useSha) Serial.println("[OTA] SHA-256 cocok.");
  Serial.printf("[OTA] Firmware %s terpasang, reboot ke TRIAL.\n", version.c_str());
  return true;
}

// ---- Health check proyek (P3): WiFi + heap + sensor yang benar-benar jalan ----
// v1.1.1: syarat tempFound DIBUANG — sensor suhu yang dicabut (temperature
// jadi NAN) harus terdeteksi gagal, bukan lolos karena "tidak ditemukan".
bool otaHealthCheck() {
  if (!netOnline()) return false;
  if (ESP.getFreeHeap() < OTA_HEALTH_MIN_HEAP) return false;
  if (ENABLE_TEMPERATURE && !isfinite(temperature)) return false;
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

// ---- Keputusan update (v1.3.0): dipisah dari otaCheckNow() supaya perintah
// "ota_check" dari dashboard bisa ACK setelah keputusan manifest — bukan
// setelah download selesai (perintah kedaluwarsa 300 detik, download ~1,2 MB
// bisa lebih lama). otaCheckNow() tetap berperilaku identik via wrapper.
struct OtaDecision {
  String version, url, md5, sha256;
  uint32_t size = 0;
};

// return: 0 = tidak ada update (sudah terbaru / ditunda / dilewati),
//         1 = ada update (d terisi), -1 = manifest gagal diambil
int otaDecideUpdate(OtaDecision &d) {
  if (otaBusy || !netOnline()) return 0;
  if (otaRollbackNeeded) {
    Serial.println("[OTA] Rollback tertunda didahulukan.");
    return 0;
  }
  // v1.1.1: fetch manifest DULU, baru putuskan soal TRIAL — versi perbaikan
  // (latest > pending) boleh menggantikan trial yang sedang berjalan.
  JsonDocument doc;
  String err;
  if (!otaFetchManifest(doc, err)) {
    Serial.println("[OTA] " + err);
    return -1;
  }
  if (String(doc["board"] | "") != String(OTA_BOARD)) {
    Serial.println("[OTA] Manifest bukan untuk board ini.");
    return 0;
  }
  JsonObject latest = doc["latest"];
  String ver = latest["version"] | "";
  if (otaPending.length() && otaPending != otaLastGood) {
    if (otaCmpVer(ver, otaPending) <= 0) {
      Serial.println("[OTA] Masih TRIAL, cek update ditunda (tidak ada versi lebih baru).");
      return 0;
    }
    Serial.println("[OTA] Versi perbaikan " + ver + " tersedia saat TRIAL — lanjut update.");
  }
  if (otaCmpVer(ver, String(FW_VERSION)) <= 0) {
    Serial.println("[OTA] Sudah versi terbaru.");
    return 0;
  }
  if (otaIsBlacklisted(ver)) {
    Serial.println("[OTA] Versi " + ver + " di-blacklist, dilewati.");
    return 0;
  }
  Serial.println("[OTA] Versi baru tersedia: " + ver);
  d.version = ver;
  d.url = latest["url"] | "";
  d.md5 = latest["md5"] | "";
  d.sha256 = latest["sha256"] | "";
  d.size = latest["size"] | 0u;
  return 1;
}

void otaApplyUpdate(const OtaDecision &d) {
  otaEnterSafeState();
  bool ok = otaDownloadAndFlash(d.url.c_str(), d.md5.c_str(), d.sha256.c_str(),
                                d.size, d.version);
  otaBusy = false;
  if (ok) {
    otaPending = d.version;
    otaAttempts = 0;
    otaSaveState();
    otaReport("updated", d.version);
    delay(500);
    ESP.restart();
  } else {
    otaReport("failed", d.version);
    setPompa(true);
  }
}

void otaCheckNow() {
  if (otaBusy || !netOnline()) return;
  OtaDecision d;
  if (otaDecideUpdate(d) == 1) otaApplyUpdate(d);
}

// Rollback gagal: naikkan langkah backoff (maks 3), jadwalkan coba berikutnya.
void otaRollbackFail() {
  if (otaRbStep < 3) otaRbStep++;
  otaRbNext = millis() + otaRbDelayMs(otaRbStep);
  otaSaveState();
  Serial.printf("[OTA] Rollback gagal, coba lagi dalam %lu detik (langkah %d).\n",
                (unsigned long)(otaRbDelayMs(otaRbStep) / 1000), otaRbStep);
}

void otaRollback() {
  JsonDocument doc;
  String err;
  if (!otaFetchManifest(doc, err)) {
    Serial.println("[OTA] Rollback gagal: " + err);
    otaRollbackFail();
    return;
  }
  JsonObject stable = doc["stable"];
  String ver = stable["version"] | "";
  if (ver.length() == 0) {
    Serial.println("[OTA] Manifest tidak punya versi stable.");
    otaRollbackFail();
    return;
  }
  Serial.println("[OTA] Rollback ke stabil " + ver);
  otaEnterSafeState();
  bool ok = otaDownloadAndFlash(stable["url"] | "", stable["md5"] | "",
                                stable["sha256"] | "", stable["size"] | 0u, ver);
  otaBusy = false;
  if (ok) {
    otaPending = ver;
    otaLastGood = ver;
    otaRollbackNeeded = false;
    otaRbStep = 0;
    otaRbNext = 0;
    otaSaveState();
    otaReport("rollback", ver);
    delay(500);
    ESP.restart();
  } else {
    otaReport("rollback_failed", ver);
    setPompa(true);
    otaRollbackFail();
  }
}

// Dipanggil di setup() setelah initNetwork(): load state + deteksi rollback
// yang sudah dijadwalkan (attempts > MAX dari state tersimpan).
// v1.1.1: TIDAK ada increment attempts di sini — boot yang mati WiFi / mati
// listrik sebelum health check jalan JANGAN dihitung sebagai trial gagal.
// Attempts hanya naik di otaTick, sekali per boot, saat health check
// benar-benar jalan (butuh netOnline).
void otaBoot() {
  otaLoadState();
  if (otaLastGood.length() == 0) {
    otaLastGood = String(FW_VERSION);
    otaSaveState();
  }
  if (otaPending.length() && otaPending != otaLastGood) {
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

// Jitter deterministik 0–29 menit dari hash FNV-1a device ID — perangkat
// tidak semuanya cek manifest di menit yang sama.
int otaDailyJitterMin() {
  uint32_t h = 2166136261UL;
  for (size_t i = 0; i < cfgDeviceId.length(); ++i) {
    h ^= (uint8_t)cfgDeviceId[i];
    h *= 16777619UL;
  }
  return (int)(h % 30);
}

// Dipanggil tiap loop(): validasi TRIAL, rollback tertunda, cek harian 03:00 WIB.
void otaTick(uint32_t now) {
  if (otaBusy || !netConfigured) return;
  // Reboot terjadwal setelah health check TRIAL gagal: pompa tetap nyala,
  // feeder diparkir tertutup, lalu restart supaya attempts maju.
  if (otaRebootAt != 0 && due(now, otaRebootAt)) {
    otaRebootAt = 0;
    setPompa(true);
    if (feederEnabled() && feederOpen) {
      feeder.write(SERVO_CLOSED_DEG);
      feederOpen = false;
    }
    Serial.println("[OTA] Reboot untuk percobaan TRIAL berikutnya.");
    delay(100);
    ESP.restart();
  }
  // Rollback tertunda — hanya dicoba kalau sudah waktunya (backoff).
  if (otaRollbackNeeded && netOnline()) {
    if (otaRbNext == 0 || due(now, otaRbNext)) {
      otaRollback();
    }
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
      // Health check GAGAL: ini satu-satunya tempat attempts naik.
      otaAttempts++;
      otaSaveState();
      otaReport("health_failed", otaPending);
      if (otaAttempts > OTA_MAX_TRIAL_BOOTS) {
        Serial.println("[OTA] Health check GAGAL 3x, rollback ke stabil dijadwalkan.");
        otaBlacklist += "," + otaPending + ",";
        otaPending = "";
        otaRollbackNeeded = true;
        otaSaveState();
      } else {
        // Belum capai batas: jadwalkan reboot ~30 detik supaya attempts
        // maju menuju rollback (tanpa ini TRIAL macet selamanya).
        otaRebootAt = now + OTA_TRIAL_FAIL_REBOOT_MS;
        Serial.printf("[OTA] Health check GAGAL (percobaan ke-%d) — reboot dalam 30 detik.\n",
                      otaAttempts);
      }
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
  // Cek harian jam 03:00 WIB + jitter 0–30 menit (WIB = UTC+7).
  // Perangkat yang boot jam 03:25 dengan jitter 10 tetap cek hari itu
  // (menit 25 >= 10), dan dayWib mencegah cek dua kali sehari.
  time_t epoch = time(nullptr) + 7 * 3600;
  int dayWib = (int)(epoch / 86400);
  int hourWib = (int)((epoch % 86400) / 3600);
  int minWib = (int)((epoch % 3600) / 60);
  if (hourWib == OTA_CHECK_HOUR_WIB && minWib >= otaDailyJitterMin()
      && dayWib != otaLastCheckDayWib) {
    otaLastCheckDayWib = dayWib;
    otaSaveState();
    otaCheckNow();
  }
}

// Perintah Serial: 'U' cek update sekarang, 'V' tampilkan status OTA,
// 'S' tampilkan status WiFi lengkap (v1.4.1), 'D' diagnosis koneksi (v1.4.2).
void handleOtaSerial() {
  while (Serial.available() > 0) {
    char cmd = Serial.read();
    if (cmd == 'U' || cmd == 'u') {
      Serial.println("[OTA] Cek update manual...");
      otaCheckNow();
    } else if (cmd == 'D' || cmd == 'd') {
      // v1.4.2: tes koneksi bertahap DNS -> TCP -> TLS -> HTTPS.
      netDiagnose();
    } else if (cmd == 'S' || cmd == 's') {
      // v1.4.1: status WiFi lengkap — jaringan, IP, sinyal, daftar tersimpan.
      Serial.printf("[WIFI] Status: %s\n", WiFi.status() == WL_CONNECTED ? "TERSAMBUNG" : "OFFLINE");
      if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("[WIFI] SSID: %s | IP: %s | RSSI: %d dBm\n",
                      WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
      }
      Serial.printf("[WIFI] Jaringan tersimpan (%d): ", savedWifiCount);
      for (int i = 0; i < savedWifiCount; ++i) {
        if (i) Serial.print(", ");
        Serial.print(savedWifi[i].ssid);
      }
      Serial.println();
      Serial.printf("[WIFI] State: %s | Mode: %s | Portal: %s\n",
                    wifiStateText(),
                    WiFi.getMode() == WIFI_AP_STA ? "AP+STA" : "STA",
                    portalActive ? "aktif" : "mati");
    } else if (cmd == 'V' || cmd == 'v') {
      Serial.printf("[OTA] FW %s | pending=%s | attempts=%d | lastGood=%s | blacklist=%s | rollback=%s | rbstep=%d | manifest=%s\n",
                    FW_VERSION, otaPending.c_str(), otaAttempts, otaLastGood.c_str(),
                    otaBlacklist.c_str(), otaRollbackNeeded ? "ya" : "tidak",
                    otaRbStep, netOtaManifestUrl().c_str());
    } else if (cmd == 'W' || cmd == 'w') {
      Serial.println("[PORTAL] Paksa nyala lewat Serial...");
      portalStart();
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
