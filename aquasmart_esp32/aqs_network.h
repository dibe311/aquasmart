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
//
// v1.4.0: multi-WiFi — daftar jaringan tersimpan (NVS kunci "wifi_nets",
// JSON, maks 5). Saat offline, device SELALU scan dan mencoba jaringan
// tersimpan yang ketemu (sinyal terkuat dulu), lalu scan ulang berkala.
// Portal tetap jadi jalan tambah jaringan baru (disimpan ke daftar, bukan
// menimpa satu-satunya SSID seperti dulu).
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

// ---- v1.4.0: daftar jaringan WiFi tersimpan (multi-WiFi) ----
// Disimpan di NVS kunci "wifi_nets" sebagai JSON:
//   [{"s":"SSID1","p":"pass1"},{"s":"SSID2","p":"pass2"}]
// Urutan = prioritas (paling baru di depan). Kunci lama "ssid"/"pass" tetap
// ditulis (= jaringan pertama) supaya tools/provision_nvs dan kode lama
// tetap jalan.
static const int WIFI_MAX_SAVED = 5;
struct SavedWifi { String ssid; String pass; };
static SavedWifi savedWifi[WIFI_MAX_SAVED];
static int savedWifiCount = 0;

static String wifiNetsJson() {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < savedWifiCount; ++i) {
    JsonObject o = arr.add<JsonObject>();
    o["s"] = savedWifi[i].ssid;
    o["p"] = savedWifi[i].pass;
  }
  String out;
  serializeJson(doc, out);
  return out;
}

static void wifiSaveList() {
  Preferences prefs;
  if (!prefs.begin("aquasmart", false)) return;
  prefs.putString("wifi_nets", wifiNetsJson());
  if (savedWifiCount > 0) {
    prefs.putString("ssid", savedWifi[0].ssid);
    prefs.putString("pass", savedWifi[0].pass);
  }
  prefs.end();
}

// Masukkan jaringan ke daftar (paling depan = prioritas tertinggi).
// Kalau SSID sudah ada, password diupdate dan dipindah ke depan.
static void wifiUpsert(const String &ssid, const String &pass) {
  if (ssid.length() == 0 || ssid.length() > 32) return;
  int at = -1;
  for (int i = 0; i < savedWifiCount; ++i) {
    if (savedWifi[i].ssid == ssid) { at = i; break; }
  }
  if (at == 0) {
    savedWifi[0].pass = pass;
  } else if (at > 0) {
    SavedWifi w = savedWifi[at];
    for (int i = at; i > 0; --i) savedWifi[i] = savedWifi[i - 1];
    savedWifi[0] = w;
    savedWifi[0].pass = pass;
  } else {
    if (savedWifiCount < WIFI_MAX_SAVED) ++savedWifiCount;
    for (int i = savedWifiCount - 1; i > 0; --i) savedWifi[i] = savedWifi[i - 1];
    savedWifi[0].ssid = ssid;
    savedWifi[0].pass = pass;
  }
  wifiSaveList();
}

