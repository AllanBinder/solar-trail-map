// Heading from MMC5983MA field counts plus hard-iron calibration. The device
// has no accelerometer, so the heading is only right when held flat.
#pragma once

#include <stdint.h>

namespace ts {

struct MagCalibration {
  // Hard-iron offsets (counts) and per-axis soft-iron scale (simple diagonal).
  float offX = 0, offY = 0, offZ = 0;
  float scaleX = 1, scaleY = 1;
  bool valid = false;
};

// Collects min/max while the user turns the device flat through 360 degrees.
class MagCalibrator {
 public:
  void reset();
  void add(int32_t x, int32_t y, int32_t z);
  uint32_t samples() const { return n_; }
  // Ranges in counts (max - min) for the progress readout.
  int32_t rangeX() const { return n_ ? maxX_ - minX_ : 0; }
  int32_t rangeY() const { return n_ ? maxY_ - minY_ : 0; }
  // Enough rotation to trust? Needs both horizontal axes to have swung at least
  // minRange counts (Earth's horizontal field is ~0.2-0.4 G = 3300-6500 counts
  // peak, so a full turn gives a range of twice that).
  bool good(int32_t minRange = 2500) const;
  MagCalibration result() const;

 private:
  uint32_t n_ = 0;
  int32_t minX_ = 0, maxX_ = 0, minY_ = 0, maxY_ = 0, minZ_ = 0, maxZ_ = 0;
};

struct MagAxisMap {
  bool swapXY = false;
  int8_t signX = 1, signY = 1;
};

// Heading in degrees clockwise from north, [0, 360). declinationDeg is added
// (east positive) to turn magnetic into true.
float magHeading(int32_t x, int32_t y, const MagCalibration &cal, const MagAxisMap &axes, float declinationDeg);

// "N", "NE", ... for a heading.
const char *compassPoint(float deg);

}  // namespace ts
