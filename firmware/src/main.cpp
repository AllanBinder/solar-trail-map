// Trail Slate v1 device firmware: offline e-ink trail map.
//
// All map logic lives in lib/mapcore (shared with the host renderer). This
// file wires it to the hardware: e-paper, buttons, GPS, compass, battery,
// NVS and the sleep policy, and decides when to hand over to update mode
// (src/update_mode.cpp): from the menu, from the recovery buttons at start,
// or on the first boot of a firmware written over WiFi ("trial").

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>

#include "app.h"
#include "build_info.h"
#include "charge_trend.h"
#include "buttons.h"
#include "canvas.h"
#include "compass.h"
#include "compass_gate.h"
#include "device_id.h"
#include "ts_config.h"
#include "epd_display.h"
#include "gps.h"
#include "ota_guard.h"
#include "pins.h"
#include "power.h"
#include "refresh_policy.h"
#include "storage.h"
#include "tile_cache.h"
#include "update_mode.h"

// Update mode runs the web server, flash writes and display refreshes on the
// loop task; give it more than the default 8 KB of stack (internal RAM is
// mostly unused: big buffers live in PSRAM).
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

EpdDisplay display;
Buttons buttons;
Gps gps;
Compass compass;
LfsHost fsHost;
ts::TileCache tileCache;
ts::MapApp app(TS_SCREEN_W, TS_SCREEN_H);
ts::RefreshPolicy policy(TS_DISPLAY_GRAY4 != 0, TS_PARTIALS_BEFORE_FULL, TS_GRAY_SETTLE_MS);
uint8_t *frame = nullptr;  // 2 bpp, 96000 bytes in PSRAM

uint32_t lastInputMs = 0;
uint32_t lastBattMs = 0;
uint32_t lastGpsInfoMs = 0;
uint32_t chordSinceMs = 0;  // 0 = power pair not held

void *psAlloc(size_t n) {
  void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(n);
}

ts::FrameGate<ts::ChangeKind> gate;  // input since the last frame, merged (1.3.0)
uint32_t firstInputAt = 0;            // earliest press in the pending frame, 0 = none
ts::CompassGate magGate;              // read schedule with back-off (1.3.1)

// What the loop was doing, for the "late press" log line: the last few
// stages with their start times.
struct Stage {
  const char *what;
  uint32_t since;
};
Stage stages[8];
uint8_t stageHead = 0;
void noteStage(const char *what) {
  stages[stageHead] = {what, millis()};
  stageHead = (uint8_t)((stageHead + 1) % 8);
}
// The stage that was running at time t (the latest one started at or before t).
const char *stageAt(uint32_t t) {
  const char *best = "idle";
  uint32_t bestAge = 0xFFFFFFFFu;
  for (const Stage &s : stages)
    if (s.what && (int32_t)(t - s.since) >= 0 && t - s.since < bestAge) {
      bestAge = t - s.since;
      best = s.what;
    }
  return best;
}

// Nothing waiting: no latched edge, no queued press, no owed frame.
bool inputIdle() { return !buttons.pending() && !buttons.edgesPending() && !gate.any(); }

// While the panel is busy: keep sampling the buttons, and during the first
// part of a fast waveform (the CPU is otherwise idle for 426 ms) decode tiles
// the next pan or zoom will need.
void busyCallback(const void *) {
  buttons.sample(millis());
  // Prefetch stops at once on a button edge (edgeFlag), and never starts
  // while a press is waiting.
  if (display.waveformMs() < TS_PREFETCH_DURING_WAVE_MS && !buttons.pending() && !buttons.edgesPending())
    app.prefetchStep(buttons.edgeFlag());
}

ts::ChangeKind merge(ts::ChangeKind a, ts::ChangeKind b) { return (uint8_t)b > (uint8_t)a ? b : a; }

