#include "viewport.h"

namespace ts {

WorldPt Viewport::fromScreen(int x, int y) const {
  WorldPt p;
  p.u = pixelToWorld(left() + x, z);
  int64_t py = top() + y;
  const int64_t maxPy = ((int64_t)1 << (8 + z)) - 1;
  if (py < 0) py = 0;
  if (py > maxPy) py = maxPy;
  p.v = pixelToWorld(py, z);
  return p;
}

void Viewport::panPixels(int dx, int dy) {
  const int shift = 24 - z;
  cu = (uint32_t)(cu + (uint32_t)((int64_t)dx * ((int64_t)1 << shift)));
  int64_t v = (int64_t)cv + (int64_t)dy * ((int64_t)1 << shift);
  if (v < 0) v = 0;
  if (v > 0xFFFFFFFFLL) v = 0xFFFFFFFFLL;
  cv = (uint32_t)v;
}

}  // namespace ts
