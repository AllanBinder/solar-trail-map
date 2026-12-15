#include "fonts.h"

#include "fonts/FreeSans9pt7b.h"
#include "fonts/FreeSansBold12pt7b.h"
#include "fonts/FreeSansBold9pt7b.h"
#include "fonts/LabelBold12.h"

namespace ts {
const TsFont *const kFontSmall = &FreeSans9pt7b;
const TsFont *const kFontBold = &FreeSansBold9pt7b;
const TsFont *const kFontLarge = &FreeSansBold12pt7b;
const TsFont *const kFontLabel = &LabelBold12;
}  // namespace ts
