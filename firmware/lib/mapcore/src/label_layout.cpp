#include "label_layout.h"

#include <ctype.h>
#include <string.h>

#include "ts_config.h"

namespace ts {

namespace {

struct Keyword {
  const char *word;
  uint8_t rank;
};

// First match wins, so the more specific words come first ("drinking water"
// is minor, "waterfall" normal, "water" major).
const Keyword kKeywords[] = {
    {"drinking", kRankMinor},  {"waterfall", kRankNormal}, {"camp", kRankMinor},     {"glamping", kRankMinor},
    {"parking", kRankMinor},   {"toilet", kRankMinor},     {"picnic", kRankMinor},   {"bench", kRankMinor},
    {"information", kRankMinor}, {"restaurant", kRankMinor}, {"cafe", kRankMinor},   {"shop", kRankMinor},
    {"fuel", kRankMinor},      {"peak", kRankMajor},       {"summit", kRankMajor},   {"mountain", kRankMajor},
    {"volcano", kRankMajor},   {"lake", kRankMajor},       {"reservoir", kRankMajor}, {"water", kRankMajor},
    {"village", kRankMajor},   {"town", kRankMajor},       {"city", kRankMajor},
};

bool containsNoCase(const char *hay, const char *needle) {
  const size_t n = strlen(needle);
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < n && hay[i] && tolower((unsigned char)hay[i]) == needle[i]) i++;
    if (i == n) return true;
  }
  return false;
}

}  // namespace

uint8_t waypointRank(const char *kind) {
  if (!kind || !kind[0]) return kRankNormal;
  for (const Keyword &k : kKeywords)
    if (containsNoCase(kind, k.word)) return k.rank;
  return kRankNormal;
}

uint8_t labelMinRank(int z) {
  if (z < TS_LABEL_NORMAL_FROM_Z) return kRankMajor;
  if (z < TS_LABEL_ALL_FROM_Z) return kRankNormal;
  return kRankMinor;
}

LabelBox labelCandidate(int pos, int x, int y, int tw, int capH, int desc, int halo, int &lx, int &ly) {
  const int off = TS_LABEL_OFFSET;  // marker radius + a little air
  switch (pos) {
    default:
    case 0:  // right, vertically centred on the marker
      lx = x + off;
      ly = y + capH / 2;
      break;
    case 1:  // left
      lx = x - off - tw;
      ly = y + capH / 2;
      break;
    case 2:  // above, centred
      lx = x - tw / 2;
      ly = y - off - desc;
      break;
    case 3:  // below, centred
      lx = x - tw / 2;
      ly = y + off + capH;
      break;
  }
  LabelBox b;
  b.x0 = (int16_t)(lx - halo);
  b.x1 = (int16_t)(lx + tw + halo);
  b.y0 = (int16_t)(ly - capH - halo);
  b.y1 = (int16_t)(ly + desc + halo);
  return b;
}

void LabelPlacer::reserve(const LabelBox &b) {
  if (n_ < kMax) boxes_[n_++] = b;
}

bool LabelPlacer::fits(const LabelBox &b) const {
  if (b.x0 < 0 || b.y0 < 0 || b.x1 > w_ || b.y1 > h_) return false;
  for (int i = 0; i < n_; i++)
    if (boxesOverlap(b, boxes_[i], gap_)) return false;
  return true;
}

bool LabelPlacer::tryPlace(const LabelBox &b) {
  if (n_ >= kMax || !fits(b)) return false;
  boxes_[n_++] = b;
  return true;
}

}  // namespace ts
