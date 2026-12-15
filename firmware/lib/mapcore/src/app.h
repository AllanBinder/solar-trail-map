// The map application, hardware independent: owns the view, packs, trails,
// menu and screens; turns button presses and sensor updates into state
// changes and tells the caller what kind of refresh each change needs. The
// device glue (src/) and the host renderer (host/) both drive this class.
#pragma once

#include <stdint.h>

#include "button_logic.h"
#include "canvas.h"
#include "ts_config.h"
#include "compass_math.h"
#include "map_layer.h"
#include "map_render.h"
#include "refresh_policy.h"
#include "tile_cache.h"
#include "tpk.h"
#include "trails.h"
#include "viewport.h"

namespace ts {


constexpr int kNameLen = 32;

struct SavedView {
  char pack[kNameLen] = {0};
  uint32_t u = 0, v = 0;
  uint8_t z = 0;
  uint8_t trailsOn = 1;
  uint8_t tracking = 0;
  uint8_t valid = 0;
};

// Filesystem services the app needs. Paths are absolute ("/maps/x.tpk").
class AppHost {
 public:
  virtual ~AppHost() {}
  // File names (no directory) in dir ending in ext, at most max of them.
  virtual int listFiles(const char *dir, const char *ext, char names[][kNameLen], int max) = 0;
  // New file object (caller owns it) or nullptr.
  virtual RandomAccessFile *openFile(const char *path) = 0;
};

class MapApp {
 public:
  enum class Screen : uint8_t { Map, Menu, Status, Calibrate };

  MapApp(int screenW, int screenH);

  // Scan packs and trails, restore the view. cache must be initialised.
  void begin(AppHost &host, TileCache &cache, const SavedView *saved, const MagCalibration *cal);

  // ---- inputs; each returns the change the screen needs
  ChangeKind onButton(Button b, Press p, uint32_t now);
  ChangeKind onGps(const GpsInfo &g, uint32_t now);
  ChangeKind onMagRaw(int32_t x, int32_t y, int32_t z, uint32_t now);
  ChangeKind tick(uint32_t now);  // timeouts (GPS search)
  // charging: the device glue's guess from the voltage trend (charge_trend.h).
  void setBattery(float volts, int pct, bool charging = false) {
    battV_ = volts;
    battPct_ = pct;
    battCharging_ = charging;
  }
  void setMagPresent(bool present) { magPresent_ = present; }
  // Which compass chip answered at start ("MMC5983MA", "BMM150 0x13", ...),
  // shown on the status screen. Empty (the default) keeps the plain line.
  void setMagChip(const char *name);
  void setAxisMap(const MagAxisMap &m, float declinationDeg) {
    axes_ = m;
    decl_ = declinationDeg;
  }
  // Free text shown on the status screen (display mode, memory, build).
  void setSystemInfo(const char *s);
  // One more status screen line: timings of the last map frame (device glue).
  void setPerfInfo(const char *s);
  // Two more status screen lines: firmware version/build/slot and the
  // update-mode WiFi name and password.
  void setFirmwareInfo(const char *firmware, const char *wifi);

  // ---- outputs
  void render(Canvas &c);
  bool gpsWanted() const { return findingGps_ || tracking_; }
  bool tracking() const { return tracking_; }
  Screen screen() const { return screen_; }
  // In calibration the compass should be read fast (every ~100 ms).
  bool wantsFastMag() const { return screen_ == Screen::Calibrate; }
  // True (once) when the view changed and has been stable for delayMs, or
  // when force is set. Fills out.
  bool takeViewToSave(SavedView &out, uint32_t now, uint32_t delayMs, bool force);
  bool takeCalibrationToSave(MagCalibration &out);
  // True (once) after "Update over WiFi" was chosen in the menu. The device
  // then leaves the app and runs update mode (src/update_mode.cpp).
  // Display mode (menu "Display: Fast B&W / Gray"). The device glue sets the
  // saved mode at start; grayAvailable false (mono build) makes the menu item
  // refuse to switch. takeDisplayModeChange() is true (once) after the user
  // switched it; the glue then tells the refresh policy and saves it.
  void setDisplayMode(DisplayMode m, bool grayAvailable) {
    displayMode_ = grayAvailable ? m : DisplayMode::Fast;
    grayAvailable_ = grayAvailable;
  }
  DisplayMode displayMode() const { return displayMode_; }
  bool takeDisplayModeChange(DisplayMode &out) {
    if (!displayChanged_) return false;
    displayChanged_ = false;
    out = displayMode_;
    return true;
  }
  // Map detail for Fast B&W (menu "Map detail: Low / High", default Low).
  void setMapDetailLow(bool low) { mapDetailLow_ = low; }
  bool mapDetailLow() const { return mapDetailLow_; }
  bool takeMapDetailChange(bool &low) {
    if (!detailChanged_) return false;
    detailChanged_ = false;
    low = mapDetailLow_;
    return true;
  }
  // Buffers for the map layer (map_layer.h): two w x h 2 bpp buffers, bw may
  // be null. Without them every frame draws the whole map (and Fast B&W
  // falls back to a plain threshold of the gray map).
  void setLayerBuffers(uint8_t *gray, uint8_t *bw) { layer_.setBuffers(w_, h_, gray, bw); }
  // Whether the last map frame reused the layer (pan) and how many pixels it drew.
  const MapLayer::Result &lastLayerResult() const { return layerRes_; }
  // Decode one tile the next pan or zoom will probably need (neighbours of
  // the view, then the next zoom in and out) into the tile cache. Returns
  // false when there is nothing left to do or when abort got set (a button
  // edge, 1.3.1): the decode then stops within one 512-byte read and the tile
  // is tried again later. The tiles of the current view are marked as just
  // used first, so a prefetch never evicts them. The device calls it only
  // while no press or frame is waiting.
  bool prefetchStep(const volatile bool *abort = nullptr);
  // Compass state for the Status screen: false = it stopped answering (the
  // device backs off, compass_gate.h).
  void setMagAnswering(bool ok) { magAnswering_ = ok; }
  bool takeUpdateRequest() {
    bool r = updateRequested_;
    updateRequested_ = false;
    return r;
  }

