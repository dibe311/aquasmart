// Provisioning NVS AquaSmart — SEKALI PAKAI, via USB + Serial Monitor.
// Menulis WiFi + device key + alamat backend ke flash (Preferences namespace
// "aquasmart") supaya firmware v1.1.0 (hasil CI, tanpa kredensial) bisa jalan.
// Cara pakai: upload sketch ini via USB, buka Serial Monitor (115200), ketik:
//   SSID <nama wifi>
//   PASS <sandi wifi>
//   KEY <device key>
//   ID <device id, mis. AQS-KOLAM-01>
//   API <url backend, mis. https://8080-....instabox.tech>
//   OTA <url manifest, kosongkan untuk pakai API + /api/firmware/manifest>
// Lalu ketik SHOW untuk memeriksa, dan flash kembali firmware aquasmart_esp32.
// PERINGATAN: jangan pernah paste kredensial ke chat atau commit ke git.
// Nilai PASS/KEY tidak pernah ditampilkan kembali oleh sketch ini.
#include <Arduino.h>
#include <Preferences.h>

Preferences prefs;

void showConfig() {
  prefs.begin("aquasmart", true);
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  String key = prefs.getString("key", "");
  String id = prefs.getString("id", "");
  String api = prefs.getString("api", "");
  String ota = prefs.getString("ota_url", "");
  prefs.end();
  Serial.println("--- Konfigurasi NVS (namespace aquasmart) ---");
  Serial.printf("SSID : %s\n", ssid.length() ? ssid.c_str() : "(kosong)");
  Serial.printf("PASS : %s\n", pass.length() ? "(terisi)" : "(kosong)");
  Serial.printf("KEY  : %s\n", key.length() ? "(terisi)" : "(kosong)");
  Serial.printf("ID   : %s\n", id.length() ? id.c_str() : "(kosong)");
  Serial.printf("API  : %s\n", api.length() ? api.c_str() : "(kosong, pakai config.local.h)");
  Serial.printf("OTA  : %s\n", ota.length() ? ota.c_str() : "(kosong, pakai API + /api/firmware/manifest)");
  Serial.println("----------------------------------------------");
}

void setKey(const String &key, const String &value) {
  prefs.begin("aquasmart", false);
  prefs.putString(key.c_str(), value);
  prefs.end();
  Serial.printf("[NVS] %s tersimpan (%u karakter).\n", key.c_str(), value.length());
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== AquaSmart NVS Provisioning ===");
  Serial.println("Perintah: SSID / PASS / KEY / ID / API / OTA <nilai> | SHOW | CLEAR | HELP");
  Serial.println("Contoh: SSID DEN JAKA");
  showConfig();
}

void loop() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.length() == 0) return;
  int sp = line.indexOf(' ');
  String cmd = sp < 0 ? line : line.substring(0, sp);
  String val = sp < 0 ? "" : line.substring(sp + 1);
  cmd.toUpperCase();
  if (cmd == "SSID" && val.length()) setKey("ssid", val);
  else if (cmd == "PASS" && val.length()) setKey("pass", val);
  else if (cmd == "KEY" && val.length()) setKey("key", val);
  else if (cmd == "ID" && val.length()) setKey("id", val);
  else if (cmd == "API" && val.length()) setKey("api", val);
  else if (cmd == "OTA" && val.length()) setKey("ota_url", val);
  else if (cmd == "SHOW") showConfig();
  else if (cmd == "CLEAR") {
    prefs.begin("aquasmart", false);
    prefs.clear();
    prefs.end();
    Serial.println("[NVS] Semua kunci dihapus.");
  } else if (cmd == "HELP") {
    Serial.println("SSID / PASS / KEY / ID / API / OTA <nilai> | SHOW | CLEAR | HELP");
  } else {
    Serial.println("Perintah tidak dikenal. Ketik HELP.");
  }
}
