#pragma once

#include <Arduino.h>

// v1.1.1: pakai config.local.h kalau ada, kalau tidak pakai config.example.h
// (placeholder — WiFi tidak connect, sensor tetap jalan). version.h SELALU
// di-include: FW_VERSION + konstanta OTA tinggal di sana, bukan di config.
#if __has_include("config.local.h")
#include "config.local.h"
#else
#include "config.example.h"
#endif
#include "version.h"

// Pin bergantian dengan fungsi lain dan harus bisa jadi output.
// GPIO34-39 hanya input, jadi tidak boleh dipakai relay, servo, DS18B20 atau TRIG.
static_assert(PIN_RELAY_POMPA <= 33, "Relay butuh GPIO yang bisa output");
static_assert(PIN_SERVO_PAKAN <= 33, "Servo butuh GPIO yang bisa output");
static_assert(PIN_DS18B20 <= 33, "DS18B20 butuh GPIO yang bisa output");
static_assert(PIN_TRIG <= 33, "TRIG butuh GPIO yang bisa output");

// Pin tidak boleh dobel: jumlah bit sama dengan OR bit hanya jika semua pin berbeda.
constexpr uint64_t pinBit(int pin) { return 1ULL << pin; }
static_assert(pinBit(PIN_RELAY_POMPA) + pinBit(PIN_SERVO_PAKAN) + pinBit(PIN_DS18B20)
              + pinBit(PIN_TURBIDITY) + pinBit(PIN_TDS) + pinBit(PIN_LCD_SDA)
              + pinBit(PIN_LCD_SCL) + pinBit(PIN_TRIG) + pinBit(PIN_ECHO)
              == (pinBit(PIN_RELAY_POMPA) | pinBit(PIN_SERVO_PAKAN) | pinBit(PIN_DS18B20)
                  | pinBit(PIN_TURBIDITY) | pinBit(PIN_TDS) | pinBit(PIN_LCD_SDA)
                  | pinBit(PIN_LCD_SCL) | pinBit(PIN_TRIG) | pinBit(PIN_ECHO)),
              "Ada pin yang dipakai dua perangkat sekaligus");

static_assert(FEED_OPEN_MS >= 100 && FEED_OPEN_MS <= 30000, "Durasi katup pakan tidak aman");
static_assert(SERVO_CLOSED_DEG >= 0 && SERVO_CLOSED_DEG <= 180, "Sudut tutup tidak valid");
static_assert(SERVO_OPEN_DEG >= 0 && SERVO_OPEN_DEG <= 180, "Sudut buka tidak valid");

enum AnalogChannel { CH_TURBIDITY, CH_TDS, CH_COUNT };

// v1.1.1: true kalau task loop berhasil didaftarkan ke task watchdog
// (didefinisikan di aquasmart_esp32.ino). reset() hanya dipanggil kalau true,
// kalau tidak log dibanjiri "task not found".
extern bool wdtActive;

// Aman terhadap overflow millis() setiap ~49 hari.
inline bool due(uint32_t now, uint32_t deadline) { return int32_t(now - deadline) >= 0; }
