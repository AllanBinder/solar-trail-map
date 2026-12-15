#include "button_logic.h"

namespace ts {

void ButtonLogic::begin(const bool down[kCount], uint32_t now) {
  for (int i = 0; i < kCount; i++) {
    State &s = st_[i];
    s.raw = s.stable = down[i];
    s.changedAt = s.downAt = s.upAt = now;
    // A button held at start (e.g. the one that woke the slate) must not
    // fire: treat it as already handled.
    s.reported = s.longDone = down[i];
  }
  head_ = tail_ = 0;
}

void ButtonLogic::push(Button b, Press p, uint32_t at) {
  uint8_t n = (uint8_t)((head_ + 1) % 8);
  if (n == tail_) return;  // full: drop
  q_[head_] = {b, p, at};
  head_ = n;
}

void ButtonLogic::edge(int i, bool down, uint32_t t) {
  if (i < 0 || i >= kCount) return;
  bool lv[kCount];
  for (int k = 0; k < kCount; k++) lv[k] = st_[k].raw;
  sample(lv, t);  // advance to t with the levels before this edge
  lv[i] = down;
  sample(lv, t);
}

bool ButtonLogic::next(ButtonEvent &ev) {
  if (head_ == tail_) return false;
  ev = q_[tail_];
  tail_ = (uint8_t)((tail_ + 1) % 8);
  return true;
}

bool ButtonLogic::anyDown() const {
  for (int i = 0; i < kCount; i++)
    if (st_[i].raw || st_[i].stable) return true;
  return false;
}

void ButtonLogic::sample(const bool down[kCount], uint32_t now) {
  for (int i = 0; i < kCount; i++) {
    State &s = st_[i];
    if (down[i] != s.raw) {
      s.raw = down[i];
      s.changedAt = now;
    }
    if (!s.stable && s.raw) {
      // Press: immediate mode takes the first low reading (but not within the
      // debounce time of the last release: that is bounce); release mode
      // waits for the level to be stable.
      const bool go = immediate_ ? (now - s.upAt >= debounce_) : (now - s.changedAt >= debounce_);
      if (go) {
        s.stable = true;
        s.downAt = now;
        s.reported = false;
        s.longDone = false;
      }
    } else if (s.stable && !s.raw && now - s.changedAt >= debounce_) {
      s.stable = false;
      s.upAt = now;
      if (!s.reported) push((Button)i, Press::Short, s.downAt);  // release mode, or a chord button let go early
      s.reported = true;
      s.longDone = true;
    }
  }
  // Chord held: neither button reports anything for this press.
  if (chordDown()) {
    st_[chordA_].reported = st_[chordA_].longDone = true;
    st_[chordB_].reported = st_[chordB_].longDone = true;
  }
  for (int i = 0; i < kCount; i++) {
    State &s = st_[i];
    if (!s.stable) continue;
    if (immediate_ && !s.reported) {
      if (!isChordButton(i) || now - s.downAt >= window_) {
        push((Button)i, Press::Short, s.downAt);
        s.reported = true;
      }
    }
    if (!s.longDone && now - s.downAt >= long_) {
      s.longDone = true;
      // Release mode: the long press replaces the short one.
      if (!immediate_) s.reported = true;
      push((Button)i, Press::Long, s.downAt + long_);
    }
  }
}

}  // namespace ts
