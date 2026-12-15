#include "mercator.h"

#include <math.h>

namespace ts {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwo32 = 4294967296.0;

uint32_t clampUnit(double t) {
  // t in [0, 1] mapped to [0, 2^32 - 1]
  double s = t * kTwo32;
  if (s <= 0.0) return 0;
  if (s >= kTwo32 - 1.0) return 0xFFFFFFFFu;
  return (uint32_t)s;
}
}  // namespace

WorldPt latLonToWorld(double lat, double lon) {
  if (lat > kMaxLat) lat = kMaxLat;
  if (lat < -kMaxLat) lat = -kMaxLat;
  while (lon < -180.0) lon += 360.0;
  while (lon >= 180.0) lon -= 360.0;
  double x = (lon + 180.0) / 360.0;
  double phi = lat * kPi / 180.0;
  double y = (1.0 - log(tan(phi) + 1.0 / cos(phi)) / kPi) / 2.0;
  WorldPt p;
  p.u = clampUnit(x);
  p.v = clampUnit(y);
  return p;
}

void worldToLatLon(uint32_t u, uint32_t v, double &lat, double &lon) {
  double x = (double)u / kTwo32;
  double y = (double)v / kTwo32;
  lon = x * 360.0 - 180.0;
  double n = kPi * (1.0 - 2.0 * y);
  lat = atan(sinh(n)) * 180.0 / kPi;
}

void tileForLatLon(double lat, double lon, int z, uint32_t &x, uint32_t &y) {
  if (z <= 0) {
    x = y = 0;
    return;
  }
  WorldPt p = latLonToWorld(lat, lon);
  x = p.u >> (32 - z);
  y = p.v >> (32 - z);
}

void tileOrigin(int z, uint32_t x, uint32_t y, double &lat, double &lon) {
  double n = (double)(1u << z);
  lon = x / n * 360.0 - 180.0;
  double m = kPi * (1.0 - 2.0 * y / n);
  lat = atan(sinh(m)) * 180.0 / kPi;
}

double metersPerPixel(double lat, int z) {
  return 156543.03392804097 * cos(lat * kPi / 180.0) / (double)(1u << z);
}

}  // namespace ts
