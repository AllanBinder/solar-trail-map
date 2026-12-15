// Six active-low buttons. Since 1.3.1 every pin change is caught by a GPIO
// interrupt (edge + time into a small queue, nothing else in the ISR), and
// sample() replays those edges into the state machine before reading the
// pins, so a tap that starts and ends while the loop is busy (rendering,
// decoding tiles, a slow I2C read) is still a press, timed when it happened.
// The state machine (debounce, press on release or on press-down, long press,
// the LEFT + B chord window) is ts::ButtonLogic in
// lib/mapcore/src/button_logic.h, host tested.
//
// Light sleep: power::lightSleep() calls pauseInterrupts() before setting the
// pins to level wake-up and resumeInterrupts() after waking; the press that
// woke the chip is then seen as a low level by the next sample() (no edge was
// recorded for it, so it is neither lost nor counted twice).
#pragma once

#include <stdint.h>

#include "app.h"
#include "button_logic.h"

using ButtonEvent = ts::ButtonEvent;

class Buttons {
 public:
  void begin();
  // Replay latched edges, then sample the pins. Call often while awake.
  void sample(uint32_t now);
  // Pop one queued event.
  bool next(ButtonEvent &ev) { return logic_.next(ev); }
  bool pending() const { return logic_.pending(); }
  bool anyDown() const { return logic_.anyDown(); }
  // Button state at boot (e.g. for a boot-time key combo).
  bool isDown(ts::Button b) const { return logic_.isDown(b); }
  // Two buttons that mean something when held together (the power pair).
  // While both are down neither produces a press.
  void setChord(ts::Button a, ts::Button b) { logic_.setChord(a, b); }
  bool chordDown() const { return logic_.chordDown(); }
  // Report presses on press-down (the map app) instead of on release
  // (update mode keeps release, as in 1.2.0). Clears the queue.
  void setImmediate(bool on) {
    logic_.setImmediate(on);
    logic_.clearQueue();
  }
  // Set by the interrupt on any button edge since the last sample(): lets
  // background work (tile prefetch) stop at once. Points at a volatile flag.
  const volatile bool *edgeFlag() const;
  // Edges latched but not yet replayed.
  bool edgesPending() const;
  // Light sleep reconfigures the pins; see the note at the top.
  static void pauseInterrupts();
  static void resumeInterrupts();
  // Right after a light sleep wake, before resumeInterrupts(): queue a press
  // edge (now) for every button that is down.
  static void noteWake();
  // Edges lost because the queue was full (bounce storms); the pins are
  // re-read then, so state recovers, but a tap could be missed.
  static uint32_t overflows();
  // GPIO numbers, for sleep wake configuration.
  static const int kPins[6];

 private:
  ts::ButtonLogic logic_{TS_DEBOUNCE_MS, TS_LONG_PRESS_MS, TS_CHORD_WINDOW_MS};
};
