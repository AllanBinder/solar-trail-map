// Trail Slate v1 compile-time configuration. All tunables live here; the map
// core (lib/mapcore) and the host renderer include this file too, so keep it
// free of Arduino headers.
#pragma once

#include <stdint.h>

// ---------------------------------------------------------------- display
#define TS_SCREEN_W 800
#define TS_SCREEN_H 480

// Two display modes since 1.2.0 (2026-12-08), picked at runtime in the menu
// ("Display: Fast B&W" / "Display: Gray", saved in NVS):
//   Fast B&W: every change is a fast partial refresh (the panel's OTP "fast
//     partial" waveform, about 0.45 s on the glass GxEPD2 measured) of the
//     1-bit map conversion (lib/mapcore/src/dither.h mapTo1bpp). After a run
//     quiet spell, one full-strength refresh (the stock full waveform, about
//     4.2 s) sets the ink firmly and clears ghosting; see TS_FAST_* below.
//   Gray: the 1.1.0 behaviour. Full refreshes in native 4-gray (custom UC8179
//     4-gray waveform, see src/epd_display.cpp, about 4 s or more); pans are
//     GxEPD2's 1-bit register-LUT partials (about 1.6 s); the screen settles
//     back to 4-gray after TS_GRAY_SETTLE_MS without input.
// TS_DISPLAY_GRAY4 = 1: both modes, menu switch. 0 (env s3zero_mono): Fast B&W
// only, the menu item just says so.
#ifndef TS_DISPLAY_GRAY4
#define TS_DISPLAY_GRAY4 1
#endif
// Mode used when NVS holds none (first boot of 1.2.0): 1 = Fast B&W.
#define TS_DISPLAY_DEFAULT_FAST 1

// Fast B&W: once input has been quiet this long after any fast frame, redraw
// once at full strength (stock full waveform, about 4.2 s by GxEPD2's figure).
// Since 1.3.3; before that it was a fast full (1.55 s) and only after at least
// four partials, and the black faded in patches while the panel rested (bench
// log B056 to B060). Runs only when no button is down or queued; a press that
// lands on it waits for it. The panel is asleep afterwards.
#define TS_FAST_CLEAN_QUIET_MS 14000
// After this many partials without a settle, the settle is due after only
// TS_FAST_CLEAN_QUIET_MAX_MS of quiet. No change ever waits for a full.
#define TS_FAST_MAX_PARTIALS 40
#define TS_FAST_CLEAN_QUIET_MAX_MS 4000
// Fast B&W: the panel stays powered and out of deep sleep this long after a
// frame, so the next press skips the wake (150 ms measured) and re-sending the
// old frame. The CPU also stays out of light sleep meanwhile: roughly 25 to 40
// mA for the ESP32-S3 at 240 MHz (ESP32-S3 datasheet range for an idle CPU,
// not measured here) plus the panel's DC/DC (no figure found for the UC8179
// standby with power on; GxEPD2 leaves it on by default). 15 s per burst of
// presses is about 0.15 mAh, so 200 bursts a day cost about 30 mAh.
#define TS_EPD_FAST_AWAKE_MS 15000
// SPI clock for Fast B&W frames. 10 MHz: well under the UC8179 serial write
// limit as I read its datasheet timing (write cycle around 50 ns, i.e. about
// 20 MHz; recollection, not rechecked) and the clock other GxEPD2 users run
// this panel at; GxEPD2's own default is 4 MHz. UNVERIFIED on this wiring: if
// Fast B&W frames come out as noise, switch to Gray (Menu: long B, UP four
// times, A) which stays at TS_EPD_SPI_HZ, and lower this.
#define TS_EPD_SPI_FAST_HZ 10000000
// Tile prefetch runs in the busy callback only during the first part of a
// fast waveform (426 ms), so a tile decode never delays the end of a frame.
#define TS_PREFETCH_DURING_WAVE_MS 300

// Gray mode: full refresh after this many partials (clears ghosting).
#define TS_PARTIALS_BEFORE_FULL 6
// In 4-gray mode: after a pan, re-draw in 4-gray once input has been quiet this
// long. 0 disables the settle (stays dithered until the next zoom or N partials).
#define TS_GRAY_SETTLE_MS 4000
// SPI clock for the panel. 4 MHz is GxEPD2's conservative default.
#define TS_EPD_SPI_HZ 4000000
// Reset pulse; 2 ms suits Waveshare HATs with the "clever" reset circuit.
#define TS_EPD_RESET_MS 2

// ------------------------------------------------------------ map / cache
#define TS_TILE_SIZE 256
#define TS_TILE_BYTES 16384  // 256 * 256 * 2 bpp / 8
// Decoded tile cache entries. A screen needs at most 5 x 3 = 15 tiles; 52
// (832 KB of the 2 MB PSRAM) leaves room for the tiles prefetched around the
// view while the panel refreshes (1.3.0, see MapApp::prefetchStep).
#define TS_TILE_CACHE_ENTRIES 52
// Load the pack index into RAM when it is at most this many bytes (16 bytes per
// tile); bigger indexes are binary searched straight from the file.
#define TS_INDEX_RAM_LIMIT (128 * 1024)

