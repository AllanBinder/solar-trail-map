#include "canvas.h"

#include <stdlib.h>
#include <string.h>

namespace ts {

namespace {
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
const uint8_t kFill[4] = {0x00, 0x55, 0xAA, 0xFF};
}  // namespace

void Canvas::clear(uint8_t v) {
  if (cx0_ == 0 && cy0_ == 0 && cx1_ == w_ && cy1_ == h_) memset(buf_, kFill[v & 3], (size_t)stride_ * h_);
  else fillRect(cx0_, cy0_, cx1_ - cx0_, cy1_ - cy0_, v);
}

void Canvas::setClip(int x0, int y0, int x1, int y1) {
  cx0_ = imax(0, x0);
  cy0_ = imax(0, y0);
  cx1_ = imin(w_, x1);
  cy1_ = imin(h_, y1);
  if (cx1_ < cx0_) cx1_ = cx0_;
  if (cy1_ < cy0_) cy1_ = cy0_;
}

void Canvas::hline(int x0, int x1, int y, uint8_t v) {
  if (y < cy0_ || y >= cy1_) return;
  if (x0 > x1) {
    int t = x0;
    x0 = x1;
    x1 = t;
  }
  x0 = imax(x0, cx0_);
  x1 = imin(x1, cx1_ - 1);
  if (x0 > x1) return;
  uint8_t *row = buf_ + y * stride_;
  // leading partial byte
  while (x0 <= x1 && (x0 & 3)) set(x0++, y, v);
  // whole bytes
  int bytes = (x1 - x0 + 1) >> 2;
  if (bytes > 0) {
    memset(row + (x0 >> 2), kFill[v & 3], bytes);
    x0 += bytes * 4;
  }
  while (x0 <= x1) set(x0++, y, v);
}

void Canvas::fillRect(int x, int y, int w, int h, uint8_t v) {
  for (int j = imax(y, cy0_); j < imin(y + h, cy1_); j++) hline(x, x + w - 1, j, v);
}

void Canvas::rect(int x, int y, int w, int h, uint8_t v, int t) {
  fillRect(x, y, w, t, v);
  fillRect(x, y + h - t, w, t, v);
  fillRect(x, y, t, h, v);
  fillRect(x + w - t, y, t, h, v);
}

void Canvas::line(int x0, int y0, int x1, int y1, uint8_t v) { thickLine(x0, y0, x1, y1, 0, v); }

void Canvas::thickLine(int x0, int y0, int x1, int y1, int r, uint8_t v) {
  // Reject lines entirely off screen (with brush margin).
  if ((x0 < -r && x1 < -r) || (y0 < -r && y1 < -r) || (x0 >= w_ + r && x1 >= w_ + r) ||
      (y0 >= h_ + r && y1 >= h_ + r))
    return;
  // Precomputed disc half-widths for radius r (r is small).
  int half[16];
  if (r > 15) r = 15;
  for (int dy = 0; dy <= r; dy++) {
    int dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= r * r + r) dx++;
    half[dy] = dx;
  }
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  int steps = 0;
  for (;;) {
    if (r == 0) {
      set(x0, y0, v);
    } else {
      // Stamp the whole disc at every step: cheap at these radii and it keeps
      // joins and ends round.
      for (int k = -r; k <= r; k++) hline(x0 - half[abs(k)], x0 + half[abs(k)], y0 + k, v);
    }
    if (x0 == x1 && y0 == y1) break;
    if (++steps > 20000) break;  // safety for absurd coordinates (callers clip first)
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void Canvas::fillCircle(int cx, int cy, int r, uint8_t v) {
  for (int dy = -r; dy <= r; dy++) {
    int dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= r * r + r) dx++;
    hline(cx - dx, cx + dx, cy + dy, v);
  }
}

void Canvas::circle(int cx, int cy, int r, uint8_t v) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    set(cx + x, cy + y, v);
    set(cx + y, cy + x, v);
    set(cx - y, cy + x, v);
    set(cx - x, cy + y, v);
    set(cx - x, cy - y, v);
    set(cx - y, cy - x, v);
    set(cx + y, cy - x, v);
    set(cx + x, cy - y, v);
    y++;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      x--;
      err += 2 * (y - x) + 1;
    }
  }
}

void Canvas::fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint8_t v) {
  int xs[3] = {x0, x1, x2}, ys[3] = {y0, y1, y2};
  fillPolygon(xs, ys, 3, v);
}

