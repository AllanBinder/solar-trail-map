// Per-device hotspot name and password, derived from the chip so they are
// stable across firmware updates and never shared between devices. Nothing
// is stored and no WiFi code runs to compute them.
#pragma once

#include <stddef.h>

namespace device_id {
// "trail-slate-XXXX" (last two bytes of the factory base MAC).
void ssid(char *out, size_t n);
// One plain lowercase 8-letter English word (since 1.3.2), picked from the
// word list in lib/mapcore/src/device_words.cpp by a SHA-256 over a fixed
// label, the factory base MAC and the chip's 128-bit eFuse unique ID. The MAC
// alone is not enough to derive it (the hotspot broadcasts its MAC); the
// unique ID never leaves the chip. Used as the hotspot (WPA2) password and the
// page login password.
// 1.3.2 changed it on purpose, once (label "... v1" gave "xxxx-xxxx-xxxx",
// label "... v2" gives a word; only one slate existed and it was not sealed).
// Do not change the label, the inputs or the word list again: every slate
// would get a new password on its next update. n >= 9.
void password(char *out, size_t n);
}  // namespace device_id
