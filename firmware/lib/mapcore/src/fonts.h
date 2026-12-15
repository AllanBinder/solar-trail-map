// The fonts the map UI uses (vendored Adafruit FreeSans, 7-bit ASCII, plus a
// small DejaVu Sans Bold rasterized by scripts/make_gfx_font.py for labels).
#pragma once

#include "font_types.h"

namespace ts {
extern const TsFont *const kFontSmall;  // FreeSans 9 pt: status strip, screens
extern const TsFont *const kFontBold;   // FreeSans Bold 9 pt: menu, messages
extern const TsFont *const kFontLarge;  // FreeSans Bold 12 pt: titles
extern const TsFont *const kFontLabel;  // DejaVu Sans Bold 12 px (cap height 9 px): waypoint labels on the map
}  // namespace ts