void Canvas::fillPolygon(const int *xs, const int *ys, int n, uint8_t v) {
  if (n < 3) return;
  int ymin = ys[0], ymax = ys[0];
  for (int i = 1; i < n; i++) {
    ymin = imin(ymin, ys[i]);
    ymax = imax(ymax, ys[i]);
  }
  ymin = imax(ymin, 0);
  ymax = imin(ymax, h_ - 1);
  int nodes[16];
  if (n > 16) n = 16;
  for (int y = ymin; y <= ymax; y++) {
    int cnt = 0;
    // sample at pixel centre
    for (int i = 0, j = n - 1; i < n; j = i++) {
      int yi = ys[i], yj = ys[j];
      if ((yi <= y && yj > y) || (yj <= y && yi > y)) {
        nodes[cnt++] = xs[i] + (int)((long)(y - yi) * (xs[j] - xs[i]) / (yj - yi));
      }
    }
    // sort (tiny n)
    for (int a = 1; a < cnt; a++)
      for (int b = a; b > 0 && nodes[b - 1] > nodes[b]; b--) {
        int t = nodes[b];
        nodes[b] = nodes[b - 1];
        nodes[b - 1] = t;
      }
    for (int k = 0; k + 1 < cnt; k += 2) hline(nodes[k], nodes[k + 1], y, v);
  }
  // edges, so thin slivers still show
  for (int i = 0, j = n - 1; i < n; j = i++) line(xs[j], ys[j], xs[i], ys[i], v);
}

void Canvas::blitTile(const uint8_t *tile, int x, int y) {
  // Tile pixel range [x0, x1) x [y0, y1) that lands inside the clip.
  const int y0 = imax(0, cy0_ - y), y1 = imin(256, cy1_ - y);
  const int x0 = imax(0, cx0_ - x), x1 = imin(256, cx1_ - x);
  if (y0 >= y1 || x0 >= x1) return;
  for (int r = y0; r < y1; r++) {
    const uint8_t *src = tile + r * 64;
    uint8_t *drow = buf_ + (y + r) * stride_;
    int c = x0;
    // leading pixels up to a destination byte boundary
    while (c < x1 && ((x + c) & 3)) {
      set(x + c, y + r, (src[c >> 2] >> (6 - 2 * (c & 3))) & 3);
      c++;
    }
    // whole destination bytes: 4 source pixels each, shifted if the tile is
    // not on a 4 px boundary (2 bits per pixel)
    const int k = c & 3;
    if (k == 0) {
      int bytes = (x1 - c) >> 2;
      memcpy(drow + ((x + c) >> 2), src + (c >> 2), (size_t)bytes);
      c += bytes * 4;
    } else {
      const int sh = 2 * k;
      while (c + 4 <= x1) {
        const int si = c >> 2;  // si + 1 <= 63 here (c + 4 <= 256 with k > 0)
        drow[(x + c) >> 2] = (uint8_t)((src[si] << sh) | (src[si + 1] >> (8 - sh)));
        c += 4;
      }
    }
    for (; c < x1; c++) set(x + c, y + r, (src[c >> 2] >> (6 - 2 * (c & 3))) & 3);
  }
}

void Canvas::hatchRect(int x, int y, int w, int h) {
  fillRect(x, y, w, h, kWhite);
  int ya = imax(y, cy0_), yb = imin(y + h, cy1_);
  int xa = imax(x, cx0_), xb = imin(x + w, cx1_);
  for (int j = ya; j < yb; j++)
    for (int i = xa; i < xb; i++)
      if (((i + j) & 15) == 0 && !(i & 1)) set(i, j, kBlack);
}

int Canvas::textWidth(const TsFont *f, const char *s) {
  int w = 0;
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == 0xB0) {
      w += 7;
      continue;
    }
    if (c < f->first || c > f->last) c = '?';
    w += f->glyph[c - f->first].xAdvance;
  }
  return w;
}

int Canvas::capHeight(const TsFont *f) {
  const TsGlyph &g = f->glyph['H' - f->first];
  return -g.yOffset;
}

int Canvas::glyph(const TsFont *f, int x, int y, unsigned char c, uint8_t v, int grow) {
  if (c == 0xB0) {  // degree ring, top aligned with caps
    int ch = capHeight(f);
    for (int dy = -grow; dy <= grow; dy++)
      for (int dx = -grow; dx <= grow; dx++) {
        circle(x + 3 + dx, y - ch + 2 + dy, 2, v);
      }
    return 7;
  }
  if (c < f->first || c > f->last) c = '?';
  const TsGlyph &g = f->glyph[c - f->first];
  const uint8_t *bm = f->bitmap + g.bitmapOffset;
  int bit = 0;
  uint8_t bits = 0;
  for (int yy = 0; yy < g.height; yy++) {
    for (int xx = 0; xx < g.width; xx++) {
      if (!(bit++ & 7)) bits = *bm++;
      if (bits & 0x80) {
        int px = x + g.xOffset + xx, py = y + g.yOffset + yy;
        if (grow == 0) set(px, py, v);
        else
          for (int dy = -grow; dy <= grow; dy++)
            for (int dx = -grow; dx <= grow; dx++)
              if (dx * dx + dy * dy <= grow * grow + 1) set(px + dx, py + dy, v);
      }
      bits <<= 1;
    }
  }
  return g.xAdvance;
}

int Canvas::text(const TsFont *f, int x, int y, const char *s, uint8_t v) {
  for (; *s; s++) x += glyph(f, x, y, (unsigned char)*s, v, 0);
  return x;
}

int Canvas::textHalo(const TsFont *f, int x, int y, const char *s, uint8_t v, uint8_t haloColor, int halo) {
  int xx = x;
  for (const char *p = s; *p; p++) xx += glyph(f, xx, y, (unsigned char)*p, haloColor, halo);
  return text(f, x, y, s, v);
}

}  // namespace ts
