#include "epd_display.h"

#include <Arduino.h>
#include <GxEPD2_BW.h>
#include <SPI.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "ts_config.h"
#include "dither.h"
#include "pins.h"

namespace {

class Epd750Gray : public GxEPD2_750_T7 {
 public:
  Epd750Gray(int16_t cs, int16_t dc, int16_t rst, int16_t busy) : GxEPD2_750_T7(cs, dc, rst, busy) {}

  // Full 4-gray refresh of a 2 bpp frame, then power off + deep sleep. The
  // controller is left "hibernating" so the next GxEPD2 call resets it and
  // re-runs its own init (back to the 1-bit registers).
  void drawGray4(const uint8_t *fb, int w, int h) {
    _reset();
    _writeCommand(0x01);  // power setting (same values GxEPD2 uses)
    _writeData(0x07);
    _writeData(0x07);
    _writeData(0x3f);
    _writeData(0x3f);
    _writeCommand(0x00);  // panel setting: KW mode, LUT from OTP
    _writeData(0x1F);
    _writeCommand(0x61);  // resolution 800 x 480
    _writeData(WIDTH / 256);
    _writeData(WIDTH % 256);
    _writeData(HEIGHT / 256);
    _writeData(HEIGHT % 256);
    _writeCommand(0x15);
    _writeData(0x00);
    _writeCommand(0x50);  // VCOM and data interval (Waveshare 4-gray values)
    _writeData(0x10);
    _writeData(0x07);
    _writeCommand(0x60);
    _writeData(0x22);
    _writeCommand(0x04);  // power on
    _waitWhileBusy("gray power on", power_on_time);
    _writeCommand(0x06);  // booster soft start, enhanced drive
    _writeData(0x27);
    _writeData(0x27);
    _writeData(0x18);
    _writeData(0x17);
    _writeCommand(0xE0);  // enable forced temperature
    _writeData(0x02);
    _writeCommand(0xE5);  // forced temperature value selecting the 4-gray OTP waveform
    _writeData(0x5F);
    uint8_t p1[TS_SCREEN_W / 8], p2[TS_SCREEN_W / 8];
    const int stride = w / 4;
    for (int plane = 0; plane < 2; plane++) {
      _writeCommand(plane == 0 ? 0x10 : 0x13);
      _startTransfer();
      for (int y = 0; y < h; y++) {
        ts::gray4PlanesRow(fb + y * stride, w, p1, p2);
        const uint8_t *row = plane == 0 ? p1 : p2;
        for (int i = 0; i < w / 8; i++) _transfer(row[i]);
      }
      _endTransfer();
    }
    _writeCommand(0x12);  // refresh
    _waitWhileBusy("gray refresh", full_refresh_time);
    _writeCommand(0x02);  // power off
    _waitWhileBusy("gray power off", power_off_time);
    _writeCommand(0x07);  // deep sleep
    _writeData(0xA5);
    markHibernating();
  }

  // ---- Fast B&W (1.2.0). Own sequences, so the 1.1.0 paths above and in
  // GxEPD2 stay exactly as they were.

  // Reset, 1-bit KW registers with the OTP LUT, power on. Register values:
  // power setting and booster as in drawGray4 (both already proven on this
  // glass), VCOM/data interval 0x29 0x07 as GxEPD2 uses for 1-bit frames on
  // this panel (bit 1 = white, N2OCP: the controller copies new to old after
  // each refresh).
  void fastWake() {
    fastSpi(true);
    _reset();
    _writeCommand(0x01);
    _writeData(0x07);
    _writeData(0x07);
    _writeData(0x3f);
    _writeData(0x3f);
    _writeCommand(0x00);
    _writeData(0x1F);
    _writeCommand(0x61);
    _writeData(WIDTH / 256);
    _writeData(WIDTH % 256);
    _writeData(HEIGHT / 256);
    _writeData(HEIGHT % 256);
    _writeCommand(0x15);
    _writeData(0x00);
    _writeCommand(0x50);
    _writeData(0x29);
    _writeData(0x07);
    _writeCommand(0x60);
    _writeData(0x22);
    _writeCommand(0x04);
    _waitWhileBusy("fast power on", power_on_time);
    _writeCommand(0x06);
    _writeData(0x27);
    _writeData(0x27);
    _writeData(0x18);
    _writeData(0x17);
    // From here on GxEPD2 must not assume anything about the controller:
    // EpdDisplay::fastSleep() runs before any GxEPD2 or gray call.
    _hibernating = false;
    _power_is_on = true;
    _using_partial_mode = false;
  }

