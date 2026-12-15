#include "nmea.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ts {

namespace {
int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}
}  // namespace

bool nmeaParseCoord(const char *f, char hemi, double &deg) {
  if (!f || !*f) return false;
  const char *dot = strchr(f, '.');
  int intLen = dot ? (int)(dot - f) : (int)strlen(f);
  if (intLen < 3) return false;
  int degDigits = intLen - 2;
  char d[4] = {0};
  if (degDigits > 3) return false;
  memcpy(d, f, degDigits);
  double minutes = atof(f + degDigits);
  double v = atoi(d) + minutes / 60.0;
  if (hemi == 'S' || hemi == 'W') v = -v;
  else if (hemi != 'N' && hemi != 'E') return false;
  deg = v;
  return true;
}

size_t nmeaBuild(const char *body, char *out, size_t cap) {
  uint8_t ck = 0;
  for (const char *p = body; *p; p++) ck ^= (uint8_t)*p;
  int n = snprintf(out, cap, "$%s*%02X\r\n", body, ck);
  return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

bool NmeaParser::feed(char c) {
  if (c == '$') {
    inSentence_ = true;
    len_ = 0;
    return false;
  }
  if (!inSentence_) return false;
  if (c == '\r' || c == '\n') {
    inSentence_ = false;
    buf_[len_] = 0;
    uint32_t before = fix_.sentences;
    parseSentence();
    return fix_.sentences != before;
  }
  if (len_ >= (int)sizeof(buf_) - 1) {
    inSentence_ = false;  // overlong, drop
    return false;
  }
  buf_[len_++] = c;
  return false;
}

void NmeaParser::parseSentence() {
  // checksum
  char *star = strrchr(buf_, '*');
  if (!star || star[1] == 0 || star[2] == 0) {
    fix_.badChecksums++;
    return;
  }
  int h = hexVal(star[1]), l = hexVal(star[2]);
  uint8_t ck = 0;
  for (char *p = buf_; p < star; p++) ck ^= (uint8_t)*p;
  if (h < 0 || l < 0 || ck != (uint8_t)(h * 16 + l)) {
    fix_.badChecksums++;
    return;
  }
  *star = 0;
  // split fields in place (keeping empty fields)
  char *f[24];
  int n = 0;
  char *p = buf_;
  f[n++] = p;
  while (*p && n < 24) {
    if (*p == ',') {
      *p = 0;
      f[n++] = p + 1;
    }
    p++;
  }
  if (strlen(f[0]) != 5) return;
  const char *type = f[0] + 2;  // skip talker
  auto fld = [&](int i) -> const char * { return i < n ? f[i] : ""; };
  if (!strcmp(type, "RMC")) {
    // 1 time, 2 status, 3 lat, 4 N/S, 5 lon, 6 E/W, 7 speed kn, 8 course, 9 date
    const char *t = fld(1);
    if (strlen(t) >= 6) {
      fix_.hh = (uint8_t)((t[0] - '0') * 10 + (t[1] - '0'));
      fix_.mm = (uint8_t)((t[2] - '0') * 10 + (t[3] - '0'));
      fix_.ss = (uint8_t)((t[4] - '0') * 10 + (t[5] - '0'));
    }
    const char *d = fld(9);
    if (strlen(d) == 6) {
      fix_.day = (uint8_t)((d[0] - '0') * 10 + (d[1] - '0'));
      fix_.month = (uint8_t)((d[2] - '0') * 10 + (d[3] - '0'));
      fix_.year = (uint16_t)(2000 + (d[4] - '0') * 10 + (d[5] - '0'));
    }
    bool ok = fld(2)[0] == 'A';
    double lat, lon;
    if (ok && nmeaParseCoord(fld(3), fld(4)[0], lat) && nmeaParseCoord(fld(5), fld(6)[0], lon)) {
      fix_.lat = lat;
      fix_.lon = lon;
      fix_.valid = true;
    } else {
      fix_.valid = false;
    }
    fix_.speedKmh = *fld(7) ? (float)(atof(fld(7)) * 1.852) : 0.0f;
    fix_.courseDeg = *fld(8) ? (float)atof(fld(8)) : -1.0f;
    fix_.sentences++;
  } else if (!strcmp(type, "GGA")) {
    // 1 time, 2 lat, 3 N/S, 4 lon, 5 E/W, 6 quality, 7 sats, 8 hdop, 9 alt
    int q = atoi(fld(6));
    fix_.sats = (uint8_t)atoi(fld(7));
    if (*fld(8)) fix_.hdop = (float)atof(fld(8));
    if (*fld(9)) fix_.altM = (float)atof(fld(9));
    double lat, lon;
    if (q > 0 && nmeaParseCoord(fld(2), fld(3)[0], lat) && nmeaParseCoord(fld(4), fld(5)[0], lon)) {
      fix_.lat = lat;
      fix_.lon = lon;
      fix_.valid = true;
    } else {
      fix_.valid = false;
    }
    fix_.sentences++;
  }
}

}  // namespace ts