const char *kindName(ts::RefreshKind k) {
  switch (k) {
    case ts::RefreshKind::Partial1:
      return "partial";
    case ts::RefreshKind::Full1:
      return "full 1-bit";
    case ts::RefreshKind::FullGray:
      return "4-gray full";
    case ts::RefreshKind::FastPartial:
      return "fast partial";
    case ts::RefreshKind::FastFull:
      return "fast full";
    case ts::RefreshKind::FastSettle:
      return "strong full";
    default:
      return "none";
  }
}

// Render the current state into the frame buffer; returns the time it took.
uint32_t renderFrame() {
  ts::Canvas c(TS_SCREEN_W, TS_SCREEN_H, frame);
  noteStage("render");
  tileCache.decodes = tileCache.decodeMs = 0;
  uint32_t t0 = millis();
  app.render(c);
  return millis() - t0;
}

// Send the rendered frame. inputAtMs: when the first press behind this frame
// was seen (0 = not caused by a button). The log line keeps the 1.2.0 fields
// in the same order and adds "press to end" (ms from that press to the end of
// the refresh, -1 without a press), the rows sent and whether the map layer
// was reused. Times of the last map frame also go on the Status screen.
void showFrame(ts::RefreshKind kind, uint32_t renderMs, uint32_t inputAtMs) {
  if (kind == ts::RefreshKind::None) return;
  noteStage("refresh");
  display.show(frame, kind);
  const EpdDisplay::Timing &t = display.lastTiming();
  const long press = inputAtMs ? (long)(millis() - inputAtMs) : -1L;
  const bool reused = app.lastLayerResult().reused;
  Serial.printf("frame: render %u ms, refresh %u ms (%s; 1-bit %u, wake %u, SPI %u, panel %u), press to end %ld ms, "
                "rows %d, layer %s, tiles %u, decode %u ms\n",
                (unsigned)renderMs, (unsigned)t.total, kindName(kind), (unsigned)t.convert, (unsigned)t.wake,
                (unsigned)t.send, (unsigned)t.panel, press, t.rows, reused ? "shifted" : "redrawn",
                (unsigned)tileCache.decodes, (unsigned)tileCache.decodeMs);
  if (app.screen() == ts::MapApp::Screen::Map) {
    // About 95 characters at most: one status screen line.
    char buf[128];
    if (kind == ts::RefreshKind::FastPartial || kind == ts::RefreshKind::FastFull)
      snprintf(buf, sizeof(buf), "Last frame, %s%s: render %u, 1-bit %u, wake %u, SPI %u, panel %u", kindName(kind),
               reused ? " (shift)" : "", (unsigned)renderMs, (unsigned)t.convert, (unsigned)t.wake, (unsigned)t.send,
               (unsigned)t.panel);
    else
      snprintf(buf, sizeof(buf), "Last frame, %s: render %u, display %u", kindName(kind), (unsigned)renderMs,
               (unsigned)t.total);
    size_t len = strlen(buf);
    if (press >= 0) snprintf(buf + len, sizeof(buf) - len, ", press to end %ld ms", press);
    else snprintf(buf + len, sizeof(buf) - len, " ms");
    app.setPerfInfo(buf);
  }
}

void drawNow(ts::RefreshKind kind, uint32_t inputAtMs = 0) {
  if (kind == ts::RefreshKind::None) return;
  showFrame(kind, renderFrame(), inputAtMs);
}

// Last pack reading and charging guess, kept across deep sleep so a charger
// plugged in while the slate slept still shows as a step on waking.
RTC_DATA_ATTR float rtcBattV = 0;
RTC_DATA_ATTR bool rtcBattCharging = false;
ts::ChargeTrend chargeTrend;

void updateBattery() {
  float v = power::batteryVolts();
  chargeTrend.add(v);
  rtcBattV = v;
  rtcBattCharging = chargeTrend.charging();
  app.setBattery(v, power::batteryPercent(v), chargeTrend.charging());
}

void updateSystemInfo() {
  char buf[96];
  snprintf(buf, sizeof(buf), "Display %s, PSRAM free %u KB, maps fs %u / %u KB",
           ts::displayModeName(policy.mode()), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           (unsigned)(fsHost.usedBytes() / 1024), (unsigned)(fsHost.totalBytes() / 1024));
  app.setSystemInfo(buf);
}

