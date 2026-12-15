// Conversions from the 2 bpp canvas to what the UC8179 panel takes.
#pragma once

#include <stdint.h>

namespace ts {

// 1 bpp, GxEPD2 convention (bit 1 = white, MSB = leftmost), ordered 4x4 Bayer
// dither: black stays black, dark gray is ~1/3 white, light gray ~2/3 white,
// white stays white. dst holds w * h / 8 bytes.
void ditherTo1bpp(const uint8_t *src2bpp, int w, int h, uint8_t *dst1bpp);

// 1 bpp, same bit convention, map-aware (2026-12-08; what the panel gets for
// every 1-bit frame since 1.2.0). Looks at each gray pixel's 8 neighbours:
//   dark gray  (contours, streams, water, buildings): thin parts and area
//              edges go solid black, so 1 px contours and streams stay
//              continuous lines; inside a dark area (8 dark neighbours, or 7
//              at a corner) a horizontal line every 3rd row (water hatching).
//   light gray (forest, scree, major road fill): a sparse dot screen, 2 px in
//              16, so black contours, paths and text on top stay legible;
//              isolated or 1 px light lines (the "no map here" hatch) become
//              dotted black (even columns).
//   black and white stay as they are.
// Pixels outside the frame count as copies of the edge pixel.
void mapTo1bpp(const uint8_t *src2bpp, int w, int h, uint8_t *dst1bpp);

// Fast B&W (1.3.0): how the gray basemap becomes black and white. Applied to
// the basemap layer only (before trails, labels and the rest are drawn on
// top), into a 2 bpp buffer that holds only black (0) and white (3).
//   dark gray pixels: inside an area (7 or 8 dark neighbours) -> a hatch line
//     every `waterHatch` rows (0 = none); thin (at most `thinMax` dark
//     neighbours: 1 px minor contours, thin streams) -> black only if
//     keepThin; everything between (2 px index contours, rivers, water and
//     building edges) -> black.
//   light gray (forest, scree, major road fill): white, or with forestDots a
//     2-in-16 dot screen.
struct MonoStyle {
  bool forestDots;
  bool keepThin;
  uint8_t thinMax;
  uint8_t waterHatch;
};
// "Map detail: Low" (default): no forest screen, no minor contours, water as
// an outline with a line every 6th row. "High": the 1.2.0 look.
extern const MonoStyle kMonoLow;
extern const MonoStyle kMonoHigh;

// Convert the rectangle [x0, x1) x [y0, y1) of a 2 bpp gray frame into dst
// (same size and layout) as black/white 2 bpp. x0 and x1 must be multiples
// of 4. Neighbours are read from src (edge pixels repeat at the frame edge),
// so a strip can be converted on its own as long as src is complete.
void convertToBW(const uint8_t *src2bpp, uint8_t *dst2bpp, int w, int h, int x0, int y0, int x1, int y1,
                 const MonoStyle &style);

// 2 bpp -> 1 bpp threshold (black and dark gray -> black, light gray and
// white -> white), table driven. For frames already converted to B&W.
void packTo1bpp(const uint8_t *src2bpp, int w, int h, uint8_t *dst1bpp);

// One row of the UC8179 4-gray bit planes (Waveshare epd7in5_V2 4-gray scheme):
//   level      plane1 (cmd 0x10)  plane2 (cmd 0x13)
//   3 white          0                  0
//   2 light          1                  0
//   1 dark           0                  1
//   0 black          1                  1
// src is w/4 bytes of 2 bpp, out1/out2 get w/8 bytes each.
void gray4PlanesRow(const uint8_t *src2bpp, int w, uint8_t *out1, uint8_t *out2);

}  // namespace ts