// Muat daftar dari NVS. Kalau kunci "wifi_nets" belum ada, daftar diisi dari
// NVS lama ("ssid"/"pass") lalu dari config.local.h (migrasi sekali jalan).
static void wifiLoadList() {
  savedWifiCount = 0;
  Preferences prefs;
  if (!prefs.begin("aquasmart", false)) return;
  String raw = prefs.getString("wifi_nets", "");
  if (raw.length()) {
    JsonDocument doc;
    if (!deserializeJson(doc, raw)) {
      JsonArray arr = doc.as<JsonArray>();
      for (JsonObject o : arr) {
        if (savedWifiCount >= WIFI_MAX_SAVED) break;
        String s = o["s"].as<String>();
        String p = o["p"].as<String>();
        if (s.length() && s.length() <= 32) {
          savedWifi[savedWifiCount].ssid = s;
          savedWifi[savedWifiCount].pass = p;
          ++savedWifiCount;
        }
      }
      cfgFromNvs = true;
    }
  }
  bool seeded = false;
  auto seedOne = [&](const String &s, const String &p) {
    if (s.length() == 0 || s.length() > 32 || s == "GANTI_SEBELUM_UPLOAD") return;
    for (int i = 0; i < savedWifiCount; ++i) {
      if (savedWifi[i].ssid == s) return;
    }
    if (savedWifiCount < WIFI_MAX_SAVED) {
      savedWifi[savedWifiCount].ssid = s;
      savedWifi[savedWifiCount].pass = p;
      ++savedWifiCount;
      seeded = true;
    }
  };
  String legacySsid = prefs.getString("ssid", "");
  String legacyPass = prefs.getString("pass", "");
  if (legacySsid.length()) cfgFromNvs = true;
  seedOne(legacySsid, legacyPass);
  seedOne(String(WIFI_SSID), String(WIFI_PASSWORD));
  if (seeded || raw.length() == 0) {
    // Simpan hasil migrasi / daftar awal — pakai handle prefs yang sudah
    // terbuka (jangan buka namespace yang sama dua kali).
    prefs.putString("wifi_nets", wifiNetsJson());
    if (savedWifiCount > 0) {
      prefs.putString("ssid", savedWifi[0].ssid);
      prefs.putString("pass", savedWifi[0].pass);
    }
  }
  prefs.end();
  // cfgSsid/cfgPass = jaringan prioritas tertinggi (dipakai pesan boot +
  // kode lain yang baca satu SSID). Kalau daftar kosong, berisi placeholder
  // dari config.local.h sehingga netConfigured jadi false.
  if (savedWifiCount > 0) {
    cfgSsid = savedWifi[0].ssid;
    cfgPass = savedWifi[0].pass;
  } else {
    cfgSsid = String(WIFI_SSID);
    cfgPass = String(WIFI_PASSWORD);
  }
}

void loadConfigFromNvs() {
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
  // SSID/password WiFi TIDAK dibaca di sini lagi (v1.4.0: diurus wifiLoadList
  // sebagai daftar jaringan tersimpan).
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
    // v1.4.3: timeout dilonggarkan. Endpoint backend yang di-resolve ESP
    // (54.244.18.208) lambat — healthz saja 2,3 detik dari VM cepat — dan
    // verifikasi RSA-2048 di ESP32 juga lambat. Batas lama (handshake 3 dtk,
    // total 2 dtk) membuat handshake yang sehat pun gugur jadi -1.
    secure.setHandshakeTimeout(10);
    if (!http.begin(secure, base + path)) return -1;
  } else {
    if (!netPrivateHttp() || !http.begin(plain, base + path)) return -1;
  }
  http.setConnectTimeout(5000); http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.useHTTP10(true);
  http.addHeader("X-Device-Key", cfgDeviceKey);
  http.addHeader("Content-Type", "application/json");
  int status = payload.length() ? http.POST(payload) : http.GET();
  if (status < 0) {
    // v1.4.2: nama error-nya ikut di-log ("connection failed" / "send failed" /
    // "read timeout" dsb) supaya -1 tidak lagi misterius.
    Serial.printf("[NET] Request gagal: %d (%s)\n", status, http.errorToString(status).c_str());
  }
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
  wifiLoadList();       // v1.4.0: daftar jaringan tersimpan (NVS -> lama -> config.local.h)
  loadConfigFromNvs();  // kunci/id/api/ota_url (SSID/password diurus wifiLoadList)
  netConfigured = savedWifiCount > 0
    && cfgDeviceKey != "GANTI_SEBELUM_UPLOAD"
    && cfgDeviceId != "GANTI_SEBELUM_UPLOAD"
    && cfgApiBase.indexOf("GANTI_SEBELUM_UPLOAD") < 0;
  if (cfgApiBase.startsWith("https://") && !DEVELOPMENT_INSECURE_TLS
      && String(ROOT_CA).indexOf("BEGIN CERTIFICATE") < 0) netConfigured = false;
  if (DEVELOPMENT_INSECURE_TLS) Serial.println("PERINGATAN: verifikasi identitas TLS DIMATIKAN. Hanya untuk pengembangan.");
  netSessionId = "esp32-" + String(uint32_t(ESP.getEfuseMac()), HEX) + "-" + String(esp_random(), HEX);
  // v1.4.0: TIDAK ada WiFi.begin() di sini. State machine (wifiTick) yang
  // scan dulu lalu mencoba jaringan tersimpan yang ketemu (sinyal terkuat
  // dulu). setAutoReconnect(false): retry diurus state machine supaya tidak
  // berebut dengan begin() manual ("sta is connecting, cannot set config").
  if (netConfigured) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    Serial.printf("[WIFI] %d jaringan tersimpan, memindai...\n", savedWifiCount);
  }
  netOfflineAt = millis();
  Serial.println(netConfigured
    ? (cfgFromNvs ? "Konfigurasi jaringan termuat (dari NVS)." : "Konfigurasi jaringan termuat.")
    : "Konfigurasi jaringan belum lengkap: isi WIFI_SSID, WIFI_PASSWORD dan DEVICE_KEY di config.local.h atau provisioning NVS. Sensor tetap jalan.");
}

