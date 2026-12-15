// Minimal NMEA 0183 parser for the ATGM336H (AT6558). Fed byte by byte from
// the UART. Understands RMC and GGA from any talker (GP, GN, BD, GL, GA) and
// checks the checksum. Also builds $PCAS config sentences.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ts {

struct GpsFix {
  bool valid = false;  // RMC status A and GGA quality > 0 (whichever came last)
  double lat = 0, lon = 0;
  uint8_t sats = 0;      // satellites used (GGA)
  float hdop = 99.9f;
  float altM = 0;
  float speedKmh = 0;    // RMC
  float courseDeg = -1;  // RMC, -1 if empty
  uint8_t hh = 0, mm = 0, ss = 0;  // UTC
  uint8_t day = 0, month = 0;
  uint16_t year = 0;
  uint32_t sentences = 0;  // good sentences seen
  uint32_t badChecksums = 0;
};

class NmeaParser {
 public:
  // Returns true when a sentence that updated the fix completed.
  bool feed(char c);
  const GpsFix &fix() const { return fix_; }
  void invalidate() { fix_.valid = false; }

 private:
  void parseSentence();
  char buf_[96];
  int len_ = 0;
  bool inSentence_ = false;
  GpsFix fix_;
};

// Builds "$<body>*HH\r\n" into out. Returns the length, 0 if it does not fit.
size_t nmeaBuild(const char *body, char *out, size_t cap);

// Parse "ddmm.mmmm" + hemisphere into signed degrees. False if empty/invalid.
bool nmeaParseCoord(const char *field, char hemi, double &deg);

}  // namespace ts
