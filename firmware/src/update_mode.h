// Update over WiFi: hotspot (and optionally a saved network), a small web
// page and plain HTTP endpoints for map packs, trail files and firmware.
// See README.md "Update over WiFi" for the procedure and the curl commands.
//
// run() takes over the loop task and never returns: update mode always ends
// with a restart (or, for a firmware on trial that was not kept, a rollback),
// so WiFi is completely off afterwards and the app starts clean with the new
// files. Nothing in here runs, links into the boot path or allocates unless
// run() is called.
#pragma once

#include <stdint.h>

class EpdDisplay;
class Buttons;

namespace update_mode {

enum class Reason : uint8_t {
  Menu,      // "Update over WiFi" chosen in the menu
  Recovery,  // recovery buttons held at start (maps, GPS, compass untouched)
  Trial,     // first boot of a firmware written over WiFi, not kept yet
};

// display and frame (2 bpp, TS_SCREEN_W x TS_SCREEN_H) may be null if they
// failed to come up: WiFi still starts, the screen just stays as it is.
// buildStamp: "Dec  6 2026 18:05:12" (src/build_info.cpp).
// quiet: where to go if nobody logs in. Entered with the recovery buttons
// from "off" (BackToOff) or from idle deep sleep (BackToSleep), e.g. the
// buttons squeezed in a bag: after TS_UPDATE_FROM_OFF_IDLE_MS without a login
// (or on B / the idle timeout) the slate goes back there instead of
// restarting into the map, so a stuck squeeze cannot cycle WiFi until the
// battery is flat. Cold power-on / reset recovery uses None (restart).
enum class QuietExit : uint8_t { None, BackToOff, BackToSleep };
[[noreturn]] void run(EpdDisplay *display, uint8_t *frame, Buttons &buttons, Reason why, const char *buildStamp,
                      QuietExit quiet);

}  // namespace update_mode