bool netOnline() { return netConnectedBefore && WiFi.status() == WL_CONNECTED; }

// ---- v1.4.0: state machine multi-WiFi (non-blocking) ----
// Selalu scan dan mencoba jaringan tersimpan yang ketemu, sinyal terkuat
// dulu; kalau semua gagal, tunggu lalu scan ulang. Tidak ada delay() di
// sini — semua tunggu pakai deadline millis() supaya pompa/feeder tetap
// jalan tepat waktu.
static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 10000UL;  // tunggu 1 percobaan
static const uint32_t WIFI_RESCAN_MS = 20000UL;           // jeda antar scan
static const uint32_t WIFI_SCAN_TIMEOUT_MS = 15000UL;
enum WifiState : uint8_t { WIFI_IDLE, WIFI_SCANNING, WIFI_BEGIN_WAIT, WIFI_CONNECTING, WIFI_BACKOFF };
static WifiState wifiState = WIFI_IDLE;
static uint32_t wifiStateAt = 0;
static int wifiTryIndex = 0;
static int wifiCandCount = 0;
static String wifiCandSsid[WIFI_MAX_SAVED];
static String wifiCandPass[WIFI_MAX_SAVED];
static int wifiCandRssi[WIFI_MAX_SAVED];

// Coba kandidat berikutnya; kalau habis, masuk backoff lalu scan ulang.
static void wifiTryNext(uint32_t now) {
  if (wifiTryIndex < wifiCandCount) {
    Serial.printf("[WIFI] Mencoba %s (%d dBm)...\n",
                  wifiCandSsid[wifiTryIndex].c_str(), wifiCandRssi[wifiTryIndex]);
    WiFi.disconnect();
    wifiState = WIFI_BEGIN_WAIT;
    wifiStateAt = now;
  } else {
    wifiState = WIFI_BACKOFF;
    wifiStateAt = now;
  }
}

static void wifiTick(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) { wifiState = WIFI_IDLE; return; }
  // Portal aktif (mode AP_STA) — portal yang pegang radio (scan + retry
  // jaringan tersimpan ada di portalTick). State machine diam dulu.
  if (WiFi.getMode() == WIFI_AP_STA) return;
  switch (wifiState) {
    case WIFI_IDLE: {
      WiFi.scanNetworks(true);  // async: langsung kembali
      wifiState = WIFI_SCANNING;
      wifiStateAt = now;
      break;
    }
    case WIFI_SCANNING: {
      int n = WiFi.scanComplete();
      if (n == -2) {  // scan masih jalan
        if (now - wifiStateAt > WIFI_SCAN_TIMEOUT_MS) {
          WiFi.scanDelete();
          wifiState = WIFI_BACKOFF;
          wifiStateAt = now;
        }
        return;
      }
      wifiCandCount = 0;
      if (n > 0) {
        for (int i = 0; i < n; ++i) {
          String ssid = WiFi.SSID(i);
          for (int j = 0; j < savedWifiCount && wifiCandCount < WIFI_MAX_SAVED; ++j) {
            if (savedWifi[j].ssid == ssid) {
              wifiCandSsid[wifiCandCount] = ssid;
              wifiCandPass[wifiCandCount] = savedWifi[j].pass;
              wifiCandRssi[wifiCandCount] = WiFi.RSSI(i);
              ++wifiCandCount;
              break;
            }
          }
        }
        // Urutkan kandidat: sinyal terkuat dulu.
        for (int a = 0; a < wifiCandCount; ++a) {
          for (int b = a + 1; b < wifiCandCount; ++b) {
            if (wifiCandRssi[b] > wifiCandRssi[a]) {
              String ts = wifiCandSsid[a]; wifiCandSsid[a] = wifiCandSsid[b]; wifiCandSsid[b] = ts;
              String tp = wifiCandPass[a]; wifiCandPass[a] = wifiCandPass[b]; wifiCandPass[b] = tp;
              int tr = wifiCandRssi[a]; wifiCandRssi[a] = wifiCandRssi[b]; wifiCandRssi[b] = tr;
            }
          }
        }
        WiFi.scanDelete();
      } else if (n == -1) {
        WiFi.scanDelete();
      }
      if (wifiCandCount == 0) {
        Serial.println("[WIFI] Scan selesai: tidak ada jaringan tersimpan di sekitar.");
        wifiState = WIFI_BACKOFF;
        wifiStateAt = now;
      } else {
        wifiTryIndex = 0;
        wifiTryNext(now);
      }
      break;
    }
    case WIFI_BEGIN_WAIT: {
      // begin() hanya kalau stack tidak sedang mencoba nyambung (menghindari
      // "sta is connecting, cannot set config").
      wl_status_t st = WiFi.status();
      if (st == WL_DISCONNECTED || st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL
          || now - wifiStateAt > 1000UL) {
        WiFi.begin(wifiCandSsid[wifiTryIndex].c_str(), wifiCandPass[wifiTryIndex].c_str());
        wifiState = WIFI_CONNECTING;
        wifiStateAt = now;
      }
      break;
    }
    case WIFI_CONNECTING: {
      if (WiFi.status() == WL_CONNECTED) { wifiState = WIFI_IDLE; return; }
      bool failed = WiFi.status() == WL_CONNECT_FAILED
                    || (now - wifiStateAt >= WIFI_CONNECT_TIMEOUT_MS);
      if (failed) {
        Serial.printf("[WIFI] Gagal tersambung ke %s.\n", wifiCandSsid[wifiTryIndex].c_str());
        ++wifiTryIndex;
        wifiTryNext(now);
      }
      break;
    }
    case WIFI_BACKOFF: {
      if (now - wifiStateAt >= WIFI_RESCAN_MS) wifiState = WIFI_IDLE;
      break;
    }
  }
}

