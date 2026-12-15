#include "gps.h"

#include <Arduino.h>
#include <driver/gpio.h>

#include "ts_config.h"
#include "pins.h"

namespace {
HardwareSerial &gpsSerial = Serial1;

void gate(bool on) {
  if (PIN_GPS_EN < 0) return;
  digitalWrite(PIN_GPS_EN, on ? GPS_EN_ACTIVE_LEVEL : !GPS_EN_ACTIVE_LEVEL);
}
}  // namespace

void Gps::begin() {
  if (PIN_GPS_EN >= 0) {
    // Release the hold power::deepSleep() put on the gate.
    gpio_hold_dis((gpio_num_t)PIN_GPS_EN);
    gpio_deep_sleep_hold_dis();
    pinMode(PIN_GPS_EN, OUTPUT);
    gate(false);
  }
  on_ = PIN_GPS_EN < 0;  // without a gate the module is always powered
  if (on_) {
    gpsSerial.begin(TS_GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
    poweredAt_ = millis();
  }
}

void Gps::setPower(bool on) {
  if (PIN_GPS_EN < 0) return;  // no gate: nothing to switch
  if (on == on_) return;
  on_ = on;
  if (on) {
    gate(true);
    gpsSerial.begin(TS_GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
    poweredAt_ = millis();
    configured_ = false;
    nmea_.invalidate();
  } else {
    gpsSerial.end();
    // Do not back-power the module through its RX pin while it is off.
    pinMode(PIN_GPS_TX, INPUT);
    gate(false);
  }
}

void Gps::configure() {
  // CASIC: output only GGA and RMC, once per second (less UART traffic, less
  // parsing). Fields: GGA,GLL,GSA,GSV,RMC,VTG,ZDA,ANT,DHV,LPS,res,res,UTC,GST.
  // UNTESTED on the module: harmless if ignored.
  char buf[64];
  size_t n = ts::nmeaBuild("PCAS03,1,0,0,0,1,0,0,0,0,0,,,0,0", buf, sizeof(buf));
  if (n) gpsSerial.write((const uint8_t *)buf, n);
  configured_ = true;
}

bool Gps::poll(uint32_t now) {
  if (!on_) return false;
  if (!configured_ && now - poweredAt_ > 1000) configure();
  bool got = false;
  while (gpsSerial.available()) {
    if (nmea_.feed((char)gpsSerial.read())) {
      got = true;
      const ts::GpsFix &f = nmea_.fix();
      if (f.valid) {
        everFix_ = true;
        lastFixMs_ = now;
        lat_ = f.lat;
        lon_ = f.lon;
      }
    }
  }
  return got;
}

ts::GpsInfo Gps::info(uint32_t now) const {
  ts::GpsInfo g;
  const ts::GpsFix &f = nmea_.fix();
  g.powered = on_;
  g.hasFix = everFix_;
  g.lat = lat_;
  g.lon = lon_;
  g.pos = ts::latLonToWorld(lat_, lon_);
  g.sats = on_ ? f.sats : 0;
  g.fixAgeMs = everFix_ ? now - lastFixMs_ : 0;
  g.speedKmh = f.valid ? f.speedKmh : 0;
  g.courseDeg = f.valid ? f.courseDeg : -1;
  return g;
}
