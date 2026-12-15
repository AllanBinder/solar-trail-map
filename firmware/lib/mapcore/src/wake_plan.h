// Which buttons may wake the slate from deep sleep, decided from bit masks of
// GPIO numbers so the rules are host tested (src/power.cpp applies them).
#pragma once

#include <stdint.h>

namespace ts {

// Idle deep sleep (slate on). released: buttons up right now.
//  - cancelIfHeld (normal idle sleep): any button down means "stay awake"
//    (a press during the "Asleep" redraw must not leave that button unarmed);
//    returns 0 and sets *cancel.
//  - otherwise (update mode giving up on a squeeze in a bag): sleep with only
//    the released buttons armed, or with all of them if every one is down.
uint64_t idleWakeMask(uint64_t all, uint64_t released, bool cancelIfHeld, bool *cancel);

// Soft "off": the released buttons of the power pair and the recovery pair
// wake it. If both power buttons are down (stuck), or nothing is left to arm,
// timer is set: sleep on a timer and sample again then.
struct OffWakePlan {
  uint64_t mask = 0;
  bool timer = false;
};
OffWakePlan offWakePlan(uint64_t powerPair, uint64_t recoveryPair, uint64_t released);

}  // namespace ts
