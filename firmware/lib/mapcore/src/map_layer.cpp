#include "map_layer.h"

#include <string.h>

namespace ts {

namespace {
bool sameStyle(const MonoStyle &a, const MonoStyle &b) {
  return a.forestDots == b.forestDots && a.keepThin == b.keepThin && a.thinMax == b.thinMax &&
         a.waterHatch == b.waterHatch;
}
}  // namespace

void MapLayer::setBuffers(int w, int h, uint8_t *gray, uint8_t *bw) {
  w_ = w;
  h_ = h;
  gray_ = gray;
  bw_ = bw;
  invalidate();
}

void MapLayer::drawRect(const Viewport &vp, TpkReader &pack, TileCache &cache, const TrailSet *trails, int x0,
                        int y0, int x1, int y1, RenderStats *stats) {
  Canvas c(w_, h_, gray_);
  c.setClip(x0, y0, x1, y1);
  if (pack.isOpen()) drawBasemap(c, vp, pack, cache, stats);
  else c.clear(kWhite);
  if (trails && !trails->empty()) drawTrails(c, vp, *trails, stats);
}

// Move the content by (-dx, -dy): what was at (x + dx, y + dy) is now at
// (x, y). dx is a multiple of 4; |dx| < w, |dy| < h.
void MapLayer::shift(uint8_t *buf, int dx, int dy) {
  const int stride = w_ / 4, bx = dx / 4;
  const int len = stride - (bx < 0 ? -bx : bx);
  const int dOff = bx < 0 ? -bx : 0, sOff = bx > 0 ? bx : 0;
  auto row = [&](int y) {
    const int sy = y + dy;
    if (sy < 0 || sy >= h_) return;
    memmove(buf + y * stride + dOff, buf + sy * stride + sOff, (size_t)len);
  };
  if (dy > 0)
    for (int y = 0; y < h_; y++) row(y);
  else
    for (int y = h_ - 1; y >= 0; y--) row(y);
}

MapLayer::Result MapLayer::update(const Viewport &vp, TpkReader &pack, TileCache &cache, const TrailSet *trails,
                                  bool bw, const MonoStyle &style, RenderStats *stats) {
  Result res;
  if (!gray_) return res;
  if (!bw_) bw = false;
  const int64_t left = vp.left(), top = vp.top();
  const int64_t dx = left - left_, dy = top - top_;
  const bool canShift = valid_ && vp.z == z_ && trails == trails_ && (dx & 3) == 0 && dx > -w_ && dx < w_ &&
                        dy > -h_ && dy < h_;
  const bool bwOk = bw && bwValid_ && sameStyle(style, style_);
  if (canShift && (dx != 0 || dy != 0)) {
    const int sx = (int)dx, sy = (int)dy;
    shift(gray_, sx, sy);
    if (bwOk) shift(bw_, sx, sy);
    // Exposed: a vertical strip (horizontal pan) and a horizontal strip.
    int vx0 = 0, vx1 = 0, hy0 = 0, hy1 = 0;
    if (sx > 0) vx0 = w_ - sx, vx1 = w_;
    else if (sx < 0) vx0 = 0, vx1 = -sx;
    if (sy > 0) hy0 = h_ - sy, hy1 = h_;
    else if (sy < 0) hy0 = 0, hy1 = -sy;
    if (vx1 > vx0) drawRect(vp, pack, cache, trails, vx0, 0, vx1, h_, stats);
    if (hy1 > hy0) drawRect(vp, pack, cache, trails, 0, hy0, w_, hy1, stats);
    res.drawnPx = (vx1 - vx0) * h_ + (hy1 - hy0) * w_;
    if (bwOk) {
      // Convert the new strips plus a margin on the old side: those pixels'
      // neighbours changed.
      if (vx1 > vx0) convertToBW(gray_, bw_, w_, h_, vx0 - 4, 0, vx1 + 4, h_, style);
      if (hy1 > hy0) convertToBW(gray_, bw_, w_, h_, 0, hy0 - 1, w_, hy1 + 1, style);
      // The frame edges: pixels that were inside before now have the edge
      // rule (missing neighbours repeat the edge), and the other way round.
      convertToBW(gray_, bw_, w_, h_, 0, 0, w_, 1, style);
      convertToBW(gray_, bw_, w_, h_, 0, h_ - 1, w_, h_, style);
      convertToBW(gray_, bw_, w_, h_, 0, 0, 4, h_, style);
      convertToBW(gray_, bw_, w_, h_, w_ - 4, 0, w_, h_, style);
    }
    res.reused = true;
  } else if (!canShift || !valid_) {
    drawRect(vp, pack, cache, trails, 0, 0, w_, h_, stats);
    res.drawnPx = w_ * h_;
    bwValid_ = false;
  }
  valid_ = true;
  z_ = vp.z;
  left_ = left;
  top_ = top;
  trails_ = trails;
  if (bw && !(bwValid_ && sameStyle(style, style_))) {
    convertToBW(gray_, bw_, w_, h_, 0, 0, w_, h_, style);
    style_ = style;
    bwValid_ = true;
  } else if (!bw && res.reused && !bwOk) {
    bwValid_ = false;  // the B/W copy was not shifted along
  }
  if (bw) bwValid_ = true;
  return res;
}

}  // namespace ts
