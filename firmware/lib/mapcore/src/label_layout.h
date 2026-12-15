// Waypoint label layout (2026-12-08): ranks waypoints, decides which labels a
// zoom level shows, and places labels so they never overlap each other, a
// waypoint marker, the GPS marker or the fixed screen furniture. Pure logic,
// host tested; map_render.cpp does the drawing.
//
// Placement is greedy: labels are offered most important first (rank, then
// closeness to the GPS fix or the screen centre); each tries four spots
// around its marker (right, left, above, below) and takes the first one whose
// box (text plus halo plus a small gap) is fully on screen and hits nothing
// already placed or reserved. A label with no free spot is skipped.
#pragma once

#include <stdint.h>

namespace ts {

// Waypoint importance, from the GPX <type>/<sym>/<desc> text ("kind").
enum : uint8_t { kRankMinor = 1, kRankNormal = 2, kRankMajor = 3 };

// Peaks, lakes and settlements are major; camp sites, parking, toilets and
// the like are minor; everything else, including waypoints with no kind
// (usually the user's own), is normal. Case-insensitive keyword match.
uint8_t waypointRank(const char *kind);

// Lowest rank whose label is drawn at zoom z (see TS_LABEL_* in config.h).
// Waypoints below it still get a small dot, without a label.
uint8_t labelMinRank(int z);

struct LabelBox {
  int16_t x0, y0, x1, y1;  // x1, y1 exclusive
};

inline bool boxesOverlap(const LabelBox &a, const LabelBox &b, int gap) {
  return a.x0 < b.x1 + gap && b.x0 < a.x1 + gap && a.y0 < b.y1 + gap && b.y0 < a.y1 + gap;
}

// Box and text origin (baseline left) of a label of width tw beside a marker
// at (x, y). pos 0 right, 1 left, 2 above, 3 below. capH and desc are the
// font's ascent and descent, halo the halo width in pixels.
LabelBox labelCandidate(int pos, int x, int y, int tw, int capH, int desc, int halo, int &lx, int &ly);
constexpr int kLabelPositions = 4;

class LabelPlacer {
 public:
  static constexpr int kMax = 256;
  LabelPlacer(int w, int h, int gap) : w_(w), h_(h), gap_(gap) {}
  void clear() { n_ = 0; }
  void reset(int w, int h, int gap) {
    w_ = w;
    h_ = h;
    gap_ = gap;
    n_ = 0;
  }
  // Something labels must keep clear of (markers, screen furniture). Ignored
  // when full (labels then fail to place, never overlap).
  void reserve(const LabelBox &b);
  // True if b is fully on screen and keeps `gap` pixels from every box so far.
  bool fits(const LabelBox &b) const;
  // fits(), then remember b. False (and nothing remembered) otherwise.
  bool tryPlace(const LabelBox &b);
  int count() const { return n_; }

 private:
  int w_, h_, gap_;
  int n_ = 0;
  LabelBox boxes_[kMax];
};

}  // namespace ts