void goToDeepSleep() {
  ts::SavedView sv;
  if (app.takeViewToSave(sv, millis(), 0, true)) nvs_store::saveView(sv);
  app.setMessage("Asleep: press any button");
  drawNow(policy.resting(ts::ChangeKind::Overlay, millis()));
  display.sleep();
  gps.setPower(false);
  compass.sleep();  // BMM150 to suspend (no-op for the MMC5983MA); read() wakes it if this returns
  if (power::deepSleep(true)) return;  // (does not return when it sleeps)
  Buttons::resumeInterrupts();  // the pins were in RTC mode for a moment
  // A button went down during the "Asleep" redraw: stay awake, as if pressed.
  app.setMessage("");
  drawNow(policy.onChange(ts::ChangeKind::Overlay, millis()));
  lastInputMs = millis();
}

int pinOf(ts::Button b) { return Buttons::kPins[(int)b]; }

void goPowerOff() {
  ts::SavedView sv;
  if (app.takeViewToSave(sv, millis(), 0, true)) nvs_store::saveView(sv);
  app.setMessage("Off: hold LEFT + B to turn on");
  drawNow(policy.resting(ts::ChangeKind::Overlay, millis()));
  display.sleep();
  gps.setPower(false);
  compass.sleep();  // BMM150 to suspend (no-op for the MMC5983MA)
  // Let go first, or the hold that turned it off would turn it back on.
  uint32_t t0 = millis();
  while (millis() - t0 < 5000) {
    buttons.sample(millis());
    if (!buttons.isDown(TS_POWER_BTN_1) && !buttons.isDown(TS_POWER_BTN_2)) break;
    delay(5);
  }
  power::powerOff(pinOf(TS_POWER_BTN_1), pinOf(TS_POWER_BTN_2), pinOf(TS_RECOVERY_BTN_1), pinOf(TS_RECOVERY_BTN_2));
}

// Update mode straight from setup(): recovery buttons held, or a firmware on
// trial. Deliberately touches only the GPS power gate (to keep it off), the
// buttons and the display: no LittleFS map scan, no trails, no compass, no
// NVS view, so a firmware whose map code crashes can still be replaced. If
// the display fails, WiFi still comes up (credentials are printed on USB).
[[noreturn]] void earlyUpdateMode(update_mode::Reason why, update_mode::QuietExit quiet) {
  Serial.printf("early update mode (%s)\n", why == update_mode::Reason::Trial ? "firmware on trial" : "recovery buttons");
  gps.begin();  // only drives the GPS power gate off
  buttons.begin();
  frame = (uint8_t *)psAlloc(TS_SCREEN_W * TS_SCREEN_H / 4);
  const bool displayOk = frame && display.begin();
  if (displayOk) display.setBusyCallback(busyCallback);
  else Serial.println("display not available; update mode runs without the screen");
  update_mode::run(displayOk ? &display : nullptr, frame, buttons, why, buildStamp(), quiet);
}

// "Update over WiFi" from the menu: save the view, close the open pack (files
// are about to be replaced or deleted), then hand over. Update mode ends with
// a restart, so nothing here needs undoing.
[[noreturn]] void updateFromMenu() {
  ts::SavedView sv;
  if (app.takeViewToSave(sv, millis(), 0, true)) nvs_store::saveView(sv);
  gps.setPower(false);
  app.pack().close();
  tileCache.clear();
  buttons.setImmediate(false);  // update mode: presses on release, as in 1.2.0
  update_mode::run(&display, frame, buttons, update_mode::Reason::Menu, buildStamp(), update_mode::QuietExit::None);
}

#if TS_TEST_FAULT
// Rollback test builds (env s3zero_rollback_test*): misbehave only when
// booting on trial, so a USB flash of this build is harmless.
void testFault() {
  Serial.printf("TS_TEST_FAULT=%d: deliberate fault on a trial boot\n", TS_TEST_FAULT);
  Serial.flush();
#if TS_TEST_FAULT == 1
  abort();  // panic -> reset -> bootloader rolls back
#else
  for (;;) delay(100);  // loop watchdog fires after TS_WATCHDOG_S -> reset -> rollback
#endif
}
#endif

}  // namespace

