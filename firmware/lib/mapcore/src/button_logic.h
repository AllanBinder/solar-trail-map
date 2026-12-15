// Button state machine for the six buttons (1.3.0), hardware independent so
// it can be host tested; src/buttons.cpp feeds it the pin levels.
//
// Two modes:
//   release mode (update mode, and the 1.2.0 behaviour): a press is reported
//     when the button is let go (Short), or once while held 0.7 s (Long, and
//     then no Short). Presses need the pin stable for the debounce time.
//   immediate mode (the map app): a press is reported as soon as the button
//     goes down (Short, leading-edge debounce: the first low reading counts,
//     bounces after it are ignored), and Long follows if it is still held
//     after 0.7 s. The two chord buttons (LEFT + B, the power pair) wait
//     chordWindowMs before reporting: if the other one goes down in that
//     window it is the chord and neither reports anything. Released earlier,
//     the press is reported at release.
// In both modes, while the chord is held neither chord button reports.
#pragma once

#include <stdint.h>

namespace ts {

enum class Button : uint8_t { Up, Down, Left, Right, A, B };
enum class Press : uint8_t { Short, Long };

struct ButtonEvent {
  Button button;
  Press press;
  uint32_t at = 0;  // ms when it happened (press-down or release edge time, not when it was read)
};

class ButtonLogic {
 public:
  static constexpr int kCount = 6;
  ButtonLogic(uint32_t debounceMs, uint32_t longMs, uint32_t chordWindowMs)
      : debounce_(debounceMs), long_(longMs), window_(chordWindowMs) {}
  // Initial levels (a button held at start never reports a press).
  void begin(const bool down[kCount], uint32_t now);
  // Feed the current levels (true = pressed); call every few ms while awake.
  void sample(const bool down[kCount], uint32_t now);
  // One recorded pin change (1.3.1: from the GPIO interrupt, with its own
  // time), replayed in order before the next sample(): first time advances to
  // t with the old levels (so holds and the chord window are judged at t),
  // then button i takes its new level. A tap that began and ended while the
  // loop was busy is therefore still a press, timed when it happened.
  void edge(int i, bool down, uint32_t t);
  // Current levels as the logic knows them (after edges).
  bool level(int i) const { return st_[i].raw; }
  bool next(ButtonEvent &ev);
  bool pending() const { return head_ != tail_; }
  void clearQueue() { head_ = tail_ = 0; }
  bool anyDown() const;
  bool isDown(Button b) const { return st_[(int)b].stable; }
  void setChord(Button a, Button b) {
    chordA_ = (int)a;
    chordB_ = (int)b;
  }
  bool chordDown() const { return chordA_ >= 0 && st_[chordA_].stable && st_[chordB_].stable; }
  void setImmediate(bool on) { immediate_ = on; }
  bool immediate() const { return immediate_; }

 private:
  struct State {
    bool raw = false, stable = false;
    bool reported = false;  // the press (Short) was reported or swallowed
    bool longDone = false;  // Long reported or not wanted any more
    uint32_t changedAt = 0, downAt = 0, upAt = 0;
  };
  void push(Button b, Press p, uint32_t at);
  bool isChordButton(int i) const { return i == chordA_ || i == chordB_; }
  int partner(int i) const { return i == chordA_ ? chordB_ : chordA_; }
  uint32_t debounce_, long_, window_;
  bool immediate_ = false;
  State st_[kCount];
  ButtonEvent q_[8];
  uint8_t head_ = 0, tail_ = 0;
  int chordA_ = -1, chordB_ = -1;
};

// Frame coalescing for the device loop (1.3.0): button changes since the
// last frame are merged into one pending change; a frame that was rendered
// while new presses arrived is dropped (it is already out of date) and drawn
// again with them, at most kMaxSkips times in a row so a stream of presses
// cannot keep the screen from updating.
template <typename Kind>
struct FrameGate {
  static constexpr int kMaxSkips = 2;
  Kind pending{};
  int skipped = 0;
  void add(Kind k) {
    if ((uint8_t)k > (uint8_t)pending) pending = k;
  }
  bool any() const { return (uint8_t)pending != 0; }
  // After rendering: true = drop this frame (new input is waiting).
  bool dropStale(bool inputWaiting) {
    if (inputWaiting && skipped < kMaxSkips) {
      skipped++;
      return true;
    }
    return false;
  }
  Kind take() {
    Kind k = pending;
    pending = Kind{};
    skipped = 0;
    return k;
  }
};

}  // namespace ts
