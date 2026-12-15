#include "compass.h"

#include <Arduino.h>
#include <Wire.h>
#include <math.h>

#include "bmm150_math.h"
#include "pins.h"

namespace {
// ------------------------------------------------------------- MMC5983MA
const uint8_t MMC_ADDR = 0x30;
const uint8_t REG_XOUT0 = 0x00;
const uint8_t REG_STATUS = 0x08;
const uint8_t REG_CTRL0 = 0x09;
const uint8_t REG_CTRL1 = 0x0A;
const uint8_t REG_CTRL2 = 0x0B;
const uint8_t REG_PRODID = 0x2F;
const uint8_t C0_TM_M = 0x01;
const uint8_t C0_SET = 0x08;
const uint8_t C0_RESET = 0x10;
const uint8_t C1_BW_100HZ = 0x00;
const uint8_t C1_SW_RST = 0x80;
const uint8_t ST_M_DONE = 0x01;

// ---------------------------------------------------------------- BMM150
// Registers and values from the BMM150 datasheet rev 1.4 and Bosch
// BMM150_SensorAPI v2.0.0 (bmm150_defs.h).
const uint8_t BMM_ADDRS[] = {0x13, 0x10, 0x11, 0x12};  // 0x13 first: the Waveshare board's default
const uint8_t BMM_CHIP_ID = 0x32;
const uint8_t BMM_REG_CHIP_ID = 0x40;  // readable only with the power control bit set
const uint8_t BMM_REG_DATA = 0x42;     // 0x42..0x49: X, Y, Z, RHALL (+ data ready in 0x48 bit 0)
const uint8_t BMM_REG_DRDY = 0x48;
const uint8_t BMM_REG_POWER = 0x4B;    // bit 0: power control (0 = suspend, 1 = sleep)
const uint8_t BMM_REG_OPMODE = 0x4C;   // bits 5:3 data rate, bits 2:1 op mode
const uint8_t BMM_REG_REP_XY = 0x51;   // nXY = 1 + 2 * REPXY
const uint8_t BMM_REG_REP_Z = 0x52;    // nZ = 1 + REPZ
const uint8_t BMM_REG_DIG_X1 = 0x5D;   // trim bursts, as Bosch read_trim_registers()
const uint8_t BMM_REG_DIG_Z4_LSB = 0x62;
const uint8_t BMM_REG_DIG_Z2_LSB = 0x68;
const uint8_t BMM_OP_FORCED = 0x01 << 1;  // data rate bits left at 000 (10 Hz, unused in forced mode)
const uint8_t BMM_OP_SLEEP = 0x03 << 1;
// Regular preset (datasheet table 3: nXY 9, nZ 15). Datasheet register
// formulas give REPXY 4 and REPZ 14. Bosch's API writes 0x07 for REPZ
// (nZ 8); this follows the datasheet table instead.
const uint8_t BMM_REPXY_REGULAR = 4;
const uint8_t BMM_REPZ_REGULAR = 14;
// Forced mode measurement time, datasheet: 145 us * nXY + 500 us * nZ + 980 us
// = 9.8 ms for the regular preset.
const uint32_t BMM_MEASURE_MS = 10;
const uint32_t BMM_START_UP_MS = 3;  // suspend to sleep, datasheet ts_up,m 3.0 ms max

ts::Bmm150Trim bmmTrim;

bool w8(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool rN(uint8_t addr, uint8_t reg, uint8_t *buf, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, (int)n) != (int)n) return false;
  for (size_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

struct Raw {
  int32_t x, y, z;
};

bool readRaw(Raw &o) {
  uint8_t b[7];
  if (!rN(MMC_ADDR, REG_XOUT0, b, 7)) return false;
  o.x = ((int32_t)b[0] << 10) | ((int32_t)b[1] << 2) | ((b[6] >> 6) & 0x03);
  o.y = ((int32_t)b[2] << 10) | ((int32_t)b[3] << 2) | ((b[6] >> 4) & 0x03);
  o.z = ((int32_t)b[4] << 10) | ((int32_t)b[5] << 2) | ((b[6] >> 2) & 0x03);
  return true;
}

bool oneShot(Raw &o) {
  w8(MMC_ADDR, REG_STATUS, ST_M_DONE);  // write 1 to clear
  if (!w8(MMC_ADDR, REG_CTRL0, C0_TM_M)) return false;
  uint32_t t0 = millis();
  uint8_t st = 0;
  do {
    if (millis() - t0 > 50) return false;
    delay(1);
    if (!rN(MMC_ADDR, REG_STATUS, &st, 1)) return false;
  } while (!(st & ST_M_DONE));
  return readRaw(o);
}

// BMM150 power control bit, read-modify-write like Bosch set_power_control_bit().
bool bmmPower(uint8_t addr, bool on) {
  uint8_t v = 0;
  if (!rN(addr, BMM_REG_POWER, &v, 1)) return false;
  v = on ? (v | 0x01) : (v & ~0x01);
  return w8(addr, BMM_REG_POWER, v);
}
}  // namespace

const char *Compass::chipName() const {
  switch (chip_) {
    case Chip::MMC5983MA: return "MMC5983MA";
    case Chip::BMM150: return "BMM150";
    default: return "none";
  }
}

bool Compass::begin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 100000);  // 100 kHz: long hand wiring on internal pull-ups only
  // 1.3.1: a transaction that hangs (bad joint, held bus) gives up after
  // 10 ms instead of the core's 50 ms. A healthy 100 kHz transfer of a few
  // bytes takes well under 1 ms.
  Wire.setTimeOut(10);
  chip_ = Chip::None;
  addr_ = 0;
  if (beginMmc()) {
    chip_ = Chip::MMC5983MA;
    addr_ = MMC_ADDR;
    return true;
  }
  for (uint8_t a : BMM_ADDRS) {
    if (beginBmm(a)) {
      chip_ = Chip::BMM150;
      addr_ = a;
      return true;
    }
  }
  return false;
}

