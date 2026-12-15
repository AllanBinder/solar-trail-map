#include "app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fonts.h"

namespace ts {

namespace {
// "Update over WiFi" stays second to last so the documented path (long B, UP
// twice, A) still reaches it; "Display" (1.2.0) went in just before it.
const char *const kMenuItems[] = {"Map pack", "Trails",     "GPS tracking",     "Calibrate compass", "Status",
                                  "Display",  "Map detail", "Update over WiFi", "Close"};
constexpr int kMenuCount = 9;
constexpr int kMenuDisplay = 5;  // "Display: Fast B&W" / "Display: Gray"
constexpr int kMenuDetail = 6;   // "Map detail: Low" / "Map detail: High" (1.3.0)
constexpr int kMenuUpdate = 7;   // "Update over WiFi"

int cmpName(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
}  // namespace

MapApp::MapApp(int w, int h) : w_(w), h_(h), trails_(TS_MAX_TRAIL_POINTS, TS_MAX_WAYPOINTS) {
  vp_.w = w;
  vp_.h = h;
}

void MapApp::setMessage(const char *m) {
  snprintf(message_, sizeof(message_), "%s", m ? m : "");
}

void MapApp::setSystemInfo(const char *s) { snprintf(sysInfo_, sizeof(sysInfo_), "%s", s ? s : ""); }

void MapApp::setPerfInfo(const char *s) { snprintf(perfInfo_, sizeof(perfInfo_), "%s", s ? s : ""); }

void MapApp::setMagChip(const char *name) { snprintf(magChip_, sizeof(magChip_), "%s", name ? name : ""); }

void MapApp::setFirmwareInfo(const char *firmware, const char *wifi) {
  snprintf(fwInfo_, sizeof(fwInfo_), "%s", firmware ? firmware : "");
  snprintf(wifiInfo_, sizeof(wifiInfo_), "%s", wifi ? wifi : "");
}

void MapApp::begin(AppHost &host, TileCache &cache, const SavedView *saved, const MagCalibration *cal) {
  host_ = &host;
  cache_ = &cache;
  if (cal && cal->valid) cal_ = *cal;
  packCount_ = host.listFiles(TS_MAPS_DIR, ".tpk", packNames_, TS_MAX_PACKS);
  qsort(packNames_, packCount_, kNameLen, cmpName);

  // Trails: every .gpx in /trails.
  trails_.clear();
  char gpx[TS_MAX_TRAIL_FILES][kNameLen];
  int ng = host.listFiles(TS_TRAILS_DIR, ".gpx", gpx, TS_MAX_TRAIL_FILES);
  for (int i = 0; i < ng; i++) {
    char path[64];
    snprintf(path, sizeof(path), "%s/%s", TS_TRAILS_DIR, gpx[i]);
    RandomAccessFile *f = host.openFile(path);
    if (f) {
      trails_.loadGpx(*f);
      delete f;
    }
  }

  int want = 0;
  if (saved && saved->valid) {
    for (int i = 0; i < packCount_; i++)
      if (!strcmp(packNames_[i], saved->pack)) want = i;
    trailsOn_ = saved->trailsOn != 0;
    tracking_ = saved->tracking != 0;
  }
  openPackIndex(want);
  if (saved && saved->valid && pack_.isOpen() && !strcmp(packName(), saved->pack) && pack_.hasZoom(saved->z)) {
    vp_.cu = saved->u;
    vp_.cv = saved->v;
    vp_.z = saved->z;
    clampToPack();
  }
}

bool MapApp::openPackIndex(int i) {
  pack_.close();
  layer_.invalidate();
  if (cache_) cache_->clear();
  if (i < 0 || i >= packCount_) return false;
  packIdx_ = i;
  char path[64];
  snprintf(path, sizeof(path), "%s/%s", TS_MAPS_DIR, packNames_[i]);
  RandomAccessFile *f = host_ ? host_->openFile(path) : nullptr;
  if (!f || pack_.open(f, TS_INDEX_RAM_LIMIT) != TpkOpenError::None) {
    setMessage("Pack unreadable");
    return false;
  }
  fitViewToPack();
  return true;
}

void MapApp::fitViewToPack() {
  if (!pack_.isOpen()) return;
  const TpkHeader &h = pack_.header();
  double lat0 = e7ToDeg(h.minLatE7), lat1 = e7ToDeg(h.maxLatE7);
  double lon0 = e7ToDeg(h.minLonE7), lon1 = e7ToDeg(h.maxLonE7);
  WorldPt a = latLonToWorld(lat1, lon0), b = latLonToWorld(lat0, lon1);  // NW, SE
  vp_.cu = a.u + (b.u - a.u) / 2;
  vp_.cv = a.v + (b.v - a.v) / 2;
  int best = -1;
  for (int z = 0; z < 32; z++) {
    if (!pack_.hasZoom(z)) continue;
    if (best < 0) best = z;  // lowest present zoom as fallback
    int64_t wpx = worldToPixel(b.u, z) - worldToPixel(a.u, z);
    int64_t hpx = worldToPixel(b.v, z) - worldToPixel(a.v, z);
    // Allow the pack to overflow the screen a little: a fuller screen beats
    // a tiny map in a sea of hatching.
    if (wpx * 10 <= w_ * 13 && hpx * 10 <= (h_ - TS_STATUS_STRIP_H) * 13) best = z;
  }
  vp_.z = best < 0 ? h.minZoom : best;
}

void MapApp::clampToPack() {
  if (!pack_.isOpen()) return;
  const TpkHeader &h = pack_.header();
  WorldPt a = latLonToWorld(e7ToDeg(h.maxLatE7), e7ToDeg(h.minLonE7));
  WorldPt b = latLonToWorld(e7ToDeg(h.minLatE7), e7ToDeg(h.maxLonE7));
  // Let the centre go half a screen past the pack edge, no further.
  int64_t mx = (int64_t)(w_ / 2) << (24 - vp_.z), my = (int64_t)(h_ / 2) << (24 - vp_.z);
  int64_t u = vp_.cu, v = vp_.cv;
  int64_t u0 = (int64_t)a.u - mx, u1 = (int64_t)b.u + mx, v0 = (int64_t)a.v - my, v1 = (int64_t)b.v + my;
  if (u < u0) u = u0;
  if (u > u1) u = u1;
  if (v < v0) v = v0;
  if (v > v1) v = v1;
  if (u < 0) u = 0;
  if (v < 0) v = 0;
  if (u > 0xFFFFFFFFLL) u = 0xFFFFFFFFLL;
  if (v > 0xFFFFFFFFLL) v = 0xFFFFFFFFLL;
  vp_.cu = (uint32_t)u;
  vp_.cv = (uint32_t)v;
}

bool MapApp::gpsFresh() const { return gps_.hasFix && gps_.fixAgeMs < TS_GPS_STALE_MS; }

ChangeKind MapApp::pan(int dx, int dy) {
  uint32_t ou = vp_.cu, ov = vp_.cv;
  vp_.panPixels(dx, dy);
  clampToPack();
  if (vp_.cu == ou && vp_.cv == ov) {
    setMessage("Edge of map");
    return ChangeKind::Overlay;
  }
  return ChangeKind::Pan;
}

ChangeKind MapApp::zoomBy(int dir) {
  int nz = pack_.isOpen() ? pack_.nextZoom(vp_.z, dir) : -1;
  if (nz < 0) {
    setMessage(dir > 0 ? "Max zoom" : "Min zoom");
    return ChangeKind::Overlay;
  }
  vp_.setZoom(nz);
  clampToPack();
  return ChangeKind::Zoom;
}

ChangeKind MapApp::onButton(Button b, Press p, uint32_t now) {
  bool hadMessage = message_[0] != 0;
  message_[0] = 0;
  ChangeKind k = ChangeKind::None;
  if (screen_ == Screen::Map) {
    // Since 1.3.0 the device reports a press when the button goes down
    // (Short) and, if it is still held 0.7 s later, Long as well. So a held
    // D-pad button pans half a screen at once and another half on Long (a
    // full screen in all, as before), and Long A / Long B first take back the
    // zoom their Short already did, then centre on GPS / open the menu. A Long
    // that comes without that Short (host tools, tests) works as before.
    const bool lng = p == Press::Long;
    int undoZoom = 0;
    if (lng && b == lastShort_) undoZoom = lastShortZoom_;
    lastShort_ = lng ? (Button)0xFF : b;
    lastShortZoom_ = 0;
    switch (b) {
      case Button::Up:
        k = pan(0, -(h_ / 2));
        break;
      case Button::Down:
        k = pan(0, h_ / 2);
        break;
      case Button::Left:
        k = pan(-(w_ / 2), 0);
        break;
      case Button::Right:
        k = pan(w_ / 2, 0);
        break;
      case Button::A:
        if (lng && undoZoom) {
          vp_.setZoom(zoomBeforeShort_);
          clampToPack();
        }
        if (!lng) {
          const int z0 = vp_.z;
          k = zoomBy(+1);
          if (k == ChangeKind::Zoom) {
            lastShortZoom_ = +1;
            zoomBeforeShort_ = z0;
          }
        } else if (gpsFresh()) {
          vp_.cu = gps_.pos.u;
          vp_.cv = gps_.pos.v;
          k = ChangeKind::Pan;
        } else {
          findingGps_ = true;
          findStart_ = now;
          setMessage("Finding GPS...");
          k = ChangeKind::Overlay;
        }
        break;
      case Button::B:
        if (!lng) {
          const int z0 = vp_.z;
          k = zoomBy(-1);
          if (k == ChangeKind::Zoom) {
            lastShortZoom_ = -1;
            zoomBeforeShort_ = z0;
          }
        } else {
          if (undoZoom) {
            vp_.setZoom(zoomBeforeShort_);
            clampToPack();
          }
          screen_ = Screen::Menu;
          menuSel_ = 0;
          k = ChangeKind::Screen;
        }
        break;
    }
    if (lng && undoZoom && k != ChangeKind::Screen && k != ChangeKind::Pan) k = ChangeKind::Zoom;
    if (k == ChangeKind::Pan || k == ChangeKind::Zoom) markViewChanged(now);
  } else {
    lastShort_ = (Button)0xFF;
    // Off the map a held button means nothing more (it already acted on press).
    k = p == Press::Long ? ChangeKind::None : menuButton(b, p, now);
  }
  if (k == ChangeKind::None && hadMessage) k = ChangeKind::Overlay;  // clear the old message
  return k;
}

ChangeKind MapApp::menuButton(Button b, Press p, uint32_t now) {
  (void)p;
  if (screen_ == Screen::Status) {
    if (b == Button::A || b == Button::B) {
      screen_ = Screen::Menu;
      return ChangeKind::Screen;
    }
    return ChangeKind::None;
  }
  if (screen_ == Screen::Calibrate) {
    if (b == Button::B) {
      screen_ = Screen::Map;
      setMessage("Calibration cancelled");
      return ChangeKind::Screen;
    }
    if (b == Button::A) {
      if (!calib_.good()) {
        setMessage("Keep turning");
        return ChangeKind::Overlay;
      }
      cal_ = calib_.result();
      calDirty_ = true;
      screen_ = Screen::Map;
      setMessage("Compass calibrated");
      return ChangeKind::Screen;
    }
    return ChangeKind::None;
  }
  // Menu
  switch (b) {
    case Button::Up:
      menuSel_ = (menuSel_ + kMenuCount - 1) % kMenuCount;
      return ChangeKind::Overlay;
    case Button::Down:
      menuSel_ = (menuSel_ + 1) % kMenuCount;
      return ChangeKind::Overlay;
    case Button::B:
    case Button::Left:
      screen_ = Screen::Map;
      return ChangeKind::Screen;
    case Button::A:
    case Button::Right:
      break;
  }
  switch (menuSel_) {
    case 0:  // next pack
      if (packCount_ > 1) {
        openPackIndex((packIdx_ + 1) % packCount_);
        markViewChanged(now);
        return ChangeKind::Screen;  // the whole map behind the menu changed
      }
      setMessage(packCount_ ? "Only one pack" : "No packs");
      return ChangeKind::Overlay;
    case 1:
      trailsOn_ = !trailsOn_;
      markViewChanged(now);
      return ChangeKind::Overlay;
    case 2:
      tracking_ = !tracking_;
      markViewChanged(now);
      return ChangeKind::Overlay;
    case 3:
      calib_.reset();
      lastCalDraw_ = now;
      screen_ = Screen::Calibrate;
      return ChangeKind::Page;
    case 4:
      screen_ = Screen::Status;
      return ChangeKind::Page;
    case kMenuDetail:
      mapDetailLow_ = !mapDetailLow_;
      detailChanged_ = true;
      return ChangeKind::Overlay;
    case kMenuDisplay:
      if (!grayAvailable_) {
        setMessage("Gray is not in this build");
        return ChangeKind::Overlay;
      }
      displayMode_ = displayMode_ == DisplayMode::Fast ? DisplayMode::Gray : DisplayMode::Fast;
      displayChanged_ = true;
      return ChangeKind::Overlay;
    case kMenuUpdate:
      // The device glue picks this up before drawing anything and switches
      // to update mode; back on the map in case it does not (host build).
      updateRequested_ = true;
      screen_ = Screen::Map;
      return ChangeKind::Screen;
    default:
      screen_ = Screen::Map;
      return ChangeKind::Screen;
  }
}

ChangeKind MapApp::onGps(const GpsInfo &g, uint32_t now) {
  bool hadFix = gpsFresh();
  gps_ = g;
  ChangeKind k = ChangeKind::None;
  if (findingGps_ && gpsFresh()) {
    findingGps_ = false;
    vp_.cu = g.pos.u;
    vp_.cv = g.pos.v;
    message_[0] = 0;
    markViewChanged(now);
    return screen_ == Screen::Map ? ChangeKind::Pan : ChangeKind::None;
  }
  if (screen_ != Screen::Map) return ChangeKind::None;
  if (tracking_ && gpsFresh()) {
    int64_t x, y;
    vp_.toScreen(g.pos, x, y);
    if (!vp_.onScreen(x, y, -40)) {  // walked near/off the edge: recentre
      vp_.cu = g.pos.u;
      vp_.cv = g.pos.v;
      markViewChanged(now);
      lastGpsDraw_ = now;
      return ChangeKind::Pan;
    }
    int64_t ddx = x - lastMarkerX_, ddy = y - lastMarkerY_;
    if (!hadFix || ((ddx * ddx + ddy * ddy >= 36) && now - lastGpsDraw_ >= TS_GPS_REDRAW_MS)) {
      lastMarkerX_ = x;
      lastMarkerY_ = y;
      lastGpsDraw_ = now;
      k = ChangeKind::Overlay;
    }
  }
  return k;
}

ChangeKind MapApp::onMagRaw(int32_t x, int32_t y, int32_t z, uint32_t now) {
  if (screen_ == Screen::Calibrate) {
    calib_.add(x, y, z);
    if (now - lastCalDraw_ >= 2000) {
      lastCalDraw_ = now;
      return ChangeKind::Overlay;
    }
    return ChangeKind::None;
  }
  heading_.present = magPresent_;
  heading_.valid = magPresent_ && cal_.valid;
  if (heading_.valid) heading_.deg = magHeading(x, y, cal_, axes_, decl_);
  return ChangeKind::None;
}

ChangeKind MapApp::tick(uint32_t now) {
  if (findingGps_ && now - findStart_ > TS_GPS_FIX_TIMEOUT_MS) {
    findingGps_ = false;
    setMessage("No GPS fix");
    return screen_ == Screen::Map ? ChangeKind::Overlay : ChangeKind::None;
  }
  return ChangeKind::None;
}

bool MapApp::takeViewToSave(SavedView &out, uint32_t now, uint32_t delayMs, bool force) {
  if (!viewDirty_ && !force) return false;
  if (!force && now - viewChangedAt_ < delayMs) return false;
  viewDirty_ = false;
  out = SavedView();
  snprintf(out.pack, sizeof(out.pack), "%s", packName());
  out.u = vp_.cu;
  out.v = vp_.cv;
  out.z = (uint8_t)vp_.z;
  out.trailsOn = trailsOn_;
  out.tracking = tracking_;
  out.valid = 1;
  return true;
}

bool MapApp::takeCalibrationToSave(MagCalibration &out) {
  if (!calDirty_) return false;
  calDirty_ = false;
  out = cal_;
  return true;
}

// ---------------------------------------------------------------- prefetch
void MapApp::planPrefetch() {
  prefetchN_ = prefetchPos_ = 0;
  prefetchLeft_ = vp_.left();
  prefetchTop_ = vp_.top();
  prefetchZ_ = vp_.z;
  if (!pack_.isOpen() || !cache_) return;
  // The current view's tiles: mark them as just used (a prefetch evicts the
  // least recently used slot, so these stay), and leave room for them.
  int visible = 0;
  for (int64_t ty = prefetchTop_ >> 8; ty <= (prefetchTop_ + h_ - 1) >> 8; ty++)
    for (int64_t tx = prefetchLeft_ >> 8; tx <= (prefetchLeft_ + w_ - 1) >> 8; tx++) {
      visible++;
      const int64_t n = (int64_t)1 << vp_.z;
      if (ty >= 0 && ty < n) cache_->touch((uint32_t)vp_.z, (uint32_t)(((tx % n) + n) % n), (uint32_t)ty);
    }
  int cap = cache_->entries() - visible - 2;
  if (cap > (int)(sizeof(prefetch_) / sizeof(prefetch_[0]))) cap = (int)(sizeof(prefetch_) / sizeof(prefetch_[0]));
  if (cap <= 0) return;
  auto add = [&](int z, int64_t tx, int64_t ty) {
    const int64_t n = (int64_t)1 << z;
    if (prefetchN_ >= cap || ty < 0 || ty >= n || !pack_.hasZoom(z)) return;
    tx = ((tx % n) + n) % n;
    prefetch_[prefetchN_++] = {(uint8_t)z, (uint32_t)tx, (uint32_t)ty};
  };
  // 1. The tiles a half-screen pan in any direction would show, nearest first.
  const int64_t l = prefetchLeft_, t = prefetchTop_;
  const int64_t vx0 = l >> 8, vy0 = t >> 8, vx1 = (l + w_ - 1) >> 8, vy1 = (t + h_ - 1) >> 8;
  const int64_t ex0 = (l - w_ / 2) >> 8, ey0 = (t - h_ / 2) >> 8;
  const int64_t ex1 = (l + w_ + w_ / 2 - 1) >> 8, ey1 = (t + h_ + h_ / 2 - 1) >> 8;
  for (int ring = 1; ring <= 3; ring++)
    for (int64_t ty = ey0; ty <= ey1; ty++)
      for (int64_t tx = ex0; tx <= ex1; tx++) {
        if (tx >= vx0 && tx <= vx1 && ty >= vy0 && ty <= vy1) continue;
        int64_t ddx = tx < vx0 ? vx0 - tx : tx > vx1 ? tx - vx1 : 0;
        int64_t ddy = ty < vy0 ? vy0 - ty : ty > vy1 ? ty - vy1 : 0;
        if ((ddx > ddy ? ddx : ddy) == ring) add(vp_.z, tx, ty);
      }
  // 2. The next zoom in and out around the centre.
  for (int dir : {+1, -1}) {
    int nz = pack_.nextZoom(vp_.z, dir);
    if (nz < 0) continue;
    const int64_t cx = worldToPixel(vp_.cu, nz), cy = worldToPixel(vp_.cv, nz);
    for (int64_t ty = (cy - h_ / 2) >> 8; ty <= (cy + h_ / 2 - 1) >> 8; ty++)
      for (int64_t tx = (cx - w_ / 2) >> 8; tx <= (cx + w_ / 2 - 1) >> 8; tx++) add(nz, tx, ty);
  }
}

bool MapApp::prefetchStep(const volatile bool *abort) {
  if (screen_ != Screen::Map || !pack_.isOpen() || !cache_) return false;
  if (abort && *abort) return false;
  if (vp_.z != prefetchZ_ || vp_.left() != prefetchLeft_ || vp_.top() != prefetchTop_) planPrefetch();
  while (prefetchPos_ < prefetchN_) {
    const TileKey &k = prefetch_[prefetchPos_];
    if (cache_->contains(k.z, k.x, k.y)) {
      prefetchPos_++;
      continue;
    }
    if (cache_->prefetch(pack_, k.z, k.x, k.y, abort) == TileStatus::Aborted) return false;  // retried later
    prefetchPos_++;
    return true;
  }
  return false;
}

// ------------------------------------------------------------------ render
void MapApp::render(Canvas &c) {
  switch (screen_) {
    case Screen::Map:
      renderMap(c);
      break;
    case Screen::Menu:
      renderMap(c);
      renderMenu(c);
      break;
    case Screen::Status:
      renderStatus(c);
      break;
    case Screen::Calibrate:
      renderCalibrate(c);
      break;
  }
}

void MapApp::renderMap(Canvas &c) {
  stats_ = RenderStats();
  if (!pack_.isOpen()) {
    c.clear(kWhite);
    const char *l1 = packCount_ ? "Map pack unreadable" : "No map packs";
    const char *l2 = "Add .tpk packs: Menu > Update over WiFi (or pio run -t uploadfs over USB)";
    c.text(kFontLarge, (c.width() - Canvas::textWidth(kFontLarge, l1)) / 2, c.height() / 2 - 20, l1, kBlack);
    c.text(kFontSmall, (c.width() - Canvas::textWidth(kFontSmall, l2)) / 2, c.height() / 2 + 14, l2, kBlack);
  } else if (layer_.ready()) {
    // Basemap + trails come from the map layer (shifted on pans), in B&W for
    // Fast B&W; everything else is drawn on top every frame.
    const bool bw = displayMode_ == DisplayMode::Fast;
    layerRes_ = layer_.update(vp_, pack_, *cache_, trailsOn_ && !trails_.empty() ? &trails_ : nullptr, bw,
                              mapDetailLow_ ? kMonoLow : kMonoHigh, &stats_);
    const uint8_t *src = bw && layer_.bw() ? layer_.bw() : layer_.gray();
    memcpy(c.buffer(), src, (size_t)c.stride() * c.height());
  } else {
    layerRes_ = MapLayer::Result();
    drawBasemap(c, vp_, pack_, *cache_, &stats_);
    if (trailsOn_ && !trails_.empty()) drawTrails(c, vp_, trails_, &stats_);
  }
  if (trailsOn_ && !trails_.empty()) {
    WaypointDrawOptions wo;
    const LabelBox furniture[2] = {northArrowBox(c.width()), scaleBarBox(c.height())};
    wo.reserved = furniture;
    wo.reservedCount = 2;
    // Fast B&W shows every frame in 1 bit, where a 1 px halo is not enough on
    // the dot screen and black contours; Gray keeps the halo (it reads well).
    wo.solidBacking = displayMode_ == DisplayMode::Fast;
    if (gps_.hasFix) {
      int64_t x, y;
      vp_.toScreen(gps_.pos, x, y);
      if (vp_.onScreen(x, y, 20)) {
        wo.haveGps = true;
        wo.gpsX = (int)x;
        wo.gpsY = (int)y;
      }
    }
    drawWaypoints(c, vp_, trails_, wo);
  }
  if (gps_.hasFix) {
    int64_t x, y;
    vp_.toScreen(gps_.pos, x, y);
    if (vp_.onScreen(x, y, 20)) {
      bool moving = gps_.courseDeg >= 0 && gps_.speedKmh > 2.0f;
      bool haveHdg = moving || heading_.valid;
      float hdg = moving ? gps_.courseDeg : heading_.deg;
      drawPositionMarker(c, (int)x, (int)y, haveHdg, hdg, !gpsFresh());
      lastMarkerX_ = x;
      lastMarkerY_ = y;
    }
  }
  drawNorthArrow(c, heading_);
  drawScaleBar(c, vp_);
  StatusInfo s;
  s.batteryPct = battPct_;
  s.batteryV = battV_;
  s.charging = battCharging_;
  s.tracking = tracking_;
  s.findingGps = findingGps_;
  s.message = message_;
  drawStatusStrip(c, vp_, gps_, s, packName(), trailsOn_);
}

void MapApp::renderMenu(Canvas &c) {
  const int bw = 420, rowH = 38, bh = 64 + kMenuCount * rowH;
  const int x0 = (c.width() - bw) / 2, y0 = (c.height() - bh) / 2 - 10;
  c.fillRect(x0 - 6, y0 - 6, bw + 12, bh + 12, kWhite);
  c.rect(x0, y0, bw, bh, kBlack, 3);
  c.text(kFontLarge, x0 + 20, y0 + 36, "Menu", kBlack);
  const char *hint = "A select   B close";
  c.text(kFontSmall, x0 + bw - 20 - Canvas::textWidth(kFontSmall, hint), y0 + 34, hint, kBlack);
  for (int i = 0; i < kMenuCount; i++) {
    int ry = y0 + 52 + i * rowH;
    char buf[64];
    switch (i) {
      case 0:
        snprintf(buf, sizeof(buf), "%s: %s", kMenuItems[i], packCount_ ? packName() : "none");
        break;
      case 1:
        snprintf(buf, sizeof(buf), "%s: %s", kMenuItems[i], trailsOn_ ? "on" : "off");
        break;
      case 2:
        snprintf(buf, sizeof(buf), "%s: %s", kMenuItems[i], tracking_ ? "on" : "off");
        break;
      case kMenuDisplay:
        snprintf(buf, sizeof(buf), "%s: %s", kMenuItems[i], displayModeName(displayMode_));
        break;
      case kMenuDetail:
        snprintf(buf, sizeof(buf), "%s: %s", kMenuItems[i], mapDetailLow_ ? "Low" : "High");
        break;
      default:
        snprintf(buf, sizeof(buf), "%s", kMenuItems[i]);
    }
    // Selected row: a 2 px outline and a pointer, no black fill (a large
    // black bar over a partial refresh shows ghosts of the map in B&W).
    if (i == menuSel_) {
      c.rect(x0 + 10, ry, bw - 20, rowH - 4, kBlack, 2);
      const int my = ry + (rowH - 4) / 2;
      int px[3] = {x0 + 18, x0 + 18, x0 + 26}, py[3] = {my - 6, my + 6, my};
      c.fillPolygon(px, py, 3, kBlack);
    }
    c.text(kFontBold, x0 + 34, ry + 25, buf, kBlack);
  }
  if (message_[0]) {
    int tw = Canvas::textWidth(kFontSmall, message_);
    c.text(kFontSmall, x0 + (bw - tw) / 2, y0 + bh - 6, message_, kBlack);
  }
}

void MapApp::renderStatus(Canvas &c) {
  c.clear(kWhite);
  c.text(kFontLarge, 24, 40, "Trail Slate status", kBlack);
  c.fillRect(24, 50, c.width() - 48, 2, kBlack);
  char line[128];
  int y = 80;
  const int dy = 24;
  auto put = [&](const char *s) {
    c.text(kFontSmall, 24, y, s, kBlack);
    y += dy;
  };
  if (pack_.isOpen()) {
    const TpkHeader &h = pack_.header();
    char zooms[64] = {0};
    int n = 0;
    for (int z = 0; z < 32; z++)
      if (pack_.hasZoom(z)) n += snprintf(zooms + n, sizeof(zooms) - n, "%s%d", n ? "," : "", z);
    snprintf(line, sizeof(line), "Map pack: %s  (%u tiles, zooms %s, index in %s)", packName(), (unsigned)h.tileCount,
             zooms, pack_.indexInRam() ? "RAM" : "file");
    put(line);
    snprintf(line, sizeof(line), "Area: %.4f, %.4f to %.4f, %.4f", e7ToDeg(h.minLatE7), e7ToDeg(h.minLonE7),
             e7ToDeg(h.maxLatE7), e7ToDeg(h.maxLonE7));
    put(line);
  } else {
    put(packCount_ ? "Map pack: unreadable" : "Map pack: none in /maps");
  }
  double lat, lon;
  vp_.centreLatLon(lat, lon);
  snprintf(line, sizeof(line), "View: %.5f, %.5f  zoom %d  (%.1f m per pixel)", lat, lon, vp_.z,
           metersPerPixel(lat, vp_.z));
  put(line);
  snprintf(line, sizeof(line), "Trails: %u file(s), %u points, %u waypoints%s, %s", (unsigned)trails_.files(),
           (unsigned)trails_.points().size(), (unsigned)trails_.waypoints().size(),
           trails_.truncated() ? " (truncated)" : "", trailsOn_ ? "shown" : "hidden");
  put(line);
  if (gps_.hasFix)
    snprintf(line, sizeof(line), "GPS: %s, %u sats, %.5f, %.5f, fix %us old, %.1f km/h", gps_.powered ? "on" : "off",
             (unsigned)gps_.sats, gps_.lat, gps_.lon, (unsigned)(gps_.fixAgeMs / 1000), gps_.speedKmh);
  else
    snprintf(line, sizeof(line), "GPS: %s, no fix, %u sats%s", gps_.powered ? "on" : "off", (unsigned)gps_.sats,
             tracking_ ? ", tracking on" : "");
  put(line);
  char magLabel[32];  // "Compass", or "Compass (BMM150 0x13)" once the chip is known
  if (magPresent_ && magChip_[0]) snprintf(magLabel, sizeof(magLabel), "Compass (%s)", magChip_);
  else snprintf(magLabel, sizeof(magLabel), "Compass");
  if (!magPresent_) snprintf(line, sizeof(line), "%s: not found on I2C", magLabel);
  else if (!magAnswering_) snprintf(line, sizeof(line), "%s: no reply (retrying every few seconds)", magLabel);
  else if (!cal_.valid) snprintf(line, sizeof(line), "%s: not calibrated (Menu > Calibrate compass)", magLabel);
  else
    snprintf(line, sizeof(line), "%s: %03d deg, offsets %.0f / %.0f counts, scale %.2f / %.2f", magLabel,
             (int)lroundf(heading_.deg), cal_.offX, cal_.offY, cal_.scaleX, cal_.scaleY);
  put(line);
  if (battPct_ >= 0)
    snprintf(line, sizeof(line), "Battery: %.2f V (%d%%)%s", battV_, battPct_,
             battCharging_ ? ", charging (judged from the voltage rise)" : "");
  else snprintf(line, sizeof(line), "Battery: unknown");
  put(line);
  if (cache_) {
    snprintf(line, sizeof(line), "Tile cache: %d tiles, %u hits, %u misses", cache_->entries(), (unsigned)cache_->hits,
             (unsigned)cache_->misses);
    put(line);
  }
  if (sysInfo_[0]) put(sysInfo_);
  if (perfInfo_[0]) put(perfInfo_);
  if (fwInfo_[0]) put(fwInfo_);
  if (wifiInfo_[0]) put(wifiInfo_);
  y += 8;
  put(TS_ATTRIBUTION);
  c.text(kFontBold, 24, c.height() - 20, "A or B: back", kBlack);
}

void MapApp::renderCalibrate(Canvas &c) {
  c.clear(kWhite);
  c.text(kFontLarge, 24, 40, "Calibrate compass", kBlack);
  c.fillRect(24, 50, c.width() - 48, 2, kBlack);
  c.text(kFontSmall, 24, 90, "Hold the slate flat, away from metal and magnets,", kBlack);
  c.text(kFontSmall, 24, 114, "and turn it slowly through two full circles.", kBlack);
  char line[96];
  snprintf(line, sizeof(line), "Samples: %u   X swing: %d   Y swing: %d counts", (unsigned)calib_.samples(),
           (int)calib_.rangeX(), (int)calib_.rangeY());
  c.text(kFontBold, 24, 160, line, kBlack);
  // progress bar: the smaller swing against the target
  const int target = 2500;
  int sw = calib_.rangeX() < calib_.rangeY() ? calib_.rangeX() : calib_.rangeY();
  int pct = sw >= target ? 100 : sw * 100 / target;
  const int bx = 24, by = 190, bw = c.width() - 48, bh = 28;
  c.rect(bx, by, bw, bh, kBlack, 2);
  c.fillRect(bx + 4, by + 4, (bw - 8) * pct / 100, bh - 8, kDark);
  c.text(kFontBold, 24, 260, calib_.good() ? "Good. Press A to save." : "Keep turning...", kBlack);
  if (!magPresent_) c.text(kFontBold, 24, 300, "Compass not found on I2C: check wiring.", kBlack);
  if (message_[0]) c.text(kFontSmall, 24, 330, message_, kBlack);
  c.text(kFontBold, 24, c.height() - 20, "A: save    B: cancel", kBlack);
}

}  // namespace ts
