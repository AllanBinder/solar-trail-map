// Web Mercator (EPSG:3857) math for 256 px XYZ tiles.
//
// Positions are kept as "world" coordinates: normalised Mercator x/y scaled to
// the full uint32 range (u = 0 at 180 W, v = 0 at the north edge, 2^32 wraps
// once around). At zoom z one world pixel is 2^(24 - z) world units, so pixel
// math is integer shifts and the resolution is about 9 mm at the equator.
#pragma once

#include <stdint.h>

namespace ts {

constexpr double kMaxLat = 85.0511287798066;  // Mercator square limit
constexpr int kMaxZoom = 22;

struct WorldPt {
  uint32_t u;
  uint32_t v;
};

WorldPt latLonToWorld(double lat, double lon);
void worldToLatLon(uint32_t u, uint32_t v, double &lat, double &lon);

// World unit to absolute pixel at zoom z (0..kMaxZoom).
inline int64_t worldToPixel(uint32_t w, int z) { return (int64_t)(w >> (24 - z)); }
// Absolute pixel at zoom z to world units (wraps modulo 2^32 like the world).
inline uint32_t pixelToWorld(int64_t px, int z) { return (uint32_t)((uint64_t)px << (24 - z)); }

// Tile containing a lat/lon at zoom z (standard slippy numbering).
void tileForLatLon(double lat, double lon, int z, uint32_t &x, uint32_t &y);
// North-west corner of tile (z, x, y).
void tileOrigin(int z, uint32_t x, uint32_t y, double &lat, double &lon);

// Ground metres per screen pixel at a latitude and zoom.
double metersPerPixel(double lat, int z);

// Fixed point helpers for the TPK bbox fields.
inline double e7ToDeg(int32_t e7) { return (double)e7 / 1e7; }
inline int32_t degToE7(double d) { return (int32_t)(d * 1e7 + (d >= 0 ? 0.5 : -0.5)); }

}  // namespace ts
