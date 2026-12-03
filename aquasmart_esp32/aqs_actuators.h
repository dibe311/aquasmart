#pragma once

// Aktuator: pompa (relay) dan feeder (servo). Semuanya non-blocking.
#include <ESP32Servo.h>
#include "aqs_common.h"

Servo feeder;
bool pompaStatus = false;
bool feederOpen = false;
int feedCount = 0;
uint32_t feederOpenAt = 0, nextFeed = 0;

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
  nextFeed = millis() + FEED_INTERVAL_MS;
  Serial.println("[TIMER] Pakan otomatis disetel: setiap 60 detik.");
}

void beriPakan() {
  if (!feederEnabled() || feederOpen || otaBusy) return;
  feedCount++;
  Serial.printf("\n[FEEDER #%d] Buka katup pakan (servo %d deg)...\n", feedCount, SERVO_OPEN_DEG);
  feeder.write(SERVO_OPEN_DEG);
  feederOpen = true;
  feederOpenAt = millis();
}

void updateFeeder(uint32_t now) {
  if (!feederEnabled()) return;
  if (feederOpen && now - feederOpenAt >= FEED_OPEN_MS) {
    feeder.write(SERVO_CLOSED_DEG);
    feederOpen = false;
    Serial.println("[FEEDER] Katup pakan ditutup kembali.");
  }
  if (due(now, nextFeed)) {
    nextFeed = now + FEED_INTERVAL_MS;
    beriPakan();
  }
}

long feedRemainingSeconds(uint32_t now) {
  if (due(now, nextFeed)) return 0;
  return long((nextFeed - now) / 1000);
}

// Kontrol manual lewat Serial Monitor: 'P' pompa, 'F' pakan.
void handleSerialCommand() {
  while (Serial.available() > 0) {
    char cmd = Serial.read();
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