#define TS_MAPS_DIR "/maps"
#define TS_TRAILS_DIR "/trails"
#define TS_MAX_PACKS 8
#define TS_MAX_TRAIL_POINTS 60000  // across all files, 8 bytes each in PSRAM
#define TS_MAX_WAYPOINTS 200
#define TS_WAYPOINT_NAME_LEN 24

// Overlay styling (pixels).
#define TS_TRAIL_RADIUS 1        // black core: 2 * r + 1 = 3 px wide
#define TS_TRAIL_HALO 2          // white halo beyond the core
#define TS_STATUS_STRIP_H 26

// Waypoint labels (2026-12-08, lib/mapcore/src/label_layout.*). Font is
// kFontLabel (DejaVu Sans Bold, cap height 9 px; was FreeSans Bold 9 pt, 13 px).
#define TS_LABEL_HALO 1          // Gray mode: white halo around each glyph (was 2)
#define TS_LABEL_BACKING_PAD 2   // Fast B&W: solid white box around the text, this much padding
#define TS_LABEL_GAP 2           // labels keep this far from each other and from markers
#define TS_LABEL_OFFSET 11       // marker centre to label edge
// Zoom thresholds: below TS_LABEL_NORMAL_FROM_Z only major waypoints (peaks,
// lakes, villages) are labelled; below TS_LABEL_ALL_FROM_Z minor ones (camp
// sites, parking, ...) are not. Unlabelled waypoints get a small dot.
#define TS_LABEL_NORMAL_FROM_Z 13
#define TS_LABEL_ALL_FROM_Z 14

// Attribution shown on the status screen. OSM-derived packs require it.
#define TS_ATTRIBUTION "Map data (c) OpenStreetMap contributors"

// ---------------------------------------------------------------- buttons
#define TS_DEBOUNCE_MS 30
#define TS_LONG_PRESS_MS 700
// Map app (1.3.0): presses act when the button goes down. LEFT and B (the
// power pair) wait this long first, so pressing both for "off" does not pan
// or zoom; a lone LEFT or B therefore acts this much later than the others.
#define TS_CHORD_WINDOW_MS 90
// A press the loop picked up this long after it happened is logged ("late
// press: N ms, busy in X"); with the edge interrupts (1.3.1) it is never lost.
#define TS_LATE_PRESS_LOG_MS 300

// ------------------------------------------------------------------ power
// Light sleep between inputs. Turn off while debugging over USB: the native
// USB CDC port drops out during light sleep.
#ifndef TS_LIGHT_SLEEP
#define TS_LIGHT_SLEEP 1
#endif
// Deep sleep after this long with no button press (and no GPS tracking).
#define TS_DEEP_SLEEP_IDLE_MS (5UL * 60UL * 1000UL)
// Soft power switch: hold these two buttons this long to turn the slate off,
// and again to turn it on. There is no hard switch on v1 (sealed case).
#define TS_POWER_BTN_1 ts::Button::Left
#define TS_POWER_BTN_2 ts::Button::B
#define TS_POWER_HOLD_MS 2000
// On a wake from "off", how long to wait for the second button of the pair
// (power pair or recovery pair) before giving up and going back to sleep.
#define TS_POWER_WAKE_GRACE_MS 1000
// While "off" with LEFT + B stuck down: sleep this long between quick checks
// (also the longest a LEFT + B press can go unseen after they come unstuck).
#define TS_POWER_RECHECK_S 20
// Loop watchdog: a hung loop resets the chip after this many seconds. Must be
// well above the slowest single frame (render + 4-gray refresh).
#define TS_WATCHDOG_S 30
// Save the view to NVS after it has been stable this long (flash wear).
#define TS_SAVE_VIEW_DELAY_MS 20000
// Bench testing: 1 = ignore the saved view on a cold boot (power on or reset)
// and start at the pack's default view. A button wake from deep sleep still
// restores the view. Set from platformio.ini; remove the flag for real use.
#ifndef TS_RESET_VIEW_ON_BOOT
#define TS_RESET_VIEW_ON_BOOT 0
#endif

// ---------------------------------------------------------------- firmware
// The one version string. Shown on the Status screen, the update-mode screen
// and the update web page. Bump it for every build you put on the device so a
// WiFi update can be confirmed. Can be overridden from the build flags.
#ifndef TS_FW_VERSION
#define TS_FW_VERSION "1.3.3"
#endif

