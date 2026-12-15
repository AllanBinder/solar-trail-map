// Bench wiring check for the trail slate (env s3zero_diag). Not the product
// firmware. Prints over USB every few seconds:
//   - an I2C scan over every pair of the underside pads 14..18 (finds the
//     compass even if a wire is on a different pad than pins.h says),
//   - the six buttons,
//   - the battery ADC,
//   - GPS: power gate on, bytes and first NMEA line seen on the UART.
#include <Arduino.h>
#include <Wire.h>

#include "pins.h"

static const int PADS[] = {14, 15, 16, 17};  // 18 is the GPS power gate: left out so the scan cannot switch the GPS
static const int NPADS = sizeof(PADS) / sizeof(PADS[0]);

static void scanPair(int sda, int scl) {
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, INPUT_PULLUP);
  delay(2);
  if (!digitalRead(sda) || !digitalRead(scl)) return;  // a line held low: not a bus
  Wire.begin(sda, scl, 100000);
  Wire.setTimeOut(20);
  for (uint8_t a = 0x08; a < 0x78; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      uint8_t id = 0xFF;
      if (a == 0x30) {
        Wire.beginTransmission(a);
        Wire.write(0x2F);
        Wire.endTransmission(false);
        if (Wire.requestFrom((int)a, 1) == 1) id = Wire.read();
      }
      // BMM150 (Waveshare board, 0x13 by default, 0x10..0x13 by strap; added
      // 2026-12-07): the chip ID only reads with the power bit (0x4B bit 0)
      // set, so set it, wait the 3 ms start-up, read 0x40, then put it back
      // in suspend so every scan starts from the same state.
      if (a >= 0x10 && a <= 0x13) {
        Wire.beginTransmission(a);
        Wire.write(0x4B);
        Wire.write(0x01);
        Wire.endTransmission();
        delay(4);
        Wire.beginTransmission(a);
        Wire.write(0x40);
        Wire.endTransmission(false);
        if (Wire.requestFrom((int)a, 1) == 1) id = Wire.read();
        Wire.beginTransmission(a);
        Wire.write(0x4B);
        Wire.write(0x00);
        Wire.endTransmission();
      }
      Serial.printf("  I2C FOUND addr 0x%02X on SDA=%d SCL=%d", a, sda, scl);
      if (a == 0x30) Serial.printf("  (MMC5983MA product id 0x%02X, expect 0x30)", id);
      if (a >= 0x10 && a <= 0x13) Serial.printf("  (BMM150 chip id 0x%02X, expect 0x32)", id);
      Serial.println();
    }
  }
  Wire.end();
  pinMode(sda, INPUT);
  pinMode(scl, INPUT);
}

// Raw view of the seven edge pins the buttons and the battery sense can be on
// (2026-12-06 rewire: every signal wire is white, so which button is on which
// pin is read here, not from pins.h). Prints one line per press, at once.
// Widened 2026-12-06 to every broken-out pin that is not the compass bus (14,
// 17), the GPS gate (18) or the GPS UART (43, 44), to find a button wire that
// landed on an unexpected pin. 8..13 are the display lines (reading them is harmless).
static const int RAW[] = {1, 2, 3, 4, 5, 6, 7, 0, 8, 9, 10, 11, 12, 13, 15, 16, 21, 38, 39, 40, 41, 42, 45, 46, 47, 48};
static const int NRAW = sizeof(RAW) / sizeof(RAW[0]);
static int rawLast[NRAW];
static int rawCount[NRAW];     // presses seen since boot
static bool senseBusy = false;  // true while the battery pin has its pull-up off for the ADC read

static void pollRaw() {
  for (int i = 0; i < NRAW; i++) {
    if (senseBusy && RAW[i] == PIN_BAT_ADC) continue;
    int v = digitalRead(RAW[i]);
    if (v != rawLast[i]) {
      rawLast[i] = v;
      if (!v) rawCount[i]++;
      Serial.printf("  >>> t=%lu.%lus GPIO %d %s\n", (unsigned long)(millis() / 1000), (unsigned long)((millis() % 1000) / 100), RAW[i], v ? "released" : "PRESSED");
      Serial.flush();
    }
  }
}

static void waitPoll(uint32_t ms) {
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    pollRaw();
    delay(5);
  }
}

static bool gpsFound = false;
static int sweeps = 0;

