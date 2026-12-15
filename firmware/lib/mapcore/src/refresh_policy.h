// Decides how the next frame goes to the e-paper.
//
// Gray mode (the 1.1.0 behaviour; also the mono policy update mode uses):
//   Pan / overlay change   -> 1-bit partial refresh (GxEPD2 register LUT, ~1.6 s)
//   every N-th partial     -> full refresh (clears ghosting)
//   zoom / screen change   -> full refresh
//   4-gray on: full refreshes are 4-gray; after a run of partials the screen
//   settles back to 4-gray once input has been quiet for settleMs.
//
// Fast mode (Fast B&W, 1.2.0; 1.3.0 timings):
//   every change           -> fast partial (OTP fast waveform, 426 ms measured),
//                             zooms and menu open/close included
//   Page (Status, calibration screen) -> fast full (1.55 s measured): a white
//                             page over a partial would show the map's ghost
//   quiet for cleanQuietMs after any fast frame (1.3.3)
//                          -> FastSettle: one full-strength refresh (the
//                             panel's stock full waveform, about 4.2 s). A
//                             fast frame does not set the ink firmly and the
//                             black fades in patches while the panel rests,
//                             so the screen is never left on one. It also
//                             clears ghosting. The caller only polls when no
//                             button is down or queued.
//   at least maxPartials partials: the settle is due after cleanQuietMaxMs
//                             instead. A change itself is never made to wait
//                             for a full refresh.
//   first frame and the first frame after a mode switch are fast full.
//   resting(): the frame before sleep or power off is a FastSettle.
#pragma once

#include <stdint.h>

namespace ts {

// Page: a full-screen page (Status, compass calibration) replaces the map.
enum class ChangeKind : uint8_t { None, Overlay, Pan, Zoom, Screen, Page };
enum class RefreshKind : uint8_t { None, Partial1, Full1, FullGray, FastPartial, FastFull, FastSettle };
enum class DisplayMode : uint8_t { Gray = 0, Fast = 1 };

// Menu text for a mode ("Gray", "Fast B&W").
const char *displayModeName(DisplayMode m);
// The mode to start in from the byte saved in NVS (-1 = never saved, or any
// value that is not a mode): the default when unknown, and always Fast when
// the build has no gray mode.
DisplayMode displayModeFromNvs(int stored, bool grayAvailable, bool defaultFast);

struct FastParams {
  uint32_t cleanQuietMs = 14000;
  int maxPartials = 40;
  uint32_t cleanQuietMaxMs = 4000;
};

class RefreshPolicy {
 public:
  RefreshPolicy(bool gray4, int partialsBeforeFull, uint32_t settleMs)
      : gray4_(gray4), maxPartials_(partialsBeforeFull), settleMs_(settleMs) {}

  // A change happened at `now`; what refresh does it need right away?
  RefreshKind onChange(ChangeKind c, uint32_t now);
  // Call from the idle loop: returns FullGray (gray mode settle) or
  // FastSettle (fast mode) when one is due.
  RefreshKind poll(uint32_t now);
  // A change whose frame will stay on the glass for a long time (the sleep
  // and power-off screens): full strength in fast mode, onChange() otherwise.
  RefreshKind resting(ChangeKind c, uint32_t now);
  // Milliseconds until poll() might return something, or UINT32_MAX.
  uint32_t msUntilDue(uint32_t now) const;

  bool gray4() const { return gray4_ && mode_ == DisplayMode::Gray; }
  void setGray4(bool on) { gray4_ = on; }
  // Switch mode; the next change is a full refresh in the new mode.
  void setMode(DisplayMode m) {
    if (m != mode_) first_ = true;
    mode_ = m;
    partials_ = 0;
    dithered_ = false;
    restDue_ = false;
  }
  DisplayMode mode() const { return mode_; }
  void setFastParams(const FastParams &p) { fast_ = p; }
  int partialsSinceFull() const { return partials_; }

 private:
  uint32_t fastQuiet() const { return partials_ >= fast_.maxPartials ? fast_.cleanQuietMaxMs : fast_.cleanQuietMs; }
  RefreshKind settle();
  RefreshKind full() {
    partials_ = 0;
    dithered_ = false;
    if (mode_ == DisplayMode::Fast) return RefreshKind::FastFull;
    return gray4_ ? RefreshKind::FullGray : RefreshKind::Full1;
  }
  bool gray4_;
  int maxPartials_;
  uint32_t settleMs_;
  DisplayMode mode_ = DisplayMode::Gray;
  FastParams fast_;
  int partials_ = 0;
  bool first_ = true;
  bool dithered_ = false;  // screen currently shows a 1-bit frame in gray mode
  bool restDue_ = false;   // fast mode: the glass shows a fast frame, not yet settled
  uint32_t lastChange_ = 0;
};

}  // namespace ts