void setup() {
  // A hung loop resets the chip (the sealed case has no reset button). Armed
  // first, so that a firmware on trial that hangs anywhere in setup() also
  // resets and is rolled back. Every wait in resumeOrStayOff() feeds it.
  esp_task_wdt_init(TS_WATCHDOG_S, true);
  enableLoopWDT();
  // If the slate is "off", only the power pair (or the recovery pair) held
  // together gets past here. Also reports the recovery pair held at start.
  const power::BootAction boot =
      power::resumeOrStayOff(pinOf(TS_POWER_BTN_1), pinOf(TS_POWER_BTN_2), pinOf(TS_RECOVERY_BTN_1),
                             pinOf(TS_RECOVERY_BTN_2), TS_POWER_HOLD_MS, TS_RECOVERY_HOLD_MS, TS_POWER_WAKE_GRACE_MS,
                             TS_RECOVERY_GRACE_MS);
  Serial.begin(115200);
  // A firmware written over WiFi is not kept until it has shown, over WiFi,
  // that update mode works on it (ota_guard.h explains the rollback). So its
  // first boot goes straight to update mode, before any map code runs.
  const bool trial = ota_guard::onTrial();
#if TS_TEST_FAULT
  if (trial) testFault();
#endif
  if (trial || boot != power::BootAction::Normal)
    earlyUpdateMode(trial ? update_mode::Reason::Trial : update_mode::Reason::Recovery,
                    trial                                          ? update_mode::QuietExit::None
                    : boot == power::BootAction::RecoveryFromOff   ? update_mode::QuietExit::BackToOff
                    : boot == power::BootAction::RecoveryFromSleep ? update_mode::QuietExit::BackToSleep
                                                                   : update_mode::QuietExit::None);
  bool wake = power::wokeByButton();
  buttons.begin();
  buttons.setChord(TS_POWER_BTN_1, TS_POWER_BTN_2);
  buttons.setImmediate(true);  // map app: act on press-down (button_logic.h)
  gps.begin();

  frame = (uint8_t *)psAlloc(TS_SCREEN_W * TS_SCREEN_H / 4);
  if (!tileCache.init(TS_TILE_CACHE_ENTRIES, psAlloc, free)) Serial.println("tile cache allocation failed");
  tileCache.setClock([]() -> uint32_t { return millis(); });
  if (!display.begin() || !frame) Serial.println("display buffers allocation failed");
  {
    // Map layer (basemap + trails kept between frames, shifted on pans).
    uint8_t *lg = (uint8_t *)psAlloc(TS_SCREEN_W * TS_SCREEN_H / 4);
    uint8_t *lb = (uint8_t *)psAlloc(TS_SCREEN_W * TS_SCREEN_H / 4);
    if (lg && lb) app.setLayerBuffers(lg, lb);
    else Serial.println("map layer allocation failed: every frame draws the whole map");
  }
  display.setBusyCallback(busyCallback);

  if (!fsHost.begin()) Serial.println("LittleFS mount failed (run pio run -t uploadfs)");
  bool magOk = compass.begin();
  app.setMagPresent(magOk);
  char magName[24] = "missing";
  if (compass.chip() == Compass::Chip::BMM150)
    snprintf(magName, sizeof(magName), "%s 0x%02X", compass.chipName(), compass.address());
  else if (magOk)
    snprintf(magName, sizeof(magName), "%s", compass.chipName());
  if (magOk) app.setMagChip(magName);
  ts::MagAxisMap axes;
  if (compass.chip() == Compass::Chip::BMM150) {  // own mounting, see config.h (UNCONFIRMED)
    axes.swapXY = TS_BMM150_SWAP_XY;
    axes.signX = TS_BMM150_SIGN_X;
    axes.signY = TS_BMM150_SIGN_Y;
  } else {
    axes.swapXY = TS_MAG_SWAP_XY;
    axes.signX = TS_MAG_SIGN_X;
    axes.signY = TS_MAG_SIGN_Y;
  }
  app.setAxisMap(axes, TS_MAG_DECLINATION_DEG);

  ts::SavedView sv;
  ts::MagCalibration cal;
  bool haveView = nvs_store::loadView(sv);
#if TS_RESET_VIEW_ON_BOOT
  if (!wake) haveView = false;  // bench testing: cold boot starts at the default view
#endif
  bool haveCal = nvs_store::loadCalibration(cal);
  app.begin(fsHost, tileCache, haveView ? &sv : nullptr, haveCal ? &cal : nullptr);
  {
    // Display mode from NVS (default Fast B&W), before the first frame.
    const ts::DisplayMode dm =
        ts::displayModeFromNvs(nvs_store::loadDisplayMode(), TS_DISPLAY_GRAY4 != 0, TS_DISPLAY_DEFAULT_FAST != 0);
    app.setDisplayMode(dm, TS_DISPLAY_GRAY4 != 0);
    const int det = nvs_store::loadMapDetail();
    app.setMapDetailLow(det != 0);  // never saved (-1): Low
    policy.setFastParams(ts::FastParams{TS_FAST_CLEAN_QUIET_MS, TS_FAST_MAX_PARTIALS,
                                        TS_FAST_CLEAN_QUIET_MAX_MS});
    policy.setMode(dm);
  }
  chargeTrend.restore(rtcBattV, rtcBattCharging);
  updateBattery();
  updateSystemInfo();
  {
    char fw[96], wifi[96], ssid[33], pw[20];
    device_id::ssid(ssid, sizeof(ssid));
    device_id::password(pw, sizeof(pw));
    snprintf(fw, sizeof(fw), "Firmware %s, built %s, running %s", TS_FW_VERSION, buildStamp(),
             ota_guard::runningLabel());
    snprintf(wifi, sizeof(wifi), "Update WiFi: %s, password %s", ssid, pw);
    app.setFirmwareInfo(fw, wifi);
    Serial.printf("%s\n%s\n", fw, wifi);
  }
  if (magOk) {
    int32_t x, y, z;
    if (compass.read(x, y, z)) app.onMagRaw(x, y, z, millis());
  }
  Serial.printf("trail slate up (%s): %d pack(s), pack '%s', compass %s\n", wake ? "button wake" : "power on",
        app.packCount(), app.packName(), magName);
  drawNow(policy.onChange(ts::ChangeKind::Screen, millis()));
  lastInputMs = millis();
}