// ------------------------------------------------- update over WiFi (OTA)
// See README.md "Update over WiFi". WiFi is off except in update mode.
// Update mode ends after this long without any HTTP request.
#define TS_UPDATE_IDLE_MS (10UL * 60UL * 1000UL)
// Entered from "off" with the recovery buttons and nobody logged in yet:
// give up after this long and go back to off.
#define TS_UPDATE_FROM_OFF_IDLE_MS (3UL * 60UL * 1000UL)
// A show() taking longer than this means the e-paper BUSY line is not
// answering; update mode then stops drawing (WiFi keeps working).
#define TS_UPDATE_DISPLAY_DEAD_MS 15000
// A new firmware boots "on trial" straight into update mode and must be
// confirmed within this long, or it is rolled back. Confirming needs UP + DOWN
// held for TS_RECOVERY_HOLD_MS on the trial screen first (proves the buttons
// work), then the Keep button / confirm request with the password.
#define TS_UPDATE_TRIAL_MS (10UL * 60UL * 1000UL)
// Joining a saved WiFi network (up to 5 are saved, see README "Networks and
// login"): scan, then try the saved networks the scan saw, strongest first (or
// all of them in saved order if it saw none). All of that, scan included, ends
// after TS_UPDATE_JOIN_MS; then only the hotspot is used.
#define TS_UPDATE_JOIN_MS 15000
// The scan is cut short after this long (it normally takes about 2 s).
#define TS_UPDATE_SCAN_MS 5000
// Active scan time per channel (ms), passed to WiFi.scanNetworks.
#define TS_UPDATE_SCAN_CHAN_MS 150
// Each join attempt gets an even share of what is left, but at least this.
#define TS_UPDATE_JOIN_MIN_MS 5000
// mDNS host name when joined to a network (http://trail-slate.local).
#define TS_UPDATE_MDNS_NAME "trail-slate"
// WiFi transmit power in update mode (an Arduino wifi_power_t name, only
// expanded in src/update_mode.cpp). 15 dBm is plenty across a room and keeps
// current peaks through the boost converter lower than the 19.5 dBm default.
#define TS_UPDATE_TX_POWER WIFI_POWER_15dBm
// User name for the web page and curl (the password is the device password,
// one 8-letter word since 1.3.2, see src/device_id.h).
#define TS_UPDATE_USER "slate"
// E-paper is slow: progress redraws at most this often, and only after this
// many percent of change. Status changes (start, done, error) draw at once.
#define TS_UPDATE_PROGRESS_REDRAW_MS 10000
#define TS_UPDATE_PROGRESS_STEP_PCT 10
// Socket read timeout while an upload body streams in (seconds).
#define TS_UPDATE_BODY_TIMEOUT_S 5
// Kept free on LittleFS on top of the file itself (metadata and block slack).
#define TS_UPDATE_FS_RESERVE (12UL * 1024UL)
// Most trail files the app loads from /trails (and the upload limit).
#define TS_MAX_TRAIL_FILES 16
// Recovery: hold these two together while the slate starts (power on, reset,
// watchdog reset, wake from sleep or from "off") to go straight to update
// mode before any map, trail, GPS or compass code runs.
#define TS_RECOVERY_BTN_1 ts::Button::Up
#define TS_RECOVERY_BTN_2 ts::Button::Down
#define TS_RECOVERY_HOLD_MS 2000
// On a cold boot or an ordinary wake, how long to wait for the second button
// of the recovery pair when only one is down (keeps a normal Up or Down wake
// fast).
#define TS_RECOVERY_GRACE_MS 300
// Test builds only (env s3zero_rollback_test*): 1 = crash, 2 = hang until the
// watchdog fires, only while the firmware is booting on trial. Proves rollback.
#ifndef TS_TEST_FAULT
#define TS_TEST_FAULT 0
#endif

// -------------------------------------------------------------------- GPS
#define TS_GPS_BAUD 9600
// Give up a "centre on GPS" request after this long without a fix.
#define TS_GPS_FIX_TIMEOUT_MS (3UL * 60UL * 1000UL)
// A fix older than this is drawn hollow ("stale").
#define TS_GPS_STALE_MS 30000
// Redraw the marker (partial) at most this often while tracking.
#define TS_GPS_REDRAW_MS 15000

// ---------------------------------------------------------------- compass
// How the MMC5983MA axes sit relative to the screen. Placeholder until the
// board is mounted: heading = atan2(-(TS_MAG_SIGN_Y * y), TS_MAG_SIGN_X * x)
// after optional X/Y swap. Fix on the bench by checking north with a phone.
#define TS_MAG_SWAP_XY 0
#define TS_MAG_SIGN_X 1
#define TS_MAG_SIGN_Y 1
// The same three settings for a Bosch BMM150 (Waveshare board), used instead
// of the TS_MAG_* ones when the BMM150 is the chip found at start. Added
// 2026-12-07, UNCONFIRMED: no BMM150 has been on the bench yet, so these are
// identity (the chip's own X and Y), not a guess at how the Waveshare board
// will sit in the frame. Must be confirmed on hardware exactly like the MMC
// values: point the slate north, east, south, west and fix swap and signs
// until the heading follows a real compass.
#define TS_BMM150_SWAP_XY 0
#define TS_BMM150_SIGN_X 1
#define TS_BMM150_SIGN_Y 1
// Magnetic declination in degrees (east positive) added to the heading.
// 0 shows magnetic heading. Northern Vietnam is about -1.
#define TS_MAG_DECLINATION_DEG 0.0f
#define TS_COMPASS_READ_MS 1000

// ---------------------------------------------------------------- battery
// Divider ratio (V_bat / V_adc). 2.0 for two equal resistors.
#define TS_BAT_DIVIDER 2.0f