  // Send the frame(s) (old only when the controller does not hold it) and run
  // the fast partial or fast full OTP waveform. Leaves the panel powered.
  // Rows y0..y1 (inclusive) of frame (and of old, if given) go to the
  // controller; a partial refreshes only those rows (the window), a full the
  // whole screen (the caller passes all rows then).
  void fastRefresh(bool full, const uint8_t *frame, const uint8_t *old, int y0, int y1, uint32_t &sendMs,
                   uint32_t &panelMs) {
    fastSpi(true);
    const size_t rowBytes = WIDTH / 8, off = (size_t)y0 * rowBytes, n = (size_t)(y1 - y0 + 1) * rowBytes;
    _writeCommand(0xE0);  // forced temperature selects the OTP waveform
    _writeData(0x02);
    _writeCommand(0xE5);
    _writeData(full ? 0x5A : 0x6E);
    const uint32_t t0 = millis();
    _writeCommand(0x91);  // partial in, window = the rows (as GxEPD2_750_GDEY075T7 writes)
    window(y0, y1);
    if (old) bulk(0x10, old + off, n);
    bulk(0x13, frame + off, n);
    _writeCommand(0x92);  // partial out
    const uint32_t t1 = millis();
    if (!full) {
      _writeCommand(0x91);
      window(y0, y1);
    }
    waveStart = millis();
    _writeCommand(0x12);
    _waitWhileBusy(full ? "fast full" : "fast partial", full ? 1550 : 430);
    waveStart = 0;
    if (!full) _writeCommand(0x92);
    sendMs = t1 - t0;
    panelMs = millis() - t1;
  }

  // Fast frames use TS_EPD_SPI_FAST_HZ; everything else (Gray mode, update
  // mode, sleep) the 1.1.0 clock.
  void fastSpi(bool on) { _spi_settings = SPISettings(on ? TS_EPD_SPI_FAST_HZ : TS_EPD_SPI_HZ, MSBFIRST, SPI_MODE0); }
  volatile uint32_t waveStart = 0;  // millis() when a fast waveform started, 0 = none

  void fastPowerOffAndSleep() {
    _writeCommand(0x02);
    _waitWhileBusy("fast power off", power_off_time);
    _writeCommand(0x07);
    _writeData(0xA5);
    markHibernating();
    fastSpi(false);
  }

 private:
  void markHibernating() {
    _power_is_on = false;
    _using_partial_mode = false;
    _hibernating = true;
    _initial_write = false;
    _initial_refresh = false;
  }
  void window(int y0, int y1) {
    _writeCommand(0x90);
    _writeData(0);
    _writeData(0);
    _writeData((WIDTH - 1) / 256);
    _writeData((WIDTH - 1) % 256);
    _writeData(y0 / 256);
    _writeData(y0 % 256);
    _writeData(y1 / 256);
    _writeData(y1 % 256);
    _writeData(0x01);
  }
  // One command and its data in a single SPI transaction, FIFO-sized chunks
  // (the per-byte _transfer() loop costs about as much again as the wire time).
  void bulk(uint8_t cmd, const uint8_t *data, size_t n) {
    _writeCommand(cmd);
    _startTransfer();
    _pSPIx->writeBytes(data, n);
    _endTransfer();
  }
};

Epd750Gray epd(PIN_EPD_CS, PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY);

void *bigAlloc(size_t n) {
  void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(n);
}

}  // namespace

bool EpdDisplay::begin() {
  const size_t n = TS_SCREEN_W * TS_SCREEN_H / 8;
  mono_ = (uint8_t *)bigAlloc(n);
  prev_ = (uint8_t *)bigAlloc(n);
  if (!mono_ || !prev_) return false;
  memset(prev_, 0xFF, n);
  if (PIN_EPD_PWR >= 0) {
    pinMode(PIN_EPD_PWR, OUTPUT);
    digitalWrite(PIN_EPD_PWR, HIGH);
    delay(10);
  }
  SPI.begin(PIN_EPD_SCK, -1, PIN_EPD_MOSI, PIN_EPD_CS);
  epd.selectSPI(SPI, SPISettings(TS_EPD_SPI_HZ, MSBFIRST, SPI_MODE0));
  epd.init(0, true, TS_EPD_RESET_MS, false);
  return true;
}

void EpdDisplay::setBusyCallback(void (*cb)(const void *)) { epd.setBusyCallback(cb); }

bool EpdDisplay::changedRows(const uint8_t *a, const uint8_t *b, int &y0, int &y1) {
  const int rb = TS_SCREEN_W / 8;
  int first = -1, last = -1;
  for (int y = 0; y < TS_SCREEN_H; y++)
    if (memcmp(a + y * rb, b + y * rb, rb) != 0) {
      if (first < 0) first = y;
      last = y;
    }
  if (first < 0) return false;
  y0 = first;
  y1 = last;
  return true;
}

uint32_t EpdDisplay::waveformMs() const {
  uint32_t s = epd.waveStart;
  return s ? millis() - s : 0xFFFFFFFFu;
}

