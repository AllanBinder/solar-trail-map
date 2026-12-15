// Compass: one of two chips, found at start.
//
// MMC5983MA (mag_0 board, I2C 0x30). Register-level driver ported from
// an earlier prototype. One-shot measurements only (the
// part idles at well under 1 uA between them); every reading is a SET/RESET
// bracket, which cancels the bridge offset and heals a scrambled film:
// field = (set - reset) / 2.
//
// Bosch BMM150 (Waveshare "BMM150 3-axis Magnetometer Sensor", I2C 0x10..0x13,
// added 2026-12-07, UNTESTED on hardware). Forced mode one-shots at the
// regular preset; the part drops back to sleep mode after each, and sleep()
// puts it in suspend before deep sleep or power off. Arithmetic in
// lib/mapcore/src/bmm150_math.*. Output is converted to MMC5983MA counts so
// the app, calibration and status screen work unchanged.
#pragma once

#include <stdint.h>

class Compass {
 public:
  enum class Chip : uint8_t { None, MMC5983MA, BMM150 };

  // Probes the MMC5983MA first (product ID 0x30 at 0x30), else a BMM150 at
  // 0x10..0x13 (chip ID 0x32). True if either answers.
  bool begin();
  bool present() const { return chip_ != Chip::None; }
  Chip chip() const { return chip_; }
  uint8_t address() const { return addr_; }
  const char *chipName() const;  // "MMC5983MA", "BMM150" or "none"
  // Field in counts relative to zero (16384 counts per gauss).
  bool read(int32_t &x, int32_t &y, int32_t &z);
  // Lowest power before deep sleep or power off. BMM150: suspend (begin()
  // after the wake brings it back, and so does the next read() if the sleep
  // was called off). MMC5983MA: nothing to do, it already idles between
  // one-shots.
  void sleep();

 private:
  bool beginMmc();
  bool beginBmm(uint8_t addr);
  bool readMmc(int32_t &x, int32_t &y, int32_t &z);
  bool readBmm(int32_t &x, int32_t &y, int32_t &z);

  Chip chip_ = Chip::None;
  uint8_t addr_ = 0;
  bool suspended_ = false;  // BMM150 put in suspend by sleep()
};