bool Compass::beginMmc() {
  uint8_t id = 0;
  if (!(rN(MMC_ADDR, REG_PRODID, &id, 1) && id == 0x30)) return false;
  w8(MMC_ADDR, REG_CTRL1, C1_SW_RST);
  delay(15);
  w8(MMC_ADDR, REG_CTRL1, C1_BW_100HZ);  // 8 ms per measurement
  w8(MMC_ADDR, REG_CTRL2, 0x00);         // continuous mode off: one-shot only
  w8(MMC_ADDR, REG_CTRL0, C0_SET);
  delay(2);
  return true;
}

bool Compass::beginBmm(uint8_t addr) {
  Wire.beginTransmission(addr);
  if (Wire.endTransmission() != 0) return false;  // nothing at this address
  // Suspend mode (the power-on default) only answers on 0x4B: set the power
  // bit, wait out the start-up, then the chip ID becomes readable.
  if (!bmmPower(addr, true)) return false;
  delay(BMM_START_UP_MS + 1);
  uint8_t id = 0;
  if (!rN(addr, BMM_REG_CHIP_ID, &id, 1) || id != BMM_CHIP_ID) return false;
  uint8_t x1y1[2], xyz[4], xy1xy2[10];
  if (!rN(addr, BMM_REG_DIG_X1, x1y1, 2) || !rN(addr, BMM_REG_DIG_Z4_LSB, xyz, 4) ||
      !rN(addr, BMM_REG_DIG_Z2_LSB, xy1xy2, 10))
    return false;
  bmmTrim = ts::bmm150ParseTrim(x1y1, xyz, xy1xy2);
  w8(addr, BMM_REG_REP_XY, BMM_REPXY_REGULAR);
  w8(addr, BMM_REG_REP_Z, BMM_REPZ_REGULAR);
  w8(addr, BMM_REG_OPMODE, BMM_OP_SLEEP);  // idle in sleep mode, one forced measurement per read
  suspended_ = false;
  return true;
}

bool Compass::read(int32_t &x, int32_t &y, int32_t &z) {
  if (chip_ == Chip::MMC5983MA) return readMmc(x, y, z);
  if (chip_ == Chip::BMM150) return readBmm(x, y, z);
  return false;
}

bool Compass::readMmc(int32_t &x, int32_t &y, int32_t &z) {
  Raw s, r;
  w8(MMC_ADDR, REG_CTRL0, C0_SET);
  delay(2);  // datasheet wants the pulse to settle, >= 1 ms
  if (!oneShot(s)) return false;
  w8(MMC_ADDR, REG_CTRL0, C0_RESET);
  delay(2);
  if (!oneShot(r)) return false;
  x = (s.x - r.x) / 2;
  y = (s.y - r.y) / 2;
  z = (s.z - r.z) / 2;
  return true;
}

bool Compass::readBmm(int32_t &x, int32_t &y, int32_t &z) {
  if (suspended_ && !beginBmm(addr_)) return false;  // a deep sleep that was called off
  if (!w8(addr_, BMM_REG_OPMODE, BMM_OP_FORCED)) return false;
  uint32_t t0 = millis();
  delay(BMM_MEASURE_MS);
  uint8_t st = 0;
  for (;;) {
    if (!rN(addr_, BMM_REG_DRDY, &st, 1)) return false;
    if (st & 0x01) break;
    if (millis() - t0 > 50) return false;
    delay(1);
  }
  uint8_t d[8];
  if (!rN(addr_, BMM_REG_DATA, d, 8)) return false;
  ts::Bmm150Raw raw = ts::bmm150Unpack(d);
  float fx, fy, fz;
  if (!ts::bmm150CompX(raw.x, raw.rhall, bmmTrim, fx) || !ts::bmm150CompY(raw.y, raw.rhall, bmmTrim, fy) ||
      !ts::bmm150CompZ(raw.z, raw.rhall, bmmTrim, fz))
    return false;  // overflow: drop the sample
  if (!isfinite(fx) || !isfinite(fy) || !isfinite(fz)) return false;
  // Axis mapping is not done here: main.cpp hands the TS_BMM150_* constants
  // (include/config.h) to the app, as it does the TS_MAG_* ones for the MMC.
  x = ts::microteslaToMagCounts(fx);
  y = ts::microteslaToMagCounts(fy);
  z = ts::microteslaToMagCounts(fz);
  return true;
}

void Compass::sleep() {
  if (chip_ != Chip::BMM150 || suspended_) return;
  if (bmmPower(addr_, false)) suspended_ = true;  // suspend: about 1 uA, registers except 0x4B lost
}
