// Battery reading and the two sleep levels.
#pragma once

#include <stdint.h>

namespace power {
// Battery voltage through the divider on PIN_BAT_ADC (0 if not connected).
float batteryVolts();
// Rough LiPo state of charge from the resting voltage, -1 if unknown.
int batteryPercent(float v);
// Light sleep for up to ms, woken early by any button (they must all be
// released before calling). Returns immediately if TS_LIGHT_SLEEP is 0.
void lightSleep(uint32_t ms);
// Deep sleep until a button goes low (the chip reboots on wake). GPS gate and
// pull-ups are held through sleep. If a button is down right now:
//  - cancelIfHeld: does not sleep, returns false (the caller stays awake and
//    its idle timer starts again), so a press during the "Asleep" redraw can
//    never leave that button unable to wake the slate;
//  - otherwise (update mode giving up on a squeeze in a bag): sleeps with the
//    held buttons left out of the wake mask, unless all six are down.
// Returns only when cancelled.
bool deepSleep(bool cancelIfHeld);
// True if this boot is a wake from deepSleep() by a button.
bool wokeByButton();
// Soft off: deep sleep that only the power pair (to turn on) or the recovery
// pair (to start in update mode) can wake; all four are GPIO numbers. Does
// not return. A button already held down when this is called (stuck in a
// bag) is left out of the wake mask, so the chip does not wake in a loop. If
// both power buttons stay down, it sleeps with a TS_POWER_RECHECK_S timer as
// well and samples them once on each timer wake (a few ms awake, never trips
// the watchdog, still turns off, and a released button is armed at once).
// waitForRelease: give the person up to 10 s to let go of LEFT + B first
// (false on a timer re-check while off: sample once and sleep again).
[[noreturn]] void powerOff(int powerA, int powerB, int recoveryA, int recoveryB, bool waitForRelease = true);

enum class BootAction : uint8_t { Normal, Recovery, RecoveryFromOff, RecoveryFromSleep };
// Call first thing in setup() (after arming the loop watchdog; every wait in
// here is short and feeds it), before anything else touches the hardware.
//  - Slate was "off": only the power pair held for holdMs (Normal) or the
//    recovery pair held for recoveryHoldMs (RecoveryFromOff) gets past here; the
//    second button of a pair may arrive up to graceMs after the first.
//    Anything else goes straight back to off and does not return.
//  - Any other start: returns Recovery (power on, reset, watchdog) or
//    RecoveryFromSleep (button wake from idle sleep) if the recovery pair is
//    held for recoveryHoldMs (the second may arrive up to recoveryGraceMs
//    after the first), else Normal at once.
BootAction resumeOrStayOff(int powerA, int powerB, int recoveryA, int recoveryB, uint32_t holdMs,
                           uint32_t recoveryHoldMs, uint32_t graceMs, uint32_t recoveryGraceMs);
}  // namespace power
