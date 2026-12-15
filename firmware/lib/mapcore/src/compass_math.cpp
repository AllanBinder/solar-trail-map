#include "compass_math.h"

#include <math.h>

namespace ts {

void MagCalibrator::reset() { n_ = 0; }

void MagCalibrator::add(int32_t x, int32_t y, int32_t z) {
  if (n_ == 0) {
    minX_ = maxX_ = x;
    minY_ = maxY_ = y;
    minZ_ = maxZ_ = z;
  } else {
    if (x < minX_) minX_ = x;
    if (x > maxX_) maxX_ = x;
    if (y < minY_) minY_ = y;
    if (y > maxY_) maxY_ = y;
    if (z < minZ_) minZ_ = z;
    if (z > maxZ_) maxZ_ = z;
  }
  n_++;
}

bool MagCalibrator::good(int32_t minRange) const { return n_ >= 20 && rangeX() >= minRange && rangeY() >= minRange; }

MagCalibration MagCalibrator::result() const {
  MagCalibration c;
  if (n_ == 0) return c;
  c.offX = (maxX_ + minX_) * 0.5f;
  c.offY = (maxY_ + minY_) * 0.5f;
  c.offZ = (maxZ_ + minZ_) * 0.5f;
  float rx = (float)rangeX(), ry = (float)rangeY();
  if (rx > 0 && ry > 0) {
    float avg = (rx + ry) * 0.5f;
    c.scaleX = avg / rx;
    c.scaleY = avg / ry;
  }
  c.valid = good();
  return c;
}

float magHeading(int32_t x, int32_t y, const MagCalibration &cal, const MagAxisMap &axes, float decl) {
  float fx = (x - cal.offX) * cal.scaleX;
  float fy = (y - cal.offY) * cal.scaleY;
  if (axes.swapXY) {
    float t = fx;
    fx = fy;
    fy = t;
  }
  fx *= axes.signX;
  fy *= axes.signY;
  // Device "forward" (screen up) is +X; field pointing north along +X = 0 deg,
  // turning the device clockwise rotates the field to -Y in the device frame.
  float h = atan2f(-fy, fx) * 57.29578f + decl;
  while (h < 0) h += 360.0f;
  while (h >= 360.0f) h -= 360.0f;
  return h;
}

const char *compassPoint(float deg) {
  static const char *const pts[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int i = (int)floorf((deg + 22.5f) / 45.0f) & 7;
  return pts[i];
}

}  // namespace ts
