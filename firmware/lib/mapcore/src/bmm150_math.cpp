#include "bmm150_math.h"

#include <math.h>

namespace ts {

// Bosch read_trim_registers(), byte for byte.
Bmm150Trim bmm150ParseTrim(const uint8_t x1y1[2], const uint8_t xyz[4], const uint8_t xy1xy2[10]) {
  Bmm150Trim t;
  t.dig_x1 = (int8_t)x1y1[0];
  t.dig_y1 = (int8_t)x1y1[1];
  t.dig_x2 = (int8_t)xyz[2];
  t.dig_y2 = (int8_t)xyz[3];
  t.dig_z1 = (uint16_t)(((uint16_t)xy1xy2[3] << 8) | xy1xy2[2]);
  t.dig_z2 = (int16_t)(((uint16_t)xy1xy2[1] << 8) | xy1xy2[0]);
  t.dig_z3 = (int16_t)(((uint16_t)xy1xy2[7] << 8) | xy1xy2[6]);
  t.dig_z4 = (int16_t)(((uint16_t)xyz[1] << 8) | xyz[0]);
  t.dig_xy1 = xy1xy2[9];
  t.dig_xy2 = (int8_t)xy1xy2[8];
  t.dig_xyz1 = (uint16_t)(((uint16_t)(xy1xy2[5] & 0x7F) << 8) | xy1xy2[4]);
  return t;
}

// Bosch bmm150_read_mag_data(): X/Y LSB bits [7:3] + signed MSB * 32, Z LSB
// bits [7:1] + signed MSB * 128, RHALL LSB bits [7:2] + MSB << 6.
Bmm150Raw bmm150Unpack(const uint8_t d[8]) {
  Bmm150Raw r;
  r.x = (int16_t)(((int16_t)(int8_t)d[1]) * 32 | ((d[0] & 0xF8) >> 3));
  r.y = (int16_t)(((int16_t)(int8_t)d[3]) * 32 | ((d[2] & 0xF8) >> 3));
  r.z = (int16_t)(((int16_t)(int8_t)d[5]) * 128 | ((d[4] & 0xFE) >> 1));
  r.rhall = (uint16_t)(((uint16_t)d[7] << 6) | ((d[6] & 0xFC) >> 2));
  r.drdy = d[6] & 0x01;
  return r;
}

// Bosch compensate_x() (float version), arithmetic copied unchanged.
bool bmm150CompX(int16_t rawX, uint16_t rhall, const Bmm150Trim &t, float &uT) {
  if (rawX == kBmm150OverflowXY || rhall == 0 || t.dig_xyz1 == 0) return false;
  float x0 = (((float)t.dig_xyz1) * 16384.0f / rhall);
  float rv = (x0 - 16384.0f);
  float x1 = ((float)t.dig_xy2) * (rv * rv / 268435456.0f);
  float x2 = x1 + rv * ((float)t.dig_xy1) / 16384.0f;
  float x3 = ((float)t.dig_x2) + 160.0f;
  float x4 = rawX * ((x2 + 256.0f) * x3);
  uT = ((x4 / 8192.0f) + (((float)t.dig_x1) * 8.0f)) / 16.0f;
  return true;
}

// Bosch compensate_y() (float version), arithmetic copied unchanged.
bool bmm150CompY(int16_t rawY, uint16_t rhall, const Bmm150Trim &t, float &uT) {
  if (rawY == kBmm150OverflowXY || rhall == 0 || t.dig_xyz1 == 0) return false;
  float y0 = ((float)t.dig_xyz1) * 16384.0f / rhall;
  float rv = y0 - 16384.0f;
  float y1 = ((float)t.dig_xy2) * (rv * rv / 268435456.0f);
  float y2 = y1 + rv * ((float)t.dig_xy1) / 16384.0f;
  float y3 = ((float)t.dig_y2) + 160.0f;
  float y4 = rawY * (((y2) + 256.0f) * y3);
  uT = ((y4 / 8192.0f) + (((float)t.dig_y1) * 8.0f)) / 16.0f;
  return true;
}

// Bosch compensate_z() (float version), arithmetic copied unchanged.
bool bmm150CompZ(int16_t rawZ, uint16_t rhall, const Bmm150Trim &t, float &uT) {
  if (rawZ == kBmm150OverflowZ || t.dig_z2 == 0 || t.dig_z1 == 0 || t.dig_xyz1 == 0 || rhall == 0) return false;
  float z0 = ((float)rawZ) - ((float)t.dig_z4);
  float z1 = ((float)rhall) - ((float)t.dig_xyz1);
  float z2 = (((float)t.dig_z3) * z1);
  float z3 = ((float)t.dig_z1) * ((float)rhall) / 32768.0f;
  float z4 = ((float)t.dig_z2) + z3;
  float z5 = (z0 * 131072.0f) - z2;
  uT = (z5 / ((z4) * 4.0f)) / 16.0f;
  return true;
}

int32_t microteslaToMagCounts(float uT) { return (int32_t)lroundf(uT * kMagCountsPerMicrotesla); }

}  // namespace ts