void EpdDisplay::fastSleep() {
  if (!awake_) return;
  epd.fastPowerOffAndSleep();
  awake_ = false;
}

void EpdDisplay::idle(uint32_t now) {
  if (awake_ && now - awakeSince_ >= TS_EPD_FAST_AWAKE_MS) fastSleep();
}

uint32_t EpdDisplay::msUntilIdle(uint32_t now) const {
  if (!awake_) return 0xFFFFFFFFu;
  uint32_t el = now - awakeSince_;
  return el >= TS_EPD_FAST_AWAKE_MS ? 0 : TS_EPD_FAST_AWAKE_MS - el;
}

void EpdDisplay::show(const uint8_t *fb, ts::RefreshKind kind) {
  if (kind == ts::RefreshKind::None) return;
  const uint32_t t0 = millis();
  const size_t n = TS_SCREEN_W * TS_SCREEN_H / 8;
  timing_ = Timing();
  // The Gray-mode paths start from a sleeping controller, as in 1.1.0.
  if (kind != ts::RefreshKind::FastPartial && kind != ts::RefreshKind::FastFull) fastSleep();
  switch (kind) {
    case ts::RefreshKind::None:
      return;
    case ts::RefreshKind::FullGray:
      epd.drawGray4(fb, TS_SCREEN_W, TS_SCREEN_H);
      // Remember a 1-bit stand-in for what is now on the glass, for the next
      // partial's "previous" plane.
      ts::mapTo1bpp(fb, TS_SCREEN_W, TS_SCREEN_H, prev_);
      break;
    case ts::RefreshKind::Full1:
      ts::mapTo1bpp(fb, TS_SCREEN_W, TS_SCREEN_H, mono_);
      epd.writeImage(mono_, 0, 0, TS_SCREEN_W, TS_SCREEN_H);
      epd.refresh(false);
      memcpy(prev_, mono_, n);
      epd.hibernate();
      break;
    case ts::RefreshKind::FastSettle:
      // Fast B&W resting frame (1.3.3): the same black/white frame, drawn
      // once with the panel's stock full waveform (GxEPD2, as Full1) so the
      // ink is set firmly before the panel sits. The controller was put to
      // sleep above, so tell it what is on the glass first, as Partial1 does.
      ts::packTo1bpp(fb, TS_SCREEN_W, TS_SCREEN_H, mono_);
      epd.writeImageToPrevious(prev_, 0, 0, TS_SCREEN_W, TS_SCREEN_H);
      epd.writeImage(mono_, 0, 0, TS_SCREEN_W, TS_SCREEN_H);
      epd.refresh(false);
      memcpy(prev_, mono_, n);
      epd.hibernate();
      break;
    case ts::RefreshKind::Partial1:
      ts::mapTo1bpp(fb, TS_SCREEN_W, TS_SCREEN_H, mono_);
      // The panel is woken from deep sleep for every update, so its RAM may
      // not hold the old frame: always tell it what is on the glass first.
      epd.writeImageToPrevious(prev_, 0, 0, TS_SCREEN_W, TS_SCREEN_H);
      epd.writeImage(mono_, 0, 0, TS_SCREEN_W, TS_SCREEN_H);
      epd.refresh(true);
      memcpy(prev_, mono_, n);
      epd.hibernate();
      break;
    case ts::RefreshKind::FastPartial:
    case ts::RefreshKind::FastFull: {
      // The app already drew a black/white frame (1.3.0): a table lookup packs it.
      ts::packTo1bpp(fb, TS_SCREEN_W, TS_SCREEN_H, mono_);
      const bool full = kind == ts::RefreshKind::FastFull;
      const bool wasAwake = awake_;
      // Awake: the controller's old RAM is the last frame (N2OCP), so a
      // partial only needs the rows that changed, and none at all if nothing
      // did. After a wake its RAM is blank: send everything, old and new.
      int y0 = 0, y1 = TS_SCREEN_H - 1;
      if (wasAwake && !full && !changedRows(mono_, prev_, y0, y1)) {
        timing_.convert = millis() - t0;
        timing_.rows = 0;
        break;
      }
      const uint32_t t1 = millis();
      timing_.convert = t1 - t0;
      if (!wasAwake) epd.fastWake();
      const uint32_t t2 = millis();
      timing_.wake = t2 - t1;
      if (!wasAwake || full) y0 = 0, y1 = TS_SCREEN_H - 1;
      timing_.rows = y1 - y0 + 1;
      epd.fastRefresh(full, mono_, wasAwake ? nullptr : prev_, y0, y1, timing_.send, timing_.panel);
      memcpy(prev_, mono_, n);
      awake_ = true;
      awakeSince_ = millis();
      break;
    }
  }
  timing_.total = millis() - t0;
}

void EpdDisplay::sleep() {
  if (awake_) fastSleep();
  else epd.hibernate();
}
