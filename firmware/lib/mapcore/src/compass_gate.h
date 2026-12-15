// When to read the compass (1.3.1). A failing or missing magnetometer must
// cost almost nothing: after a failed read the next try waits 2 s, after
// further failures 10 s, and a good read goes back to the normal period. The
// device also never reads it while a press or a frame is waiting.
#pragma once

#include <stdint.h>

namespace ts {

class CompassGate {
 public:
  static constexpr uint32_t kRetryFirstMs = 2000;
  static constexpr uint32_t kRetryLaterMs = 10000;
  // Due for a read at `now` with the normal period (1 s; 100 ms while calibrating)?
  bool due(uint32_t now, uint32_t periodMs) const {
    const uint32_t wait = failures_ == 0 ? periodMs : failures_ == 1 ? kRetryFirstMs : kRetryLaterMs;
    return !started_ || now - last_ >= wait;
  }
  void report(bool ok, uint32_t now) {
    started_ = true;
    last_ = now;
    if (ok) failures_ = 0;
    else if (failures_ < 255) failures_++;
  }
  // False once a read has failed and no read has worked since.
  bool answering() const { return failures_ == 0; }
  int failures() const { return failures_; }

 private:
  bool started_ = false;
  uint32_t last_ = 0;
  uint8_t failures_ = 0;
};

}  // namespace ts
