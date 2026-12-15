#include "buttons.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_timer.h>
#include <soc/gpio_struct.h>

#include "ts_config.h"
#include "pins.h"

const int Buttons::kPins[6] = {PIN_BTN_UP, PIN_BTN_DOWN, PIN_BTN_LEFT, PIN_BTN_RIGHT, PIN_BTN_A, PIN_BTN_B};

namespace {

// Single producer (the ISR), single consumer (sample()). 64 entries is about
// 30 bouncy presses.
struct Edge {
  uint8_t button;
  uint8_t down;
  uint32_t t;
};
constexpr int kQ = 64;
Edge gQ[kQ];
volatile uint32_t gHead = 0, gTail = 0, gOverflow = 0;
volatile bool gEdge = false;
portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;
bool gAttached = false;
// Pin numbers in RAM for the ISR (kPins is const data that may sit in flash).
DRAM_ATTR int gPins[6];

// Buttons are on GPIO 0..21 (pins.h, RTC capable), so GPIO.in holds them.
inline bool pinLow(int pin) { return ((GPIO.in >> pin) & 1u) == 0; }

void IRAM_ATTR onEdge(void *arg) {
  const int i = (int)(intptr_t)arg;
  const uint32_t t = (uint32_t)(esp_timer_get_time() / 1000);
  const bool down = pinLow(gPins[i]);
  portENTER_CRITICAL_ISR(&gMux);
  const uint32_t n = (gHead + 1) % kQ;
  if (n == gTail) {
    gOverflow = gOverflow + 1;
  } else {
    gQ[gHead] = {(uint8_t)i, (uint8_t)down, t};
    gHead = n;
  }
  gEdge = true;
  portEXIT_CRITICAL_ISR(&gMux);
}

}  // namespace

void Buttons::begin() {
  for (int i = 0; i < 6; i++) {
    // After a deep sleep wake the pins are still in RTC mode; hand them back
    // to the digital GPIO matrix first.
    if (rtc_gpio_is_valid_gpio((gpio_num_t)kPins[i])) rtc_gpio_deinit((gpio_num_t)kPins[i]);
    pinMode(kPins[i], INPUT_PULLUP);
  }
  delay(2);
  bool down[6];
  for (int i = 0; i < 6; i++) down[i] = digitalRead(kPins[i]) == LOW;
  logic_.begin(down, millis());
  portENTER_CRITICAL(&gMux);
  gHead = gTail = 0;
  gEdge = false;
  portEXIT_CRITICAL(&gMux);
  for (int i = 0; i < 6; i++) gPins[i] = kPins[i];
  if (!gAttached) {
    for (int i = 0; i < 6; i++) attachInterruptArg(kPins[i], onEdge, (void *)(intptr_t)i, CHANGE);
    gAttached = true;
  }
}

void Buttons::sample(uint32_t now) {
  // Replay the latched edges in order, each at its own time.
  for (;;) {
    Edge e;
    portENTER_CRITICAL(&gMux);
    const bool have = gTail != gHead;
    if (have) {
      e = gQ[gTail];
      gTail = (gTail + 1) % kQ;
    } else {
      gEdge = false;
    }
    portEXIT_CRITICAL(&gMux);
    if (!have) break;
    // An edge stamped after `now` (the ISR ran after the caller read the
    // clock) is replayed at `now`.
    logic_.edge(e.button, e.down != 0, (int32_t)(e.t - now) > 0 ? now : e.t);
  }
  bool down[6];
  for (int i = 0; i < 6; i++) down[i] = digitalRead(kPins[i]) == LOW;
  logic_.sample(down, now);
}

const volatile bool *Buttons::edgeFlag() const { return &gEdge; }

bool Buttons::edgesPending() const { return gTail != gHead; }

uint32_t Buttons::overflows() { return gOverflow; }

void Buttons::pauseInterrupts() {
  for (int p : kPins) gpio_intr_disable((gpio_num_t)p);
}

void Buttons::noteWake() {
  const uint32_t t = millis();
  for (int i = 0; i < 6; i++) {
    if (!pinLow(kPins[i])) continue;
    portENTER_CRITICAL(&gMux);
    const uint32_t n = (gHead + 1) % kQ;
    if (n != gTail) {
      gQ[gHead] = {(uint8_t)i, 1, t};
      gHead = n;
    }
    gEdge = true;
    portEXIT_CRITICAL(&gMux);
  }
}

void Buttons::resumeInterrupts() {
  for (int p : kPins) {
    gpio_set_intr_type((gpio_num_t)p, GPIO_INTR_ANYEDGE);
    gpio_intr_enable((gpio_num_t)p);
  }
}
