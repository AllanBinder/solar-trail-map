#include "power.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>

#include "buttons.h"
#include "wake_plan.h"
#include "ts_config.h"
#include "pins.h"

namespace power {

namespace {
// Survives deep sleep, cleared by a power-on reset.
RTC_DATA_ATTR bool softOff = false;

void holdGpsOff() {
  if (PIN_GPS_EN < 0) return;
  // Hold the GPS gate in its off state through deep sleep.
  pinMode(PIN_GPS_EN, OUTPUT);
  digitalWrite(PIN_GPS_EN, !GPS_EN_ACTIVE_LEVEL);
  gpio_hold_en((gpio_num_t)PIN_GPS_EN);
  gpio_deep_sleep_hold_en();
}

uint64_t pinBit(int p) { return 1ULL << p; }  // (Arduino's bit() is a 32-bit macro)

// Buttons that read released (high) right now, as a GPIO bit mask.
uint64_t releasedMask() {
  uint64_t m = 0;
  for (int p : Buttons::kPins)
    if (rtc_gpio_get_level((gpio_num_t)p)) m |= pinBit(p);
  return m;
}

void backToGpio(int p) {
  rtc_gpio_deinit((gpio_num_t)p);
  pinMode(p, INPUT_PULLUP);
}

void armRtcPullup(int p) {
  rtc_gpio_init((gpio_num_t)p);
  rtc_gpio_set_direction((gpio_num_t)p, RTC_GPIO_MODE_INPUT_ONLY);
  rtc_gpio_pullup_en((gpio_num_t)p);
  rtc_gpio_pulldown_dis((gpio_num_t)p);
}
}  // namespace

float batteryVolts() {
  if (PIN_BAT_ADC < 0) return 0;
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(PIN_BAT_ADC);
  return (mv / 8) / 1000.0f * TS_BAT_DIVIDER;
}

int batteryPercent(float v) {
  if (v < 2.5f) return -1;  // nothing connected
  static const float volts[] = {3.30f, 3.50f, 3.60f, 3.70f, 3.75f, 3.80f, 3.87f, 3.95f, 4.05f, 4.15f};
  static const int pct[] = {0, 5, 10, 20, 30, 40, 50, 65, 80, 100};
  if (v <= volts[0]) return 0;
  for (int i = 1; i < 10; i++)
    if (v < volts[i]) return pct[i - 1] + (int)((v - volts[i - 1]) / (volts[i] - volts[i - 1]) * (pct[i] - pct[i - 1]));
  return 100;
}

void lightSleep(uint32_t ms) {
#if TS_LIGHT_SLEEP
  if (ms < 20) return;
  // The button edge interrupts (buttons.cpp) are off while the pins are set
  // to level wake-up: a low-level interrupt on a held button would fire
  // without end once awake.
  Buttons::pauseInterrupts();
  for (int p : Buttons::kPins) gpio_wakeup_enable((gpio_num_t)p, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000ULL);
  esp_light_sleep_start();
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
  for (int p : Buttons::kPins) gpio_wakeup_disable((gpio_num_t)p);
  // A button that is down now (the one that woke us) gets a press edge at
  // this moment, so a release before the next sample() is still a tap.
  Buttons::noteWake();
  Buttons::resumeInterrupts();
#else
  (void)ms;
#endif
}

bool deepSleep(bool cancelIfHeld) {
  uint64_t all = 0;
  for (int p : Buttons::kPins) {
    all |= pinBit(p);
    armRtcPullup(p);
  }
  delay(2);
  bool cancel = false;
  const uint64_t mask = ts::idleWakeMask(all, releasedMask(), cancelIfHeld, &cancel);
  if (cancel) {
    for (int p : Buttons::kPins) backToGpio(p);  // the Buttons code reads them as plain GPIOs
    return false;
  }
  softOff = false;
  // Keep the RTC peripherals powered so the pull-ups hold during sleep.
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  holdGpsOff();
  esp_deep_sleep_start();
  for (;;) {
  }
}

void powerOff(int powerA, int powerB, int recoveryA, int recoveryB, bool waitForRelease) {
  softOff = true;
  // Every button keeps its pull-up so none floats; only the two pairs wake.
  for (int p : Buttons::kPins) armRtcPullup(p);
  delay(2);
  const uint64_t pair = pinBit(powerA) | pinBit(powerB);
  if (waitForRelease) {
    // Just turned off with LEFT + B: give the person up to 10 s to let go.
    const uint32_t t0 = millis();
    while (!(releasedMask() & pair) && millis() - t0 < 10000) {
      esp_task_wdt_reset();
      delay(20);
    }
  }
  // Released buttons of both pairs wake it. Both power buttons still down
  // (stuck in a bag): also sleep on a short timer and sample once on waking,
  // without waiting awake, so a stuck pair costs a few ms per period.
  const ts::OffWakePlan plan = ts::offWakePlan(pair, pinBit(recoveryA) | pinBit(recoveryB), releasedMask());
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  if (plan.mask) esp_sleep_enable_ext1_wakeup(plan.mask, ESP_EXT1_WAKEUP_ANY_LOW);
  if (plan.timer) esp_sleep_enable_timer_wakeup((uint64_t)TS_POWER_RECHECK_S * 1000000ULL);
  holdGpsOff();
  esp_deep_sleep_start();
  for (;;) {
  }
}

namespace {
void plainInput(int p) {
  // After a deep sleep wake the pins are still RTC GPIOs: hand them back.
  if (rtc_gpio_is_valid_gpio((gpio_num_t)p)) rtc_gpio_deinit((gpio_num_t)p);
  pinMode(p, INPUT_PULLUP);
}
bool down(int p) { return digitalRead(p) == LOW; }

// Recovery pair check for a normal start. Costs nothing unless one of the
// pair is down right now.
bool recoveryHeld(int a, int b, uint32_t holdMs, uint32_t graceMs) {
  if (!down(a) && !down(b)) return false;
  const uint32_t t0 = millis();
  uint32_t bothSince = 0;
  bool seenBoth = false;
  for (;;) {
    const uint32_t now = millis();
    if (down(a) && down(b)) {
      if (!seenBoth) {
        seenBoth = true;
        bothSince = now;
      }
      if (now - bothSince >= holdMs) return true;
    } else if (seenBoth || now - t0 >= graceMs) {
      return false;
    }
    esp_task_wdt_reset();
    delay(5);
  }
}
}  // namespace

BootAction resumeOrStayOff(int powerA, int powerB, int recoveryA, int recoveryB, uint32_t holdMs,
                           uint32_t recoveryHoldMs, uint32_t graceMs, uint32_t recoveryGraceMs) {
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  const bool ext1 = cause == ESP_SLEEP_WAKEUP_EXT1;
  // Timer wake while off (the power pair was stuck): sample once, no waiting.
  if (cause == ESP_SLEEP_WAKEUP_TIMER && softOff) powerOff(powerA, powerB, recoveryA, recoveryB, false);
  if (!ext1) softOff = false;  // power on, reset or watchdog: start normally
  const bool wasOff = ext1 && softOff;
  for (int p : {powerA, powerB, recoveryA, recoveryB}) plainInput(p);
  delay(2);
  if (!wasOff) {
    if (!recoveryHeld(recoveryA, recoveryB, recoveryHoldMs, recoveryGraceMs)) return BootAction::Normal;
    // A button wake out of idle sleep (slate on) is told apart from a cold
    // start: update mode then goes back to sleep if nobody logs in.
    return ext1 ? BootAction::RecoveryFromSleep : BootAction::Recovery;
  }
  // Was off: wait for one of the two pairs to be held long enough.
  const uint32_t t0 = millis();
  uint32_t powerSince = 0, recSince = 0;
  bool seenPair = false;
  for (;;) {
    const uint32_t now = millis();
    const bool pw = down(powerA) && down(powerB);
    const bool rc = down(recoveryA) && down(recoveryB);
    if (pw) {
      if (!powerSince) powerSince = now ? now : 1;
      if (now - powerSince >= holdMs) {
        softOff = false;
        return BootAction::Normal;
      }
    } else {
      powerSince = 0;
    }
    if (rc) {
      if (!recSince) recSince = now ? now : 1;
      if (now - recSince >= recoveryHoldMs) {
        softOff = false;
        return BootAction::RecoveryFromOff;
      }
    } else {
      recSince = 0;
    }
    if (pw || rc) seenPair = true;
    else if (seenPair || now - t0 >= graceMs) powerOff(powerA, powerB, recoveryA, recoveryB);
    esp_task_wdt_reset();  // every exit above is at most graceMs + a hold away
    delay(5);
  }
}

bool wokeByButton() { return esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1; }

}  // namespace power
