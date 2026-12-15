// Trail Slate v1 pin map, ESP32-S3-Zero.
//
// As wired in the first unit after the clean rewire, read off the board by
// the s3zero_diag build on 2026-12-06 (every signal wire is white, so the map
// was measured, not planned). Edit this file and nothing else to re-pin.
//   - buttons are on RTC GPIOs (0-21) so they can wake from deep sleep,
//   - 19/20 are native USB and are never used,
//   - 21 is the S3-Zero's onboard WS2812 LED and is left alone,
//   - 0 (BOOT) and 45/46 (strapping) carry no button; 3 carries the battery divider.
// A pin set to -1 means "not connected" and the firmware skips it.
#pragma once

// ---------------------------------------------------------------- buttons
// Active low, internal pull-ups, momentary to GND. Must stay within RTC GPIO
// 0-21 (deep sleep ext1 wake).
#define PIN_BTN_UP     7   // measured 2026-12-06
#define PIN_BTN_DOWN   5   // measured 2026-12-06
#define PIN_BTN_LEFT   4   // measured 2026-12-06
#define PIN_BTN_RIGHT  2   // measured 2026-12-06 (moved off GPIO 3, which it shared with the battery divider)
#define PIN_BTN_A      6   // measured 2026-12-06
#define PIN_BTN_B      1   // measured 2026-12-06

// ------------------------------------------- e-paper (Waveshare HAT V2, SPI)
#define PIN_EPD_SCK   12   // as wired
#define PIN_EPD_MOSI  11   // as wired
#define PIN_EPD_CS    10   // as wired
#define PIN_EPD_DC     8   // wired 2026-11-29
#define PIN_EPD_RST    9   // wired 2026-11-29
#define PIN_EPD_BUSY  13   // as wired (UC8179 BUSY is LOW while busy)
#define PIN_EPD_PWR   -1   // as wired: optional high-side switch for the HAT, -1 = always on

// ----------------------------------------------------- GPS (ATGM336H, UART)
#define PIN_GPS_RX    43   // edge pin "TX": the GPS wires went on straight, not crossed; swapped here instead of resoldering (diag 2026-12-01): ESP32 receives here (module TX)
#define PIN_GPS_TX    44   // edge pin "RX" (diag 2026-12-01): ESP32 transmits here (module RX)
#define PIN_GPS_EN    18   // S8550 PNP high-side switch, 1 k into the base, 100 k base to 3V3 (2026-12-01): power gate control, -1 = GPS always powered
#define GPS_EN_ACTIVE_LEVEL 0  // PNP high side, LOW = GPS on. Was: 1 if HIGH turns the GPS on (N-FET low side or enable pin), 0 for a P-FET high side

// ------------------------------------------------- compass (MMC5983MA, I2C)
#define PIN_I2C_SDA   17   // wired 2026-12-01 (two underside pads lifted off the board; which numbers is unclear, see the diag scan)
#define PIN_I2C_SCL   14   // found by the s3zero_diag scan 2026-12-01 (first read as pad 16)

// ---------------------------------------------------------------- battery
// ADC1 pin (GPIO 1-10 on the S3) through a high-impedance divider.
#define PIN_BAT_ADC    3   // measured 2026-12-06: about 1.925 V at the pin for a 3.85 V pack
