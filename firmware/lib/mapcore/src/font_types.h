// Glyph and font structs, layout-identical to Adafruit GFX's GFXglyph/GFXfont
// but renamed so mapcore never collides with the library on the device.
#pragma once

#include <stdint.h>

#ifndef TS_FONT_DATA
#define TS_FONT_DATA  // flash data is memory mapped on the ESP32-S3; no PROGMEM needed
#endif

typedef struct {
  uint16_t bitmapOffset;
  uint8_t width;
  uint8_t height;
  uint8_t xAdvance;
  int8_t xOffset;
  int8_t yOffset;
} TsGlyph;

typedef struct {
  uint8_t *bitmap;
  TsGlyph *glyph;
  uint16_t first;
  uint16_t last;
  uint8_t yAdvance;
} TsFont;
