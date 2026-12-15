// What part of the world is on screen: centre (world units) + zoom over a
// w x h pixel screen of 256 px tiles.
#pragma once

#include <stdint.h>

#include "mercator.h"

namespace ts {

struct Viewport {
  uint32_t cu = 0x80000000u;  // centre, world units
  uint32_t cv = 0x80000000u;
  int z = 0;
  int w = 800;
  int h = 480;

  // Absolute pixel (at zoom z) of the screen's top-left corner.
  int64_t left() const { return worldToPixel(cu, z) - w / 2; }
  int64_t top() const { return worldToPixel(cv, z) - h / 2; }

  // World point to screen pixel (may be far off screen; int64 avoids overflow).
  void toScreen(uint32_t u, uint32_t v, int64_t &x, int64_t &y) const {
    x = worldToPixel(u, z) - left();
    y = worldToPixel(v, z) - top();
    // Shortest way around the antimeridian.
    const int64_t world = (int64_t)1 << (8 + z);
    if (x > world / 2) x -= world;
    if (x < -world / 2) x += world;
  }
  void toScreen(const WorldPt &p, int64_t &x, int64_t &y) const { toScreen(p.u, p.v, x, y); }

  // Screen pixel to world point.
  WorldPt fromScreen(int x, int y) const;

  // Move the centre by a number of screen pixels (v is clamped at the poles).
  void panPixels(int dx, int dy);

  // Change zoom keeping the centre.
  void setZoom(int nz) { z = nz < 0 ? 0 : (nz > kMaxZoom ? kMaxZoom : nz); }

  void centreLatLon(double &lat, double &lon) const { worldToLatLon(cu, cv, lat, lon); }
  void setCentreLatLon(double lat, double lon) {
    WorldPt p = latLonToWorld(lat, lon);
    cu = p.u;
    cv = p.v;
  }
  bool onScreen(int64_t x, int64_t y, int margin = 0) const {
    return x >= -margin && y >= -margin && x < w + margin && y < h + margin;
  }
};

}  // namespace ts
