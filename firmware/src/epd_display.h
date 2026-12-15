// Waveshare 7.5" V2 (UC8179) output for the 2 bpp canvas.
//
// GxEPD2's GxEPD2_750_T7 handles reset, the 1-bit partial LUTs and full
// refreshes (Gray mode, unchanged since 1.1.0). It has no 4-gray mode, so
// Epd750Gray adds one using Waveshare's own sequence for this panel
// (epd7in5_V2 init_4Gray: OTP waveform selected by forcing the temperature
// register, 0xE0 = 0x02, 0xE5 = 0x5F) and the two bit planes from
// gray4PlanesRow().
//
// Fast B&W (1.2.0) uses two more OTP waveforms picked the same way, as
// GxEPD2's GxEPD2_750_GDEY075T7 driver and Waveshare's epd7in5_V2
// init_part / init_fast do for this glass: 0xE5 = 0x6E "fast partial"
// (426 ms measured on the slate, 2026-12-08) and 0xE5 = 0x5A "fast full"
// (1.55 s measured). Frames go out with bulk SPI writes at
// TS_EPD_SPI_FAST_HZ; while the panel is awake a partial sends and refreshes
// only the rows that changed (none at all: no refresh). The panel stays powered for
// TS_EPD_FAST_AWAKE_MS after a fast frame (idle() then puts it to deep
// sleep), and while it is awake the controller still holds the last frame
// (N2OCP copies new to old after each refresh), so the next fast frame skips
// the reset, the power-on wait and re-sending the old frame.
// UNTESTED ON GLASS (2026-12-08): if Fast B&W looks wrong, Menu > Display
// switches back to Gray, which runs exactly the 1.1.0 refresh code.
#pragma once

#include <stdint.h>

#include "refresh_policy.h"

class EpdDisplay {
 public:
  // Where the time of the last show() went (ms). Only the fast path fills
  // the parts; total is always set.
  struct Timing {
    uint32_t convert = 0;  // 2 bpp -> 1 bpp (packTo1bpp for fast frames) and the row diff
    uint32_t wake = 0;     // reset + init + power on (0 when the panel was awake)
    uint32_t send = 0;     // SPI transfer of the frame(s)
    uint32_t panel = 0;    // refresh waveform (BUSY)
    uint32_t total = 0;
    int rows = 480;        // rows sent and refreshed (fast partial window), 0 = nothing changed
  };

  // Allocates the 1-bit frame buffers and brings up SPI + the panel.
  bool begin();
  // Show a 2 bpp frame (TS_SCREEN_W x TS_SCREEN_H) with the given refresh.
  void show(const uint8_t *fb2bpp, ts::RefreshKind kind);
  // Panel into deep sleep now (also done after every Gray-mode show(), and by
  // idle() after fast frames).
  void sleep();
  // Call from the loop: puts the panel to deep sleep once it has been awake
  // TS_EPD_FAST_AWAKE_MS after the last fast frame.
  void idle(uint32_t now);
  // True while the panel is powered between fast frames (the loop then stays
  // out of light sleep, see main.cpp).
  bool awake() const { return awake_; }
  // Milliseconds until idle() wants to act, or UINT32_MAX.
  uint32_t msUntilIdle(uint32_t now) const;
  // Called while the panel is busy (to keep sampling buttons).
  void setBusyCallback(void (*cb)(const void *));
  uint32_t lastRefreshMs() const { return timing_.total; }
  // Milliseconds since the current fast waveform started (called from the
  // busy callback), or UINT32_MAX when none is running.
  uint32_t waveformMs() const;
  const Timing &lastTiming() const { return timing_; }

 private:
  void fastSleep();
  static bool changedRows(const uint8_t *a, const uint8_t *b, int &y0, int &y1);
  uint8_t *mono_ = nullptr;  // frame being sent
  uint8_t *prev_ = nullptr;  // 1-bit version of what is on the glass now
  bool awake_ = false;        // fast path: powered, controller holds prev_
  uint32_t awakeSince_ = 0;   // end of the last fast frame
  Timing timing_;
};
