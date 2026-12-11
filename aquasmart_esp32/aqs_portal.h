#pragma once

// v1.2.0: portal setup WiFi ala HP/laptop — ESP scan jaringan sekitar,
// buka hotspot sendiri, HP/laptop sambung ke situ, pilih jaringan, isi
// password, ESP simpan ke NVS lalu restart + nyambung. Tidak butuh backend,
// jadi jalan saat device offline total (kasus 4 Des: hotspot mati + NVS
// kosong = tidak ada cara ganti WiFi tanpa USB).
//
// v1.4.0: simpan WiFi jadi TAMBAH ke daftar jaringan tersimpan (maks 5),
// bukan menimpa satu-satunya SSID. SSID yang sama = password diupdate.
// Selama portal nyala, portal ikut mencoba jaringan tersimpan yang ketemu
// di scan — kalau tersambung, portal mati sendiri.
//
// Cara pakai:
//   - Otomatis: kalau offline > PORTAL_OFFLINE_SECS (60 dtk), portal nyala
//     sendiri. Hotspot: PORTAL_AP_SSID (terbuka, tanpa password — standar
//     portal setup; password WiFi yang diisi lewat form tetap hanya
//     tersimpan di NVS device, tidak dikirim ke mana-mana).
//   - Paksa: ketik 'W' di Serial Monitor (berguna buat demo/tes).
//   - Buka di HP/laptop: sambung ke hotspot AquaSmart-Setup, halaman setup
//     kebuka sendiri (captive portal); kalau tidak, buka http://192.168.4.1
//   - Pilih jaringan -> isi password -> Simpan -> device restart dan
//     nyambung ke jaringan baru. Portal mati sendiri kalau WiFi tersambung.
//
// Ringan (flash sudah 93% penuh): WebServer + DNSServer bawaan core, scan
// async (tidak menahan loop — katup pakan 1,5 dtk tetap tepat waktu), HTML
// minimal tanpa library tambahan. Scan hanya baca, tidak mengubah kredensial
// sampai user menekan Simpan.
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include "aqs_common.h"
#include "aqs_network.h"  // netConnectedBefore, netOfflineAt, cfgSsid

static DNSServer portalDns;
static WebServer portalServer(80);
static bool portalActive = false;
static bool portalScanDone = false;
static uint32_t portalStartedAt = 0;
static uint32_t portalLastScan = 0;   // v1.4.0: scan ulang berkala saat portal nyala
static uint32_t portalLastTry = 0;    // v1.4.0: jeda antar percobaan konek portal

// Daftar jaringan hasil scan (disimpan ringkas, maks 12).
static const int PORTAL_MAX_NET = 12;
static String portalSsid[PORTAL_MAX_NET];
static int portalRssi[PORTAL_MAX_NET];
static bool portalSecured[PORTAL_MAX_NET];
static int portalNetCount = 0;

