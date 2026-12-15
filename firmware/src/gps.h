// ATGM336H on a UART with an optional power gate (PIN_GPS_EN). Off unless the
// app asks for a fix or tracking is on.
#pragma once

#include <stdint.h>

#include "map_render.h"
#include "nmea.h"

class Gps {
 public:
  void begin();
  void setPower(bool on);
  bool powered() const { return on_; }
  // Drain the UART; true if a position-bearing sentence arrived.
  bool poll(uint32_t now);
  ts::GpsInfo info(uint32_t now) const;

 private:
  void configure();
  ts::NmeaParser nmea_;
  bool on_ = false;
  bool everFix_ = false;
  uint32_t lastFixMs_ = 0;
  uint32_t poweredAt_ = 0;
  bool configured_ = false;
  double lat_ = 0, lon_ = 0;
};