void setup() {
  Serial.begin(115200);
  delay(2500);  // let the USB port come up so the first lines are not lost
  Serial.printf("boot, reset reason %d (1 power-on, 3 software, 12 USB reset, 15 brownout)\n", (int)esp_reset_reason());
  Serial.flush();
  for (int i = 0; i < NRAW; i++) {
    pinMode(RAW[i], INPUT_PULLUP);
    rawLast[i] = 1;
  }
  analogReadResolution(12);
  Serial1.begin(9600, SERIAL_8N1, 44, -1);
  Serial2.begin(9600, SERIAL_8N1, 43, -1);
}

void loop() {
  Serial.println("---- trail slate wiring check ----");
  Serial.flush();


  // The scan takes about two seconds during which the buttons are not watched,
  // so after the first pass only the known pair (pins.h) is tried.
  Serial.println("I2C scan (100 kHz):");
  if (sweeps == 0) {
    for (int i = 0; i < NPADS; i++)
      for (int j = 0; j < NPADS; j++)
        if (i != j) scanPair(PADS[i], PADS[j]);
  } else {
    scanPair(PIN_I2C_SDA, PIN_I2C_SCL);
  }
  Serial.println("  scan done");

  for (int i = 0; i < NRAW; i++) pinMode(RAW[i], INPUT_PULLUP);  // the scan leaves 15 and 16 without a pull-up
  delay(5);

  Serial.printf("watched pins with pull-up (0 = pressed or held low): ");
  for (int i = 0; i < NRAW; i++) Serial.printf("%d=%d ", RAW[i], digitalRead(RAW[i]));
  Serial.println();

  // Battery sense (GPIO 3, confirmed 2026-12-06): read with the pull-up off.
  // The divider (675 k source, 100 nF) needs a moment to settle after the
  // pull-up; the other pins stay watched meanwhile.
  senseBusy = true;
  pinMode(PIN_BAT_ADC, INPUT);
  analogSetPinAttenuation(PIN_BAT_ADC, ADC_11db);
  waitPoll(600);
  {
    uint32_t mv = 0;
    for (int i = 0; i < 16; i++) mv += analogReadMilliVolts(PIN_BAT_ADC);
    mv /= 16;
    Serial.printf("battery ADC on GPIO %d: %lu mV  (x2 = %lu mV battery)\n", PIN_BAT_ADC, (unsigned long)mv, (unsigned long)mv * 2);
  }
  pinMode(PIN_BAT_ADC, INPUT_PULLUP);
  delay(20);
  for (int i = 0; i < NRAW; i++)
    if (RAW[i] == PIN_BAT_ADC) rawLast[i] = digitalRead(RAW[i]);
  senseBusy = false;

  Serial.printf("presses since boot: ");
  for (int i = 0; i < NRAW; i++)
    if (rawCount[i]) Serial.printf("GPIO %d x%d  ", RAW[i], rawCount[i]);
  Serial.println();

  // GPS: the power-gate wire may be on a different pad than pins.h says, so
  // pull each candidate pad low in turn (PNP gate = active low) and listen on
  // both UART pins.
  static const int EN_CAND[] = {PIN_GPS_EN};  // the gate pad is known (18); the sweep over other pads was dropped 2026-12-06 so they can be watched as inputs
  for (int en : EN_CAND) {
    // After the first full sweep only the expected pad is tried. If the GPS has
    // not answered yet, that pad is then HELD low (GPS switched on) with a 20 s
    // listen, so the GPS VCC pin can be checked with a meter meanwhile.
    if ((gpsFound || sweeps > 0) && en != PIN_GPS_EN) continue;
    const bool hold = sweeps > 0 && !gpsFound;
    pinMode(en, OUTPUT);
    digitalWrite(en, LOW);
    while (Serial1.available()) Serial1.read();
    while (Serial2.available()) Serial2.read();
    uint32_t t0 = millis();
    int n1 = 0, n2 = 0;
    String line;
    while (millis() - t0 < (hold ? 20000u : 6000u)) {  // the module needs a few seconds from cold before it talks
      while (Serial1.available()) { char c = (char)Serial1.read(); n1++; if (line.length() < 70 && c >= 32) line += c; }
      while (Serial2.available()) { char c = (char)Serial2.read(); n2++; if (line.length() < 70 && c >= 32) line += c; }
      pollRaw();
      delay(5);
    }
    if (!hold) pinMode(en, INPUT);
    if ((n1 || n2) && en == PIN_GPS_EN) gpsFound = true;
    if (n1 || n2)
      Serial.printf("  GPS DATA with gate pad %d low: %d bytes on GPIO 44, %d bytes on GPIO 43: %s\n", en, n1, n2, line.c_str());
    else
      Serial.printf("  gate pad %d: nothing\n", en);
    Serial.flush();
    waitPoll(300);
  }
  sweeps++;
  waitPoll(4000);
}