// ---- v1.4.1: teks status WiFi untuk LCD + Serial ----
// Dua baris 16 kolom untuk halaman WiFi di LCD (dipakai updateDisplay di .ino).
String wifiLcdLine0() {
  if (WiFi.status() == WL_CONNECTED) {
    return ("WiFi:" + WiFi.SSID()).substring(0, 16);
  }
  if (WiFi.getMode() == WIFI_AP_STA) return "WiFi: PORTAL";
  return "WiFi: OFFLINE";
}

String wifiLcdLine1() {
  if (WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString();  // IPv4 maks 15 karakter, muat 16 kolom
  }
  if (WiFi.getMode() == WIFI_AP_STA) return String(PORTAL_AP_SSID);
  switch (wifiState) {
    case WIFI_SCANNING: return "memindai...";
    case WIFI_CONNECTING:
    case WIFI_BEGIN_WAIT: return "menyambung...";
    case WIFI_BACKOFF: return "coba lagi...";
    default: return "tidak ada sinyal";
  }
}

static const char *wifiStateText() {
  switch (wifiState) {
    case WIFI_IDLE: return "idle";
    case WIFI_SCANNING: return "memindai";
    case WIFI_BEGIN_WAIT: return "menunggu begin";
    case WIFI_CONNECTING: return "menyambung";
    case WIFI_BACKOFF: return "backoff";
  }
  return "?";
}

// ---- v1.4.2: diagnosis koneksi bertahap (perintah Serial 'D') ----
// Tes DNS -> TCP -> TLS -> HTTPS ke backend, satu tahap sekali, supaya
// ketahuan persis di tahap mana koneksi mati (bukan cuma "-1").
// Langkah TLS pakai HOSTNAME (bukan IP) supaya SNI benar — server ini
// shared hosting, sertifikatnya dipilih berdasarkan SNI.
static String netHostOf(const String &url) {
  int s = url.indexOf("://");
  if (s < 0) return url;
  String rest = url.substring(s + 3);
  int slash = rest.indexOf('/');
  return slash < 0 ? rest : rest.substring(0, slash);
}