  // ---- direct access (host harness, tests)
  Viewport &viewport() { return vp_; }
  TpkReader &pack() { return pack_; }
  const TrailSet &trails() const { return trails_; }
  const char *packName() const { return packCount_ ? packNames_[packIdx_] : ""; }
  int packCount() const { return packCount_; }
  void setTrailsOn(bool on) { trailsOn_ = on; }
  void setHeading(const HeadingInfo &h) { heading_ = h; }
  void setGpsForRender(const GpsInfo &g) { gps_ = g; }
  void setMessage(const char *m);
  const RenderStats &lastStats() const { return stats_; }
  bool openPackIndex(int i);  // also resets the view to the pack
  void fitViewToPack();

 private:
  ChangeKind pan(int dx, int dy);
  ChangeKind zoomBy(int dir);
  ChangeKind menuButton(Button b, Press p, uint32_t now);
  void clampToPack();
  void markViewChanged(uint32_t now) {
    viewDirty_ = true;
    viewChangedAt_ = now;
  }
  void renderMap(Canvas &c);
  void renderMenu(Canvas &c);
  void renderStatus(Canvas &c);
  void renderCalibrate(Canvas &c);
  bool gpsFresh() const;

  AppHost *host_ = nullptr;
  TileCache *cache_ = nullptr;
  int w_, h_;
  char packNames_[TS_MAX_PACKS][kNameLen];
  int packCount_ = 0, packIdx_ = 0;
  TpkReader pack_;
  TrailSet trails_;
  Viewport vp_;
  bool trailsOn_ = true, tracking_ = false;
  GpsInfo gps_;
  HeadingInfo heading_;
  float battV_ = 0;
  int battPct_ = -1;
  bool battCharging_ = false;
  bool magPresent_ = false;
  char magChip_[16] = {0};
  MagAxisMap axes_;
  float decl_ = 0;
  MagCalibration cal_;
  MagCalibrator calib_;
  bool calDirty_ = false;
  uint32_t lastCalDraw_ = 0;
  Screen screen_ = Screen::Map;
  int menuSel_ = 0;
  char message_[40] = {0};
  char sysInfo_[96] = {0};
  char perfInfo_[128] = {0};
  char fwInfo_[96] = {0};
  char wifiInfo_[96] = {0};
  bool updateRequested_ = false;
  bool mapDetailLow_ = true;
  bool magAnswering_ = true;
  bool detailChanged_ = false;
  Button lastShort_ = (Button)0xFF;  // last Short on the map, for Long's zoom undo
  int lastShortZoom_ = 0;            // +1 / -1 when that Short zoomed
  int zoomBeforeShort_ = 0;
  MapLayer layer_;
  DisplayMode displayMode_ = DisplayMode::Fast;
  bool grayAvailable_ = true;
  bool displayChanged_ = false;
  bool findingGps_ = false;
  uint32_t findStart_ = 0;
  int64_t lastMarkerX_ = -100000, lastMarkerY_ = -100000;
  uint32_t lastGpsDraw_ = 0;
  bool viewDirty_ = false;
  uint32_t viewChangedAt_ = 0;
  RenderStats stats_;
  MapLayer::Result layerRes_;
  struct TileKey {
    uint8_t z;
    uint32_t x, y;
  };
  void planPrefetch();
  TileKey prefetch_[48];
  int prefetchN_ = 0, prefetchPos_ = 0;
  int64_t prefetchLeft_ = -1, prefetchTop_ = -1;
  int prefetchZ_ = -1;
};

}  // namespace ts
