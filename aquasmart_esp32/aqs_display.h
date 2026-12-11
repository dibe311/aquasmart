#pragma once

// LCD 16x2 dan Serial Monitor.
#include <LiquidCrystal_I2C.h>
#include <Wire.h>
#include <math.h>
#include "aqs_common.h"
#include "aqs_actuators.h"
#include "aqs_sensors.h"

LiquidCrystal_I2C *lcd = nullptr;
uint8_t lcdAddr = LCD_FALLBACK_ADDRESS;
uint8_t displayPage = 0;  // v1.4.1: 0 suhu/pompa, 1 jarak/TDS, 2 WiFi — bergantian tiap 2 detik

uint8_t scanI2C() {
  uint8_t found = 0;
  Serial.println("[I2C] Memindai bus I2C...");
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.printf("[I2C] Perangkat ditemukan di alamat 0x%02X\n", address);
      if (address == 0x27 || address == 0x3F) found = address;
    }
  }
  return found != 0 ? found : LCD_FALLBACK_ADDRESS;
}

void printLine(int row, String text) {
  if (!lcd) return;
  while (text.length() < 16) text += ' ';
  lcd->setCursor(0, row); lcd->print(text.substring(0, 16));
}

void initDisplay() {
  if (!ENABLE_LCD) return;
  Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL);
  lcdAddr = scanI2C();
  lcd = new LiquidCrystal_I2C(lcdAddr, 16, 2);
  lcd->init(); lcd->backlight(); lcd->clear();
  char addr[17]; snprintf(addr, sizeof(addr), "I2C Addr: 0x%02X", lcdAddr);
  printLine(0, "AquaSmart Ready"); printLine(1, addr);
  delay(2000);
  lcd->clear();
}

// ---------- Teks sensor (dipakai LCD dan Serial) ----------
String suhuText() {
  if (!ENABLE_TEMPERATURE) return "nonaktif";
  return isfinite(temperature) ? String(temperature, 1) + " C" : String("N/A");
}

String jernihText() {
  if (!ENABLE_TURBIDITY) return "nonaktif";
  return adcReady ? String(clarityPercent(), 1) + " %" : String("membaca...");
}

String tdsText() {
  if (!ENABLE_TDS) return "nonaktif";
  return adcReady ? String(lround(tdsPpm())) + " ppm" : String("membaca...");
}

String jarakText() {
  if (!ENABLE_ULTRASONIC) return "nonaktif";
  float distance = waterDistanceCm();
  return isfinite(distance) ? String(distance, 1) + " cm" : String("N/A");
}

String feedText(uint32_t now) {
  return feederEnabled() ? "Feed:" + String(feedRemainingSeconds(now)) + "s" : String("Feed:OFF");
}

// ---------- LCD: tiga halaman bergantian (v1.4.1: + halaman WiFi) ----------
// wifiLine0/wifiLine1 dari wifiLcdLine0()/wifiLcdLine1() di aqs_network.h
// (diteruskan .ino — display.h sendiri tidak include WiFi.h).
void updateDisplay(uint32_t now, const String &wifiLine0, const String &wifiLine1) {
  if (!lcd) return;
  if (displayPage == 0) {
    String left = isfinite(temperature) ? "T:" + String(temperature, 1) + "C" : String("T:N/A");
    while (left.length() < 8) left += ' ';
    printLine(0, left + "Pmp:" + String(pompaStatus ? "ON" : "OFF"));
    String clear = adcReady && ENABLE_TURBIDITY ? "K:" + String(lround(clarityPercent())) + "%" : String("K:--");
    while (clear.length() < 7) clear += ' ';
    printLine(1, feederOpen ? String(">> FEEDING... <<") : clear + feedText(now));
  } else if (displayPage == 1) {
    float distance = waterDistanceCm();
    printLine(0, isfinite(distance) ? "Jarak:" + String(distance, 1) + "cm" : String("Jarak: N/A"));
    printLine(1, feederOpen ? String(">> FEEDING... <<")
                            : (adcReady && ENABLE_TDS ? "TDS:" + String(lround(tdsPpm())) + "ppm" : String("TDS: --")));
  } else {
    // Halaman WiFi: baris 0 = jaringan yang dipakai, baris 1 = IP-nya.
    // Offline: "WiFi: OFFLINE" + "memindai..." / "menyambung...".
    printLine(0, wifiLine0);
    printLine(1, wifiLine1);
  }
  displayPage = (displayPage + 1) % 3;
}

// ---------- Serial Monitor ----------
void report(uint32_t now) {
  Serial.println("----------------------------------------------");
  Serial.printf("Suhu Air    : %s%s\n", suhuText().c_str(),
                (ENABLE_TEMPERATURE && !isfinite(temperature)) ? " [cek kabel DS18B20 / pullup]" : "");
  Serial.printf("Kejernihan  : %s", jernihText().c_str());
  if (ENABLE_TURBIDITY && adcReady) Serial.printf(" (ADC: %d | %.2fV)", filteredRaw[CH_TURBIDITY], filteredMv[CH_TURBIDITY] / 1000.0f);
  Serial.println();
  Serial.printf("TDS         : %s", tdsText().c_str());
  if (ENABLE_TDS && adcReady) Serial.printf(" (ADC: %d | %.2fV)", filteredRaw[CH_TDS], filteredMv[CH_TDS] / 1000.0f);
  Serial.println();
  Serial.printf("Jarak       : %s%s\n", jarakText().c_str(),
                (ENABLE_ULTRASONIC && !isfinite(waterDistanceCm())) ? " [cek wiring HC-SR04]" : "");
  Serial.printf("Pompa       : %s | Pakan Berikutnya: %lds\n", pompaStatus ? "ON" : "OFF", feedRemainingSeconds(now));
}
