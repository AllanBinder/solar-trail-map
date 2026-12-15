// Bosch BMM150 magnetometer: register unpacking and temperature (RHALL)
// compensation, kept free of Arduino so the host tests can reach it. The
// device driver (src/compass.cpp) does the I2C; this file does the arithmetic.
//
// Source for every formula here: Bosch Sensortec BMM150_SensorAPI v2.0.0,
// bmm150.c (github.com/boschsensortec/BMM150_SensorAPI, fetched 2026-12-07):
// read_trim_registers(), bmm150_read_mag_data() and the floating point
// compensate_x/y/z() (the BMM150_USE_FLOATING_POINT branch). Register layout
// cross-checked against the BMM150 datasheet rev 1.4 (BST-BMM150-DS001-05).
// UNTESTED on hardware as of 2026-12-07.
#pragma once

#include <stdint.h>

namespace ts {

// Factory trim values (NVM registers 0x5D..0x71), same names as Bosch.
struct Bmm150Trim {
  int8_t dig_x1 = 0, dig_y1 = 0, dig_x2 = 0, dig_y2 = 0;
  uint16_t dig_z1 = 0;
  int16_t dig_z2 = 0, dig_z3 = 0, dig_z4 = 0;
  uint8_t dig_xy1 = 0;
  int8_t dig_xy2 = 0;
  uint16_t dig_xyz1 = 0;
};

// Raw ADC values from the eight data registers 0x42..0x49.
struct Bmm150Raw {
  int16_t x = 0, y = 0;  // 13 bit signed
  int16_t z = 0;         // 15 bit signed
  uint16_t rhall = 0;    // 14 bit unsigned
  bool drdy = false;     // 0x48 bit 0
};

// Bosch's overflow markers (raw ADC values).
const int16_t kBmm150OverflowXY = -4096;
const int16_t kBmm150OverflowZ = -16384;

// Trim from the three bursts Bosch reads: 0x5D..0x5E (2 bytes),
// 0x62..0x65 (4 bytes), 0x68..0x71 (10 bytes).
Bmm150Trim bmm150ParseTrim(const uint8_t x1y1[2], const uint8_t xyz[4], const uint8_t xy1xy2[10]);

// Unpack registers 0x42..0x49 (8 bytes, in address order).
Bmm150Raw bmm150Unpack(const uint8_t d[8]);

// Compensated field in microtesla. False on overflow or when the trim / RHALL
// make the formula undefined (Bosch returns 0.0f there; we report it instead,
// so the caller can drop the sample).
bool bmm150CompX(int16_t rawX, uint16_t rhall, const Bmm150Trim &t, float &uT);
bool bmm150CompY(int16_t rawY, uint16_t rhall, const Bmm150Trim &t, float &uT);
bool bmm150CompZ(int16_t rawZ, uint16_t rhall, const Bmm150Trim &t, float &uT);

// The app works in MMC5983MA counts (16384 counts per gauss, 1 gauss = 100 uT),
// so the calibration thresholds and status readout stay the same for both chips.
const float kMagCountsPerMicrotesla = 163.84f;
int32_t microteslaToMagCounts(float uT);

}  // namespace ts
