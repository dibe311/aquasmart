#pragma once

// Aktuator: pompa (relay) dan feeder (servo). Semuanya non-blocking.
#include <ESP32Servo.h>
#include <Preferences.h>
#include <time.h>
#include "aqs_common.h"

Servo feeder;
bool pompaStatus = false;
bool feederOpen = false;
int feedCount = 0;
uint32_t feederOpenAt = 0, nextFeed = 0;  // nextFeed hanya dipakai mode interval
// Epoch UTC slot pakan terakhir yang sudah diberikan (NVS "aquasmart"/"lastfeed").
// -1 = belum pernah. Mencegah double-feed slot yang sama setelah reboot.
int64_t feedLastSlot = -1;

// Didefinisikan di aqs_ota.h: true selama download/flash OTA — pakan dijeda.
extern bool otaBusy;

inline bool pumpEnabled()   { return ENABLE_PUMP; }
inline bool feederEnabled() { return ENABLE_FEEDER; }

void setPompa(bool nyala) {
  if (!pumpEnabled()) return;
  pompaStatus = nyala;
  bool level = RELAY_ACTIVE_LOW ? !nyala : nyala;
  digitalWrite(PIN_RELAY_POMPA, level ? HIGH : LOW);
}

void initActuators() {
  // Relay: tentukan level OFF dulu sebelum pin jadi OUTPUT supaya tidak berkedip.
  if (pumpEnabled()) {
    digitalWrite(PIN_RELAY_POMPA, RELAY_ACTIVE_LOW ? HIGH : LOW);
    pinMode(PIN_RELAY_POMPA, OUTPUT);
    digitalWrite(PIN_RELAY_POMPA, RELAY_ACTIVE_LOW ? HIGH : LOW);
    setPompa(PUMP_ON_AT_BOOT);
  }
  if (feederEnabled()) {
    ESP32PWM::allocateTimer(0);
    feeder.setPeriodHertz(50);
    feeder.attach(PIN_SERVO_PAKAN, 500, 2400);
    feeder.write(SERVO_CLOSED_DEG);
  }
  // Muat slot pakan terakhir dari NVS supaya reboot tidak double-feed.
  Preferences prefs;
  if (prefs.begin("aquasmart", true)) {
    feedLastSlot = prefs.getLong64("lastfeed", -1);
    prefs.end();
  }
  nextFeed = millis() + FEED_INTERVAL_MS;  // hanya dipakai mode interval
  if (FEED_USE_INTERVAL) {
    Serial.printf("[TIMER] Pakan otomatis: interval %lu detik (mode tes).\n",
                  (unsigned long)(FEED_INTERVAL_MS / 1000));
  } else {
    Serial.printf("[TIMER] Pakan otomatis: %02d:00 & %02d:00 WIB.\n", FEED_HOUR_1, FEED_HOUR_2);
  }
}

void beriPakan() {
  if (!feederEnabled() || feederOpen || otaBusy) return;
  feedCount++;
  Serial.printf("\n[FEEDER #%d] Buka katup pakan (servo %d deg)...\n", feedCount, SERVO_OPEN_DEG);
  feeder.write(SERVO_OPEN_DEG);
  feederOpen = true;
  feederOpenAt = millis();
}

// Epoch UTC untuk slot pakan jam WIB tertentu pada hari ini (acuan waktu UTC `nowUtc`).
time_t feedSlotEpoch(int hourWib, time_t nowUtc) {
  time_t wib = nowUtc + 7 * 3600;              // geser ke skala WIB
  time_t dayStartWib = (wib / 86400) * 86400;  // 00:00 WIB hari ini (skala WIB)
  return dayStartWib + (time_t)hourWib * 3600 - 7 * 3600;  // kembali ke epoch UTC
}

void updateFeeder(uint32_t now) {
  if (!feederEnabled()) return;
  // Katup selalu ditutup tepat waktu (FEED_OPEN_MS), apa pun modenya.
  if (feederOpen && now - feederOpenAt >= FEED_OPEN_MS) {
    feeder.write(SERVO_CLOSED_DEG);
    feederOpen = false;
    Serial.println("[FEEDER] Katup pakan ditutup kembali.");
  }
  if (FEED_USE_INTERVAL) {
    // Mode tes: interval millis seperti dulu.
    if (due(now, nextFeed)) {
      nextFeed = now + FEED_INTERVAL_MS;
      beriPakan();
    }
    return;
  }
  // Mode jadwal (default): pakan jam FEED_HOUR_1 & FEED_HOUR_2 WIB.
  // Butuh NTP sinkron — sebelum itu jangan beri pakan otomatis.
  time_t nowUtc = time(nullptr);
  if (nowUtc < 1704067200) return;
  const int hours[2] = {FEED_HOUR_1, FEED_HOUR_2};
  for (int i = 0; i < 2; ++i) {
    time_t slot = feedSlotEpoch(hours[i], nowUtc);
    if (nowUtc >= slot && feedLastSlot < (int64_t)slot) {
      bool wasOpen = feederOpen;
      beriPakan();
      // Hanya tandai slot sudah diberikan kalau katup benar-benar terbuka
      // (beriPakan bisa menolak saat otaBusy atau katup sedang terbuka).
      if (!wasOpen && feederOpen) {
        feedLastSlot = (int64_t)slot;
        Preferences prefs;
        if (prefs.begin("aquasmart", false)) {
          prefs.putLong64("lastfeed", feedLastSlot);
          prefs.end();
        }
      }
      break;  // satu slot per iterasi loop
    }
  }
}

// Sisa detik ke slot pakan berikutnya. Dipanggil aqs_display.h dengan millis `now`
// (dipakai hanya untuk mode interval); mode jadwal menghitung dari epoch NTP.
// Mengembalikan -1 kalau NTP belum sinkron (mode jadwal).
long feedRemainingSeconds(uint32_t now) {
  if (FEED_USE_INTERVAL) {
    if (due(now, nextFeed)) return 0;
    return long((nextFeed - now) / 1000);
  }
  time_t nowUtc = time(nullptr);
  if (nowUtc < 1704067200) return -1;
  const int hours[2] = {FEED_HOUR_1, FEED_HOUR_2};
  time_t next = 0;
  for (int i = 0; i < 2; ++i) {
    time_t slot = feedSlotEpoch(hours[i], nowUtc);
    if (slot <= nowUtc) slot += 86400;  // slot hari ini sudah lewat -> besok
    if (next == 0 || slot < next) next = slot;
  }
  return long(next - nowUtc);
}
