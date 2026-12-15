// 2 bpp framebuffer in the TPK pixel format (0 black, 1 dark gray, 2 light
// gray, 3 white; 4 px per byte, MSB first, row-major). Same layout on the host
// and the device, so the screen code is shared and a frame can be written out
// as a 2-bit grayscale PNG as is.
#pragma once

#include <stdint.h>

#include "font_types.h"

namespace ts {

enum : uint8_t { kBlack = 0, kDark = 1, kLight = 2, kWhite = 3 };

class Canvas {
 public:
  // buf must hold w * h / 4 bytes; w must be a multiple of 4.
  Canvas(int w, int h, uint8_t *buf) : w_(w), h_(h), stride_(w / 4), buf_(buf), cx0_(0), cy0_(0), cx1_(w), cy1_(h) {}

  // Drawing only touches pixels inside this rectangle (x1, y1 exclusive),
  // clamped to the canvas. Used to redraw just the strip a pan exposed.
  void setClip(int x0, int y0, int x1, int y1);
  void resetClip() { setClip(0, 0, w_, h_); }
  int clipX0() const { return cx0_; }
  int clipY0() const { return cy0_; }
  int clipX1() const { return cx1_; }
  int clipY1() const { return cy1_; }

  int width() const { return w_; }
  int height() const { return h_; }
  int stride() const { return stride_; }
  uint8_t *buffer() { return buf_; }
  const uint8_t *buffer() const { return buf_; }

  void clear(uint8_t v);
  inline void set(int x, int y, uint8_t v) {
    if (x < cx0_ || x >= cx1_ || y < cy0_ || y >= cy1_) return;
    uint8_t *p = buf_ + y * stride_ + (x >> 2);
    int sh = 6 - 2 * (x & 3);
    *p = (uint8_t)((*p & ~(3 << sh)) | ((v & 3) << sh));
  }
  inline uint8_t get(int x, int y) const {
    if ((unsigned)x >= (unsigned)w_ || (unsigned)y >= (unsigned)h_) return kWhite;
    return (buf_[y * stride_ + (x >> 2)] >> (6 - 2 * (x & 3))) & 3;
  }

  void hline(int x0, int x1, int y, uint8_t v);
  void fillRect(int x, int y, int w, int h, uint8_t v);
  void rect(int x, int y, int w, int h, uint8_t v, int thickness = 1);
  void line(int x0, int y0, int x1, int y1, uint8_t v);
  // Line drawn with a round brush of the given radius (0 = 1 px).
  void thickLine(int x0, int y0, int x1, int y1, int radius, uint8_t v);
  void fillCircle(int cx, int cy, int r, uint8_t v);
  void circle(int cx, int cy, int r, uint8_t v);
  void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint8_t v);
  void fillPolygon(const int *xs, const int *ys, int n, uint8_t v);

  // Copy a 256 x 256 2 bpp tile with its top-left at (x, y), clipped.
  void blitTile(const uint8_t *tile, int x, int y);
  // White square with dotted black diagonal hatching ("no map here"; dotted
  // so it survives the 1-bit conversion and stays light in 4-gray).
  void hatchRect(int x, int y, int w, int h);

  // Text. y is the baseline. Char 0xB0 draws a degree ring. Returns the x
  // after the last glyph.
  int text(const TsFont *f, int x, int y, const char *s, uint8_t v);
  // Text with a halo of `halo` px in haloColor around each glyph.
  int textHalo(const TsFont *f, int x, int y, const char *s, uint8_t v, uint8_t haloColor, int halo = 2);
  static int textWidth(const TsFont *f, const char *s);
  // Ascent of capital letters (for vertical centring), from the 'H' glyph.
  static int capHeight(const TsFont *f);

 private:
  int glyph(const TsFont *f, int x, int y, unsigned char c, uint8_t v, int grow);
  int w_, h_, stride_;
  uint8_t *buf_;
  int cx0_, cy0_, cx1_, cy1_;  // clip
};

}  // namespace ts
