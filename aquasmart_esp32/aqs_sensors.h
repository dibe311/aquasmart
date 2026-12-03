#pragma once

// Pembacaan sensor, semuanya non-blocking kecuali pulseIn HC-SR04 (maks 30 ms).
#include <OneWire.h>
#include <DallasTemperature.h>
#include <math.h>
#include "aqs_common.h"

// ADC2 mati saat WiFi aktif dan GPIO34-39 hanya input, jadi sensor analog harus di ADC1.
constexpr bool onAdc1(int pin) { return pin >= 32 && pin <= 39; }
static_assert(onAdc1(PIN_TURBIDITY) && onAdc1(PIN_TDS), "Sensor analog harus di GPIO32-39 (ADC1)");

const int analogPins[CH_COUNT] = {PIN_TURBIDITY, PIN_TDS};
const bool analogEnabled[CH_COUNT] = {ENABLE_TURBIDITY, ENABLE_TDS};

OneWire oneWire(PIN_DS18B20);
DallasTemperature thermometer(&oneWire);

// ---- Analog (median 9 sampel) ----
int adcIndex = 0, raw[CH_COUNT][9] = {}, millivolts[CH_COUNT][9] = {};
int filteredRaw[CH_COUNT] = {}, filteredMv[CH_COUNT] = {};
bool adcReady = false;
uint32_t nextAdc = 0;

// ---- Suhu ----
bool tempFound = false, tempWaiting = false;
int tempFails = 0;
uint32_t tempRequestAt = 0, nextTempRetry = 0;
float temperature = NAN;

// ---- Ultrasonik (median dari 5 echo) ----
float echoes[5] = {NAN, NAN, NAN, NAN, NAN};
int echoIndex = 0;
uint32_t nextEcho = 0;

int median(int *values) {
  int sorted[9]; memcpy(sorted, values, sizeof(sorted));
  for (int i = 1; i < 9; ++i) {
    int value = sorted[i], j = i;
    while (j > 0 && sorted[j - 1] > value) { sorted[j] = sorted[j - 1]; --j; }
    sorted[j] = value;
  }
  return sorted[4];
}

// ---------- Suhu DS18B20 tanpa resistor eksternal ----------
// Memakai pullup internal ESP32 (lemah). Bila sering N/A, pasang resistor 4.7k antara DATA dan 3V3.
void initTemperature() {
  pinMode(PIN_DS18B20, INPUT_PULLUP);
  thermometer.begin();
  pinMode(PIN_DS18B20, INPUT_PULLUP);          // aktifkan lagi, begin() bisa mereset mode pin
  thermometer.setWaitForConversion(false);
  tempFound = thermometer.getDeviceCount() > 0;
  if (tempFound) thermometer.setResolution(10); // konversi ~190 ms
  tempWaiting = false; tempFails = 0;
  Serial.printf("[SUHU] DS18B20 %s\n", tempFound ? "terdeteksi" : "TIDAK terdeteksi");
}

void sampleTemperature(uint32_t now) {
  if (!ENABLE_TEMPERATURE) return;
  if (!tempFound) {
    if (due(now, nextTempRetry)) { nextTempRetry = now + 5000; initTemperature(); }
    return;
  }
  if (!tempWaiting) {
    thermometer.requestTemperatures(); tempRequestAt = now; tempWaiting = true;
    return;
  }
  if (now - tempRequestAt < 300) return;
  float value = thermometer.getTempCByIndex(0);
  tempWaiting = false;
  // -127 = sensor tidak terbaca, 85 = nilai awal saat daya/pullup kurang.
  bool valid = value != DEVICE_DISCONNECTED_C && value >= -55 && value <= 125 && value != 85.0f;
  if (valid) {
    tempFails = 0; temperature = value;
  } else if (++tempFails >= 3) {
    temperature = NAN; tempFound = false;       // coba deteksi ulang 5 detik lagi
  }
}

// ---------- Analog ----------
void sampleAnalog(uint32_t now) {
  if (!due(now, nextAdc)) return;
  nextAdc = now + 20;
  for (int i = 0; i < CH_COUNT; ++i) if (analogEnabled[i]) {
    raw[i][adcIndex] = analogRead(analogPins[i]);
    millivolts[i][adcIndex] = analogReadMilliVolts(analogPins[i]);
  }
  if (++adcIndex == 9) {
    adcIndex = 0; adcReady = true;
    for (int i = 0; i < CH_COUNT; ++i) if (analogEnabled[i]) {
      filteredRaw[i] = median(raw[i]); filteredMv[i] = median(millivolts[i]);
    }
  }
}

float clarityPercent() {
  return constrain(filteredMv[CH_TURBIDITY] / 3300.0f * 100.0f, 0.0f, 100.0f);
}

float tdsPpm() {
  float volts = filteredMv[CH_TDS] / 1000.0f;
  float ppm = (133.42f * volts * volts * volts - 255.86f * volts * volts + 857.39f * volts) * 0.5f;
  if (ppm < 0) ppm = 0;
  // Kompensasi suhu ke 25°C: konduktivitas larutan naik ~2% per °C, jadi
  // ppm yang terukur pada suhu T dikoreksi ke 25°C dengan rumus standar
  //   ppm25 = ppm / (1 + 0.02 * (T - 25))
  // Hanya kalau suhu terbaca (finite); kalau tidak, pakai ppm tanpa kompensasi.
  if (ENABLE_TEMPERATURE && isfinite(temperature)) {
    ppm = ppm / (1.0f + 0.02f * (temperature - 25.0f));
    if (ppm < 0) ppm = 0;
  }
  return ppm;
}

// ---------- HC-SR04 ----------
void initUltrasonic() {
  pinMode(PIN_TRIG, OUTPUT); digitalWrite(PIN_TRIG, LOW);
  pinMode(PIN_ECHO, INPUT);
}

float readEchoCm() {
  digitalWrite(PIN_TRIG, LOW); delayMicroseconds(4);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  unsigned long echo = pulseIn(PIN_ECHO, HIGH, 30000UL);  // timeout 30 ms (~5 m)
  return echo == 0 ? NAN : echo * 0.0343f / 2.0f;
}

void sampleUltrasonic(uint32_t now) {
  if (!ENABLE_ULTRASONIC || !due(now, nextEcho)) return;
  nextEcho = now + 200;
  echoes[echoIndex] = readEchoCm();
  echoIndex = (echoIndex + 1) % 5;
}

float waterDistanceCm() {
  if (!ENABLE_ULTRASONIC) return NAN;
  float valid[5]; int count = 0;
  for (float echo : echoes) if (isfinite(echo)) valid[count++] = echo;
  if (count < 3) return NAN;                    // kurang dari 3 dari 5 echo dianggap tidak terbaca
  for (int i = 1; i < count; ++i) {
    float value = valid[i]; int j = i;
    while (j > 0 && valid[j - 1] > value) { valid[j] = valid[j - 1]; --j; }
    valid[j] = value;
  }
  float distance = valid[count / 2];
  return distance <= 500 ? distance : NAN;
}

// ---------- Gabungan ----------
void initSensors() {
  analogReadResolution(12);
  for (int i = 0; i < CH_COUNT; ++i) if (analogEnabled[i]) analogSetPinAttenuation(analogPins[i], ADC_11db);
  if (ENABLE_ULTRASONIC) initUltrasonic();
  if (ENABLE_TEMPERATURE) initTemperature();
}

void sampleSensors(uint32_t now) {
  sampleAnalog(now);
  sampleUltrasonic(now);
  sampleTemperature(now);
}