void netDiagnose() {
  // v1.4.4: beri makan watchdog di antara langkah — tiap langkah bisa blokir
  // sampai timeout-nya (5-10 dtk) dan kalau ditumpuk dengan telemetri di
  // iterasi loop yang sama bisa lewat 30 dtk -> watchdog panic + reboot.
  // (esp_task_wdt_reset aman dipanggil walau WDT belum aktif; .ino sudah
  // include <esp_task_wdt.h> sebelum header ini.)
  esp_task_wdt_reset();
  Serial.println("[DIAG] Tes koneksi backend bertahap...");
  if (!netConfigured) { Serial.println("[DIAG] Konfigurasi jaringan belum lengkap."); return; }
  if (WiFi.status() != WL_CONNECTED) { Serial.println("[DIAG] WiFi belum tersambung."); return; }
  String host = netHostOf(cfgApiBase);
  Serial.printf("[DIAG] Host: %s\n", host.c_str());
  // 1. DNS
  IPAddress ip;
  if (!WiFi.hostByName(host.c_str(), ip)) {
    Serial.println("[DIAG] 1. DNS: GAGAL (host tidak ter-resolve)");
    return;
  }
  Serial.printf("[DIAG] 1. DNS: OK -> %s\n", ip.toString().c_str());
  esp_task_wdt_reset();
  // 2. TCP 443
  WiFiClient tcp;
  tcp.setTimeout(5000);
  if (!tcp.connect(ip, 443)) {
    Serial.println("[DIAG] 2. TCP 443: GAGAL (tidak bisa nyambung ke port 443)");
    return;
  }
  Serial.println("[DIAG] 2. TCP 443: OK");
  tcp.stop();
  esp_task_wdt_reset();
  // 3. TLS handshake (pakai hostname supaya SNI benar)
  WiFiClientSecure secure;
  if (DEVELOPMENT_INSECURE_TLS) secure.setInsecure(); else secure.setCACert(ROOT_CA);
  secure.setHandshakeTimeout(10);
  if (!secure.connect(host.c_str(), 443)) {
    Serial.println("[DIAG] 3. TLS handshake: GAGAL (sertifikat / jam / timeout)");
    Serial.printf("[DIAG]    Jam ESP sekarang: %ld (harus > 1704067200)\n", (long)time(nullptr));
    return;
  }
  Serial.println("[DIAG] 3. TLS handshake: OK");
  secure.stop();
  esp_task_wdt_reset();
  // 4. HTTPS GET /healthz
  WiFiClientSecure s2;
  if (DEVELOPMENT_INSECURE_TLS) s2.setInsecure(); else s2.setCACert(ROOT_CA);
  s2.setHandshakeTimeout(10);
  HTTPClient http;
  if (!http.begin(s2, "https://" + host + "/healthz")) {
    Serial.println("[DIAG] 4. HTTPS: http.begin gagal");
    return;
  }
  http.setConnectTimeout(5000);
  http.setTimeout(10000);
  int status = http.GET();
  Serial.printf("[DIAG] 4. HTTPS GET /healthz: HTTP %d (%s)\n",
                status, http.errorToString(status).c_str());
  http.end();
  esp_task_wdt_reset();
}

void networkTick(uint32_t now) {
  if (!netConfigured) return;
  bool connected = WiFi.status() == WL_CONNECTED;
  if (!connected) {
    if (netConnectedBefore) {
      netOfflineAt = now; netConnectedBefore = false;
      Serial.println("[WIFI] Koneksi terputus, memindai jaringan tersimpan...");
      wifiState = WIFI_IDLE;
      wifiStateAt = now;
    }
    // v1.4.0: state machine multi-WiFi (scan -> coba kandidat -> backoff).
    // v1.1.1: backstop "offline > 5 menit -> ESP.restart()" TETAP DIHAPUS.
    // Restart paksa saat WiFi mati justru membunuh sensor/aktuator yang
    // masih jalan dan bisa mengulang loop reboot tanpa pernah memperbaiki WiFi.
    wifiTick(now);
    return;
  }
  if (!netConnectedBefore) {
    netConnectedBefore = true; netFailures = 0;
    Serial.printf("WiFi tersambung ke %s, IP %s\n",
                  WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
    configTime(0, 0, NTP_SERVER);
    netNextNetwork = now;
  }
  // Jangan kirim apa pun sebelum jam NTP sinkron (created_at harus valid).
  if (time(nullptr) < 1704067200 || !due(now, netNextNetwork)) return;
  if (netPendingTelemetry.length() || due(now, netNextTelemetry)) {
    if (!netPendingTelemetry.length()) netBuildTelemetry();
    String response;
    esp_task_wdt_reset();  // v1.4.4: request bisa blokir sampai 10 dtk
    int status = netRequestApi("/api/devices/" + cfgDeviceId + "/telemetry",
                               netPendingTelemetry, response);
    esp_task_wdt_reset();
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
