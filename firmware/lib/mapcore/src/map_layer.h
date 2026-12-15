// The map layer (1.3.0): basemap tiles plus trails for the current view, kept
// between frames in a gray buffer and (Fast B&W) a black/white copy. A pan
// by a multiple of 4 px within one screen shifts both buffers and draws and
// converts only the strip the pan exposed; anything else redraws the layer.
// Waypoints, labels, the GPS marker and the screen furniture are drawn on a
// copy of the layer every frame (they depend on the whole screen).
#pragma once

#include <stdint.h>

#include "canvas.h"
#include "dither.h"
#include "map_render.h"
#include "tile_cache.h"
#include "tpk.h"
#include "trails.h"
#include "viewport.h"

namespace ts {

class MapLayer {
 public:
  // Two w x h 2 bpp buffers (w * h / 4 bytes each); bw may be null (no Fast
  // B&W). Without buffers ready() is false and MapApp draws directly.
  void setBuffers(int w, int h, uint8_t *gray, uint8_t *bw);
  bool ready() const { return gray_ != nullptr; }
  void invalidate() { valid_ = bwValid_ = false; }

  struct Result {
    bool reused = false;  // shifted, only a strip was drawn
    int drawnPx = 0;      // pixels redrawn (whole screen when not reused)
  };
  // Bring the layer up to date for vp. trails null = trails off. With bw,
  // the black/white copy (style) is brought up to date too.
  Result update(const Viewport &vp, TpkReader &pack, TileCache &cache, const TrailSet *trails, bool bw,
                const MonoStyle &style, RenderStats *stats);
  const uint8_t *gray() const { return gray_; }
  const uint8_t *bw() const { return bw_; }

 private:
  void drawRect(const Viewport &vp, TpkReader &pack, TileCache &cache, const TrailSet *trails, int x0, int y0,
                int x1, int y1, RenderStats *stats);
  void shift(uint8_t *buf, int dx, int dy);
  int w_ = 0, h_ = 0;
  uint8_t *gray_ = nullptr, *bw_ = nullptr;
  bool valid_ = false, bwValid_ = false;
  int z_ = -1;
  int64_t left_ = 0, top_ = 0;
  const TrailSet *trails_ = nullptr;
  MonoStyle style_ = {false, false, 0, 0};
};

}  // namespace ts
