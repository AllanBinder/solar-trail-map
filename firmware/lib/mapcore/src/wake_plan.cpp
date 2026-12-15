#include "wake_plan.h"

namespace ts {

uint64_t idleWakeMask(uint64_t all, uint64_t released, bool cancelIfHeld, bool *cancel) {
  const uint64_t held = all & ~released;
  if (cancel) *cancel = false;
  if (held && cancelIfHeld) {
    if (cancel) *cancel = true;
    return 0;
  }
  const uint64_t m = all & released;
  return m ? m : all;  // never sleep with no way to wake
}

OffWakePlan offWakePlan(uint64_t powerPair, uint64_t recoveryPair, uint64_t released) {
  OffWakePlan p;
  const uint64_t pw = powerPair & released;
  p.timer = pw == 0;  // both power buttons down: look again later
  p.mask = pw | (recoveryPair & released);
  if (!p.mask) p.timer = true;
  return p;
}

}  // namespace ts
