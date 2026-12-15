#include "dither.h"

#include <string.h>

namespace ts {

namespace {
const uint8_t kBayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
// A pixel of level L is white when bayer < kWhiteBelow[L].
const uint8_t kWhiteBelow[4] = {0, 5, 11, 16};
}  // namespace

void ditherTo1bpp(const uint8_t *src, int w, int h, uint8_t *dst) {
  const int sstride = w / 4, dstride = w / 8;
  for (int y = 0; y < h; y++) {
    const uint8_t *s = src + y * sstride;
    uint8_t *d = dst + y * dstride;
    const uint8_t *bay = kBayer4[y & 3];
    for (int xb = 0; xb < dstride; xb++) {
      uint8_t out = 0;
      for (int k = 0; k < 8; k++) {
        int x = xb * 8 + k;
        uint8_t lvl = (s[x >> 2] >> (6 - 2 * (x & 3))) & 3;
        if (bay[x & 3] < kWhiteBelow[lvl]) out |= (uint8_t)(0x80 >> k);
      }
      d[xb] = out;
    }
  }
}

namespace {
constexpr int kMaxW = 1024;
uint8_t gRows[3][kMaxW + 2];  // unpacked levels, one pixel of edge copy each side

void unpackRow(const uint8_t *src, int w, uint8_t *row) {
  for (int x = 0; x < w; x++) row[x + 1] = (src[x >> 2] >> (6 - 2 * (x & 3))) & 3;
  row[0] = row[1];
  row[w + 1] = row[w];
}
}  // namespace

void mapTo1bpp(const uint8_t *src, int w, int h, uint8_t *dst) {
  if (w > kMaxW) {  // not this panel; plain dither rather than overflow
    ditherTo1bpp(src, w, h, dst);
    return;
  }
  const int sstride = w / 4, dstride = w / 8;
  uint8_t *rp = gRows[0], *rc = gRows[1], *rn = gRows[2];
  unpackRow(src, w, rc);
  memcpy(rp, rc, (size_t)w + 2);
  for (int y = 0; y < h; y++) {
    if (y + 1 < h) unpackRow(src + (y + 1) * sstride, w, rn);
    else memcpy(rn, rc, (size_t)w + 2);
    uint8_t *d = dst + y * dstride;
    const bool hatchRow = (y % 3) == 0;
    const int dotPhase = y & 3;  // dots at (0,0) and (2,2) of every 4 x 4 cell
    for (int xb = 0; xb < dstride; xb++) {
      uint8_t out = 0;
      for (int k = 0; k < 8; k++) {
        const int x = xb * 8 + k, i = x + 1;
        const uint8_t L = rc[i];
        bool white;
        if (L == 3) {
          white = true;
        } else if (L == 0) {
          white = false;
        } else {
          const int n = (rp[i - 1] == L) + (rp[i] == L) + (rp[i + 1] == L) + (rc[i - 1] == L) + (rc[i + 1] == L) +
                        (rn[i - 1] == L) + (rn[i] == L) + (rn[i + 1] == L);
          if (L == 1) {
            white = n >= 7 ? !hatchRow : false;
          } else {
            const bool dot = (dotPhase == 0 && (x & 3) == 0) || (dotPhase == 2 && (x & 3) == 2);
            white = n <= 2 ? (x & 1) != 0 : !dot;  // thin light lines: dotted black
          }
        }
        if (white) out |= (uint8_t)(0x80 >> k);
      }
      d[xb] = out;
    }
    uint8_t *t = rp;
    rp = rc;
    rc = rn;
    rn = t;
  }
}

const MonoStyle kMonoLow = {false, false, 3, 6};
const MonoStyle kMonoHigh = {true, true, 2, 3};

namespace {
// Per source byte (4 px): does it hold a dark pixel, and its B/W output when
// it does not (light -> white, or a dot at pixel 0 / pixel 2).
struct BwTables {
  bool hasDark[256];
  uint8_t plain[256], dot0[256], dot2[256];
  BwTables() {
    for (int b = 0; b < 256; b++) {
      hasDark[b] = false;
      uint8_t p = 0, d0 = 0, d2 = 0;
      for (int k = 0; k < 4; k++) {
        int L = (b >> (6 - 2 * k)) & 3;
        if (L == 1) hasDark[b] = true;
        int vw = (L >= 2) ? 3 : 0;  // light and white -> white
        int v0 = (L == 2 && k == 0) ? 0 : vw, v2 = (L == 2 && k == 2) ? 0 : vw;
        p |= (uint8_t)(vw << (6 - 2 * k));
        d0 |= (uint8_t)(v0 << (6 - 2 * k));
        d2 |= (uint8_t)(v2 << (6 - 2 * k));
      }
      plain[b] = p;
      dot0[b] = d0;
      dot2[b] = d2;
    }
  }
};
const BwTables &bwTables() {
  static const BwTables t;
  return t;
}

struct PackTable {
  uint8_t nib[256];  // 4 px of 2 bpp -> 4 bits, MSB first
  PackTable() {
    for (int b = 0; b < 256; b++) {
      uint8_t o = 0;
      for (int k = 0; k < 4; k++)
        if (((b >> (6 - 2 * k)) & 3) >= 2) o |= (uint8_t)(8 >> k);
      nib[b] = o;
    }
  }
};
const PackTable &packTable() {
  static const PackTable t;
  return t;
}

inline uint8_t lvl(const uint8_t *row, int x, int w) {
  if (x < 0) x = 0;
  if (x >= w) x = w - 1;
  return (row[x >> 2] >> (6 - 2 * (x & 3))) & 3;
}
}  // namespace

void convertToBW(const uint8_t *src, uint8_t *dst, int w, int h, int x0, int y0, int x1, int y1,
                 const MonoStyle &st) {
  const BwTables &T = bwTables();
  const int stride = w / 4;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > w) x1 = w;
  if (y1 > h) y1 = h;
  for (int y = y0; y < y1; y++) {
    const uint8_t *rc = src + y * stride;
    const uint8_t *rp = src + (y > 0 ? y - 1 : 0) * stride;
    const uint8_t *rn = src + (y + 1 < h ? y + 1 : h - 1) * stride;
    uint8_t *d = dst + y * stride;
    const int phase = y & 3;
    const uint8_t *lut = !st.forestDots ? T.plain : phase == 0 ? T.dot0 : phase == 2 ? T.dot2 : T.plain;
    const bool hatchRow = st.waterHatch && (y % st.waterHatch) == 0;
    for (int b = x0 >> 2; b < (x1 >> 2); b++) {
      const uint8_t sb = rc[b];
      if (!T.hasDark[sb]) {
        d[b] = lut[sb];
        continue;
      }
      uint8_t out = lut[sb];  // non-dark pixels as the table says
      for (int k = 0; k < 4; k++) {
        if (((sb >> (6 - 2 * k)) & 3) != 1) continue;
        const int x = b * 4 + k;
        const int n = (lvl(rp, x - 1, w) == 1) + (lvl(rp, x, w) == 1) + (lvl(rp, x + 1, w) == 1) +
                      (lvl(rc, x - 1, w) == 1) + (lvl(rc, x + 1, w) == 1) + (lvl(rn, x - 1, w) == 1) +
                      (lvl(rn, x, w) == 1) + (lvl(rn, x + 1, w) == 1);
        bool black;
        if (n >= 7) black = hatchRow;
        else if (n <= st.thinMax) black = st.keepThin;
        else black = true;
        const int sh = 6 - 2 * k;
        out = (uint8_t)((out & ~(3 << sh)) | ((black ? 0 : 3) << sh));
      }
      d[b] = out;
    }
  }
}

void packTo1bpp(const uint8_t *src, int w, int h, uint8_t *dst) {
  const PackTable &P = packTable();
  const size_t n = (size_t)w * h / 8;
  for (size_t i = 0; i < n; i++) dst[i] = (uint8_t)((P.nib[src[2 * i]] << 4) | P.nib[src[2 * i + 1]]);
}

void gray4PlanesRow(const uint8_t *src, int w, uint8_t *out1, uint8_t *out2) {
  for (int xb = 0; xb < w / 8; xb++) {
    uint8_t a = 0, b = 0;
    for (int k = 0; k < 8; k++) {
      int x = xb * 8 + k;
      uint8_t lvl = (src[x >> 2] >> (6 - 2 * (x & 3))) & 3;
      uint8_t m = (uint8_t)(0x80 >> k);
      if (lvl == 0 || lvl == 2) a |= m;
      if (lvl == 0 || lvl == 1) b |= m;
    }
    out1[xb] = a;
    out2[xb] = b;
  }
}

}  // namespace ts