static String portalEscapeHtml(const String &s) {
  String o;
  o.reserve(s.length());
  for (size_t i = 0; i < s.length(); ++i) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

// Simpan SSID + password WiFi ke daftar jaringan tersimpan (v1.4.0:
// wifiUpsert di aqs_network.h — tambah baru / update password SSID lama,
// maks 5, kunci lama "ssid"/"pass" ikut disetel ke jaringan ini).
static bool portalSaveWifi(const String &ssid, const String &pass) {
  wifiUpsert(ssid, pass);
  return savedWifiCount > 0 && savedWifi[0].ssid == ssid;
}

static void portalStartScan() {
  portalScanDone = false;
  portalNetCount = 0;
  portalLastScan = millis();
  WiFi.scanNetworks(true);  // async: langsung kembali, hasil dicek di portalTick
}

static void portalHandleRoot() {
  String h = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
             "<meta name='viewport' content='width=device-width,initial-scale=1'>"
             "<title>AquaSmart WiFi</title><style>"
             "body{font-family:sans-serif;margin:20px}button{display:block;width:100%;"
             "text-align:left;padding:12px;margin:6px 0;font-size:16px}"
             "input{width:100%;padding:12px;margin:6px 0;font-size:16px;box-sizing:border-box}"
             "</style></head><body><h2>AquaSmart — Setup WiFi</h2>";
  h += "<p>Status: ";
  h += (WiFi.status() == WL_CONNECTED) ? "tersambung ke " + portalEscapeHtml(WiFi.SSID())
                                        : "offline (belum tersambung)";
  h += "</p>";
  h += "<p>Jaringan tersimpan: ";
  if (savedWifiCount == 0) {
    h += "belum ada";
  } else {
    for (int i = 0; i < savedWifiCount; ++i) {
      if (i) h += ", ";
      h += portalEscapeHtml(savedWifi[i].ssid);
    }
  }
  h += " (maks 5, yang baru disimpan jadi prioritas)</p>";
  if (!portalScanDone) {
    h += "<p>Memindai jaringan WiFi di sekitar...</p>";
  } else if (portalNetCount == 0) {
    h += "<p>Tidak ada jaringan ditemukan. <a href='/scan'>Scan ulang</a></p>";
  } else {
    h += "<p>Klik jaringan, lalu isi password:</p>";
    for (int i = 0; i < portalNetCount; ++i) {
      h += "<button onclick=\"document.getElementById('ssid').value='"
           + portalEscapeHtml(portalSsid[i])
           + "'\">" + portalEscapeHtml(portalSsid[i]) + " (" + String(portalRssi[i])
           + " dBm" + (portalSecured[i] ? ", terkunci" : ", terbuka") + ")</button>";
    }
    h += "<p><a href='/scan'>Scan ulang</a></p>";
  }
  h += "<form action='/connect' method='POST'>"
       "<input id='ssid' name='ssid' placeholder='Nama WiFi (SSID)' required>"
       "<input name='pass' type='password' placeholder='Password WiFi (kosongkan kalau terbuka)'>"
       "<input type='submit' value='Simpan &amp; Sambungkan'></form>"
       "<p>Setelah disimpan, device restart dan menyambung ke WiFi baru. "
       "Sambungkan lagi HP/laptop ke WiFi biasa.</p></body></html>";
  portalServer.send(200, "text/html", h);
}

static void portalHandleScan() {
  portalStartScan();
  portalServer.sendHeader("Location", "/");
  portalServer.send(302, "text/plain", "");
}

static void portalHandleConnect() {
  String ssid = portalServer.arg("ssid");
  String pass = portalServer.arg("pass");
  ssid.trim();
  if (ssid.length() == 0 || ssid.length() > 32) {
    portalServer.send(400, "text/html",
                      "<h2>SSID kosong / tidak valid.</h2><a href='/'>Kembali</a>");
    return;
  }
  // Password WiFi WPA2 minimal 8 karakter — kecuali jaringan terbuka.
  bool secured = true;
  for (int i = 0; i < portalNetCount; ++i) {
    if (portalSsid[i] == ssid) { secured = portalSecured[i]; break; }
  }
  if (secured && pass.length() > 0 && pass.length() < 8) {
    portalServer.send(400, "text/html",
                      "<h2>Password WiFi minimal 8 karakter.</h2><a href='/'>Kembali</a>");
    return;
  }
  if (!portalSaveWifi(ssid, pass)) {
    portalServer.send(500, "text/html",
                      "<h2>Gagal menyimpan ke NVS.</h2><a href='/'>Kembali</a>");
    return;
  }
  Serial.printf("[PORTAL] WiFi baru tersimpan: %s. Restart...\n", ssid.c_str());
  portalServer.send(200, "text/html",
                    "<h2>WiFi tersimpan!</h2><p>Device restart dan menyambung ke <b>"
                    + portalEscapeHtml(ssid)
                    + "</b>. Sambungkan lagi HP/laptop ke WiFi biasa.</p>");
  delay(800);
  ESP.restart();
}

static void portalStart() {
  if (portalActive) return;
  // v1.4.0: state machine WiFi diam selama portal aktif (portal yang pegang
  // radio). Bersihkan hasil scan lama supaya scan portal mulai bersih.
  wifiState = WIFI_IDLE;
  WiFi.scanDelete();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(PORTAL_AP_SSID);
  portalDns.start(53, "*", WiFi.softAPIP());  // semua DNS -> 192.168.4.1 (captive portal)
  portalServer.on("/", HTTP_GET, portalHandleRoot);
  portalServer.on("/scan", HTTP_GET, portalHandleScan);
  portalServer.on("/connect", HTTP_POST, portalHandleConnect);
  portalServer.onNotFound([]() {
    portalServer.sendHeader("Location", "/");
    portalServer.send(302, "text/plain", "");
  });
  portalServer.begin();
  portalActive = true;
  portalStartedAt = millis();
  portalStartScan();
  Serial.printf("[PORTAL] Hotspot '%s' nyala. Sambung HP/laptop, buka http://192.168.4.1\n",
                PORTAL_AP_SSID);
}

static void portalStop() {
  if (!portalActive) return;
  portalServer.stop();
  portalDns.stop();
  WiFi.mode(WIFI_STA);
  portalActive = false;
  Serial.println("[PORTAL] Portal mati (WiFi tersambung).");
}

// Dipanggil tiap loop(). Cepat: DNS + handleClient + cek hasil scan async.
// Scan async tidak menahan loop, jadi katup pakan 1,5 dtk tetap tepat waktu.
static void portalTick(uint32_t now) {
  if (!portalActive) {
    // Nyala otomatis kalau offline cukup lama. netOfflineAt diset di
    // initNetwork() dan tiap kali koneksi putus — jadi portal nyala 60 dtk
    // setelah boot kalau tidak pernah tersambung sama sekali.
    if ((WiFi.status() != WL_CONNECTED)
        && (now - netOfflineAt >= (uint32_t)PORTAL_OFFLINE_SECS * 1000UL)) {
      portalStart();
    }
    return;
  }
  portalDns.processNextRequest();
  portalServer.handleClient();
  if (!portalScanDone) {
    int n = WiFi.scanComplete();
    if (n >= 0) {
      portalNetCount = n < PORTAL_MAX_NET ? n : PORTAL_MAX_NET;
      for (int i = 0; i < portalNetCount; ++i) {
        portalSsid[i] = WiFi.SSID(i);
        portalRssi[i] = WiFi.RSSI(i);
        portalSecured[i] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
      }
      WiFi.scanDelete();
      portalScanDone = true;
    }
  }
  // v1.4.0: selama portal nyala, scan ulang tiap 30 detik (supaya jaringan
  // tersimpan yang baru muncul ikut ketemu) dan coba sambung ke jaringan
  // tersimpan yang ketemu (sinyal terkuat dulu). Kalau tersambung, portal
  // mati sendiri lewat cek di bawah.
  if (portalScanDone && WiFi.status() != WL_CONNECTED) {
    if (now - portalLastScan >= 30000UL) portalStartScan();
    if (now - portalLastTry >= 10000UL) {
      portalLastTry = now;
      int best = -1;
      for (int i = 0; i < portalNetCount; ++i) {
        for (int j = 0; j < savedWifiCount; ++j) {
          if (portalSsid[i] == savedWifi[j].ssid
              && (best < 0 || portalRssi[i] > portalRssi[best])) best = i;
        }
      }
      if (best >= 0) {
        for (int j = 0; j < savedWifiCount; ++j) {
          if (savedWifi[j].ssid == portalSsid[best]) {
            Serial.printf("[PORTAL] Mencoba jaringan tersimpan %s (%d dBm)...\n",
                          portalSsid[best].c_str(), portalRssi[best]);
            WiFi.begin(portalSsid[best].c_str(), savedWifi[j].pass.c_str());
            break;
          }
        }
      }
    }
  }
  if (WiFi.status() == WL_CONNECTED) portalStop();
}