void loop() {
  const uint32_t now = millis();
  ts::ChangeKind ch = ts::ChangeKind::None;

  buttons.sample(now);
  ButtonEvent ev;
  while (buttons.next(ev)) {
    ch = merge(ch, app.onButton(ev.button, ev.press, now));
    lastInputMs = now;
    const uint32_t at = ev.at ? ev.at : now;
    if (!firstInputAt || (int32_t)(at - firstInputAt) < 0) firstInputAt = at ? at : 1;
    if (now - at > TS_LATE_PRESS_LOG_MS)
      Serial.printf("late press: %u ms, busy in %s\n", (unsigned)(now - at), stageAt(at));
  }
  // Menu > Display: switch the refresh policy (next frame is a full one in
  // the new mode) and remember the choice.
  ts::DisplayMode dm;
  if (app.takeDisplayModeChange(dm)) {
    policy.setMode(dm);
    nvs_store::saveDisplayMode((uint8_t)dm);
    updateSystemInfo();
  }
  bool low;
  if (app.takeMapDetailChange(low)) nvs_store::saveMapDetail(low ? 1 : 0);
  // Menu > Update over WiFi: before drawing anything (does not return).
  if (app.takeUpdateRequest()) updateFromMenu();

  // Soft power switch: the power pair held together turns the slate off.
  if (buttons.chordDown()) {
    lastInputMs = now;
    if (!chordSinceMs) chordSinceMs = now ? now : 1;
    else if (now - chordSinceMs >= TS_POWER_HOLD_MS) goPowerOff();
  } else {
    chordSinceMs = 0;
  }

  // GPS: on only while the app wants it. poll() only drains the UART buffer
  // (at most 256 bytes, no waiting).
  gps.setPower(app.gpsWanted());
  noteStage("gps");
  if (gps.poll(now) || now - lastGpsInfoMs > 5000) {
    lastGpsInfoMs = now;
    ch = merge(ch, app.onGps(gps.info(now), now));
  }

  // Compass: slow normally, fast during calibration.
  // Never while a press or a frame is waiting; backs off when it fails.
  uint32_t magPeriod = app.wantsFastMag() ? 100 : TS_COMPASS_READ_MS;
  if (compass.present() && magGate.due(now, magPeriod) && inputIdle() && !buttons.anyDown() &&
      ch == ts::ChangeKind::None) {
    noteStage("compass");
    int32_t x, y, z;
    const bool ok = compass.read(x, y, z);
    magGate.report(ok, millis());
    app.setMagAnswering(magGate.answering());
    if (ok) ch = merge(ch, app.onMagRaw(x, y, z, now));
  }

  if (now - lastBattMs > 60000) {
    lastBattMs = now;
    updateBattery();
    updateSystemInfo();
  }

  ch = merge(ch, app.tick(now));
  // One frame for everything that happened since the last one (coalescing).
  // If presses arrive while it renders it is already out of date: drop it
  // and render again with them (button_logic.h FrameGate).
  gate.add(ch);
  if (gate.any()) {
    const uint32_t renderMs = renderFrame();
    buttons.sample(millis());
    if (gate.dropStale(buttons.pending())) {
      Serial.printf("frame dropped: input arrived while rendering (render %u ms)\n", (unsigned)renderMs);
    } else {
      const ts::RefreshKind r = policy.onChange(gate.take(), now);
      showFrame(r, renderMs, firstInputAt);
      firstInputAt = 0;
    }
  } else if (!buttons.anyDown() && !buttons.pending()) {
    // Fast B&W full-strength settle (or the Gray settle) only when nothing is
    // pressed or waiting. Both leave the panel asleep.
    const ts::RefreshKind r = policy.poll(now);
    if (r != ts::RefreshKind::None) drawNow(r, 0);
  }

  // Persistence (debounced for flash wear).
  noteStage("storage");
  ts::SavedView sv;
  if (app.takeViewToSave(sv, now, TS_SAVE_VIEW_DELAY_MS, false)) nvs_store::saveView(sv);
  ts::MagCalibration cal;
  if (app.takeCalibrationToSave(cal)) nvs_store::saveCalibration(cal);

  // Sleep policy.
  if (!app.gpsWanted() && now - lastInputMs > TS_DEEP_SLEEP_IDLE_MS && !buttons.anyDown()) goToDeepSleep();
  if (buttons.anyDown()) {
    delay(5);  // keep sampling while a button is held (long press timing)
    return;
  }
  if (gps.powered() || app.wantsFastMag()) {
    display.idle(millis());
    delay(10);  // UART and calibration need the CPU awake
    return;
  }
  // Fast B&W keeps the panel powered for a few seconds after a frame; stay
  // out of light sleep meanwhile (no unknowns about the SPI and reset lines
  // in light sleep while the controller is on), then let it sleep.
  display.idle(millis());
  if (display.awake()) {
    // Use the wait to decode tiles for the next pan; stops on a button edge.
    bool worked = false;
    if (inputIdle()) {
      noteStage("prefetch");
      worked = app.prefetchStep(buttons.edgeFlag());
    }
    noteStage("idle");
    if (!worked) delay(10);
    return;
  }
  noteStage("idle");
  uint32_t sleepMs = TS_COMPASS_READ_MS;
  uint32_t due = policy.msUntilDue(millis());
  if (due < sleepMs) sleepMs = due;
  power::lightSleep(sleepMs);
#if !TS_LIGHT_SLEEP
  delay(sleepMs < 20 ? sleepMs : 20);
#endif
}
