// Guess whether the pack is being charged, from the pack voltage alone.
//
// The slate has no pin that says "a charger is connected": the charger board
// is inside the case and only its lights know. What the firmware can see is
// the pack voltage, read about once a minute. Plugging a charger in lifts it
// at once (charge current through the pack's own resistance), and unplugging
// drops it again. So:
//   - not charging -> charging: the reading stands kRise above both of the
//     two readings before it (the step), or above all of the oldest three of
//     a full history (a slower climb over about ten minutes);
//   - charging -> not charging: the reading falls kDrop below the highest
//     reading seen since charging began (unplugged, or the charger finished
//     and the pack relaxed).
// It is a guess. A weak charge (dim sun) may never make a step big enough,
// and the mark lags by up to one reading.
#pragma once

#include <stdint.h>

namespace ts {

class ChargeTrend {
 public:
  static constexpr float kRise = 0.035f;  // volts
  static constexpr float kDrop = 0.035f;
  static constexpr int kHist = 10;

  // One reading. Below 2.5 V means "nothing connected" and forgets everything.
  void add(float v) {
    if (v < 2.5f) {
      n_ = 0;
      charging_ = false;
      return;
    }
    if (charging_) {
      if (v > peak_) peak_ = v;
      if (peak_ - v >= kDrop) {
        charging_ = false;
        n_ = 0;  // start over: the readings from the charge are no baseline
      }
    } else if (n_ >= 2) {
      const float a = hist_[n_ - 1], b = hist_[n_ - 2];
      bool up = v - (a > b ? a : b) >= kRise;
      if (!up && n_ == kHist) {
        float m = hist_[0];
        for (int i = 1; i < 3; i++)
          if (hist_[i] > m) m = hist_[i];
        up = v - m >= kRise;
      }
      if (up) {
        charging_ = true;
        peak_ = v;
      }
    }
    if (n_ == kHist) {
      for (int i = 1; i < kHist; i++) hist_[i - 1] = hist_[i];
      n_--;
    }
    hist_[n_++] = v;
  }

  // Carry the state across a deep sleep: the last reading before it and
  // whether the pack was charging then. The next add() is compared to it.
  void restore(float lastV, bool wasCharging) {
    n_ = 0;
    charging_ = false;
    if (lastV < 2.5f) return;
    hist_[0] = hist_[1] = lastV;
    n_ = 2;
    charging_ = wasCharging;
    peak_ = lastV;
  }

  bool charging() const { return charging_; }

 private:
  float hist_[kHist] = {0};
  int n_ = 0;
  float peak_ = 0;
  bool charging_ = false;
};

}  // namespace ts
