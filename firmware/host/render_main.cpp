// Host renderer: drives the real map core (lib/mapcore) against a directory
// that stands in for the device's LittleFS (<root>/maps/*.tpk,
// <root>/trails/*.gpx) and writes PNGs of the screens.
//
//   render --root DIR --out DIR                  the standard scene set
//   render --root DIR --out DIR --keys "A A R +B" one custom run, key by key
//
// Options:
//   --gps LAT,LON      give the app a fresh GPS fix (default: a point on the demo trek, if any)
//   --heading DEG      compass heading for the marker and readout
//   --pack NAME        start on this pack file (e.g. bavi.tpk)
//   --detail low|high  Fast B&W map detail (default low)
//   --nolayer          no map layer (every frame draws the whole map)
//   --charging         show the charging bolt in the status strip
//   --gray             start in Gray display mode (default: Fast B&W); only changes the printed refresh kinds
//   --mono             also write the 1-bit version of every frame (mapTo1bpp: what the panel shows in
//                      Fast B&W mode and on Gray mode partials)
//   --center LAT,LON --zoom Z [--name NAME]
//                      render just that one map view to OUT/NAME.png (default "view")
// Keys: U D L R A B, prefix + for a long press (+A = centre on GPS, +B = menu).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "app.h"
#include "ts_config.h"
#include "dither.h"
#include "host_io.h"
#include "png.h"
#include "update_logic.h"

using namespace ts;

namespace {

struct Ctx {
  std::string out;
  bool mono = false;
  std::vector<uint8_t> fb, fb1, layerGray, layerBw;
  RefreshPolicy policy{TS_DISPLAY_GRAY4 != 0, TS_PARTIALS_BEFORE_FULL, TS_GRAY_SETTLE_MS};
  uint32_t now = 1000;
};

const char *refreshName(RefreshKind k) {
  switch (k) {
    case RefreshKind::None:
      return "none";
    case RefreshKind::FastSettle:
      return "strong full (B&W)";
    case RefreshKind::Partial1:
      return "partial 1-bit";
    case RefreshKind::Full1:
      return "full 1-bit";
    case RefreshKind::FullGray:
      return "full 4-gray";
    case RefreshKind::FastPartial:
      return "fast partial (B&W)";
    case RefreshKind::FastFull:
      return "fast full (B&W)";
  }
  return "?";
}

void save(Ctx &cx, MapApp &app, const std::string &name) {
  Canvas c(TS_SCREEN_W, TS_SCREEN_H, cx.fb.data());
  app.render(c);
  std::string p = cx.out + "/" + name + ".png";
  writePngGray(p, TS_SCREEN_W, TS_SCREEN_H, 2, cx.fb.data(), TS_SCREEN_W / 4);
  const RenderStats &s = app.lastStats();
  printf("  wrote %s  (tiles %d, missing %d, trail segments %d)\n", p.c_str(), s.tilesDrawn, s.tilesMissing,
         s.segmentsDrawn);
  if (cx.mono) {
    // Fast B&W frames are already black and white (packTo1bpp is what the
    // device sends); Gray mode partials convert the gray frame.
    if (app.displayMode() == DisplayMode::Fast) packTo1bpp(cx.fb.data(), TS_SCREEN_W, TS_SCREEN_H, cx.fb1.data());
    else mapTo1bpp(cx.fb.data(), TS_SCREEN_W, TS_SCREEN_H, cx.fb1.data());
    std::string pm = cx.out + "/" + name + "_mono.png";
    writePngGray(pm, TS_SCREEN_W, TS_SCREEN_H, 1, cx.fb1.data(), TS_SCREEN_W / 8);
    printf("  wrote %s\n", pm.c_str());
  }
}

// The update-mode screen (src/update_mode.cpp draws the same thing).
void saveUpdateScreen(Ctx &cx, UpdateScreenInfo::Mode mode, bool joined, const std::string &name) {
  UpdateScreenInfo si;
  si.mode = mode;
  snprintf(si.version, sizeof(si.version), "%s", TS_FW_VERSION);
  snprintf(si.build, sizeof(si.build), "Dec  6 2026 18:05:12");
  snprintf(si.ssid, sizeof(si.ssid), "trail-slate-0ABC");
  snprintf(si.password, sizeof(si.password), "lanterns");
  snprintf(si.user, sizeof(si.user), "%s", TS_UPDATE_USER);
  snprintf(si.apUrl, sizeof(si.apUrl), "http://192.168.4.1");
  if (joined) {
    snprintf(si.netSsid, sizeof(si.netSsid), "Home");
    snprintf(si.netUrl, sizeof(si.netUrl), "http://192.168.1.23");
    snprintf(si.mdnsUrl, sizeof(si.mdnsUrl), "http://%s.local", TS_UPDATE_MDNS_NAME);
  }
  snprintf(si.status, sizeof(si.status), "%s",
           mode == UpdateScreenInfo::Mode::Trial ? "hold UP + DOWN, then Keep" : "receiving firmware 43%");
  si.minutesLeft = mode == UpdateScreenInfo::Mode::Trial ? 9 : -1;
  si.battV = 3.92f;
  si.battPct = 62;
  Canvas c(TS_SCREEN_W, TS_SCREEN_H, cx.fb.data());
  renderUpdateScreen(c, si);
  std::string p = cx.out + "/" + name + ".png";
  writePngGray(p, TS_SCREEN_W, TS_SCREEN_H, 2, cx.fb.data(), TS_SCREEN_W / 4);
  printf("  wrote %s\n", p.c_str());
}

void press(Ctx &cx, MapApp &app, const char *tok) {
  bool lng = tok[0] == '+';
  char k = lng ? tok[1] : tok[0];
  Button b;
  switch (k) {
    case 'U':
      b = Button::Up;
      break;
    case 'D':
      b = Button::Down;
      break;
    case 'L':
      b = Button::Left;
      break;
    case 'R':
      b = Button::Right;
      break;
    case 'A':
      b = Button::A;
      break;
    case 'B':
      b = Button::B;
      break;
    default:
      fprintf(stderr, "unknown key %s\n", tok);
      return;
  }
  cx.now += 3000;
  // As on the device since 1.3.0: a press reports Short at once, and a long
  // one Long as well 0.7 s later.
  ChangeKind ch = app.onButton(b, Press::Short, cx.now);
  if (lng) {
    ChangeKind c2 = app.onButton(b, Press::Long, cx.now + 700);
    if ((uint8_t)c2 > (uint8_t)ch) ch = c2;
  }
  DisplayMode dm;
  if (app.takeDisplayModeChange(dm)) cx.policy.setMode(dm);  // as src/main.cpp does
  RefreshKind r = cx.policy.onChange(ch, cx.now);
  printf("  key %-3s -> refresh: %s\n", tok, refreshName(r));
}

}  // namespace

int main(int argc, char **argv) {
  bool charging = false;
  std::string root = "build/fsroot", keys, packName;
  Ctx cx;
  cx.out = "build/out";
  double gpsLat = 1000, gpsLon = 0, heading = -1;
  double viewLat = 1000, viewLon = 0;
  int viewZoom = -1;
  bool grayMode = !TS_DISPLAY_DEFAULT_FAST;
  bool detailLow = true, useLayer = true;
  std::string viewName = "view";
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> const char * { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--root") root = next();
    else if (a == "--out") cx.out = next();
    else if (a == "--keys") keys = next();
    else if (a == "--pack") packName = next();
    else if (a == "--mono") cx.mono = true;
    else if (a == "--charging") charging = true;
    else if (a == "--gray") grayMode = true;
    else if (a == "--detail") detailLow = std::string(next()) != "high";
    else if (a == "--nolayer") useLayer = false;
    else if (a == "--heading") heading = atof(next());
    else if (a == "--zoom") viewZoom = atoi(next());
    else if (a == "--name") viewName = next();
    else if (a == "--center") {
      const char *s = next();
      if (sscanf(s, "%lf,%lf", &viewLat, &viewLon) != 2) viewLat = 1000;
    } else if (a == "--gps") {
      const char *s = next();
      if (sscanf(s, "%lf,%lf", &gpsLat, &gpsLon) != 2) gpsLat = 1000;
    } else {
      fprintf(stderr, "unknown option %s (see the comment at the top of host/render_main.cpp)\n", a.c_str());
      return 2;
    }
  }
  std::string mk = "mkdir -p '" + cx.out + "'";
  if (system(mk.c_str()) != 0) return 1;
  cx.fb.resize(TS_SCREEN_W * TS_SCREEN_H / 4);
  cx.fb1.resize(TS_SCREEN_W * TS_SCREEN_H / 8);

  DirHost host(root);
  TileCache cache;
  cache.init(TS_TILE_CACHE_ENTRIES, malloc, free);
  MapApp app(TS_SCREEN_W, TS_SCREEN_H);
  SavedView sv;
  if (!packName.empty()) {
    snprintf(sv.pack, sizeof(sv.pack), "%s", packName.c_str());
    sv.valid = 1;
    sv.z = 255;  // no saved zoom: fit the pack
  }
  app.begin(host, cache, packName.empty() ? nullptr : &sv, nullptr);
  app.setDisplayMode(grayMode ? DisplayMode::Gray : DisplayMode::Fast, TS_DISPLAY_GRAY4 != 0);
  app.setMapDetailLow(detailLow);
  cx.layerGray.resize(TS_SCREEN_W * TS_SCREEN_H / 4);
  cx.layerBw.resize(TS_SCREEN_W * TS_SCREEN_H / 4);
  if (useLayer) app.setLayerBuffers(cx.layerGray.data(), cx.layerBw.data());
  cx.policy.setMode(app.displayMode());
  cx.policy.setFastParams(
      FastParams{TS_FAST_CLEAN_QUIET_MS, TS_FAST_MAX_PARTIALS, TS_FAST_CLEAN_QUIET_MAX_MS});
  app.setBattery(3.92f, 78, charging);
  app.setMagPresent(true);
  app.setSystemInfo("Host render harness (4-gray PNG; _mono files show the 1-bit fallback)");
  printf("root %s: %d pack(s), using '%s'; trails: %u points, %u waypoints\n", root.c_str(), app.packCount(),
         app.packName(), (unsigned)app.trails().points().size(), (unsigned)app.trails().waypoints().size());

  // GPS fix: explicit, else the 3rd waypoint of the demo trails, else the view centre.
  GpsInfo g;
  g.powered = true;
  g.hasFix = true;
  g.sats = 9;
  g.fixAgeMs = 4000;
  if (gpsLat < 999) {
    g.lat = gpsLat;
    g.lon = gpsLon;
  } else if (app.trails().waypoints().size() >= 3) {
    double la, lo;
    const WorldPt &p = app.trails().waypoints()[2].p;
    worldToLatLon(p.u, p.v, la, lo);
    // a bit up the trail from the waypoint
    g.lat = la + 0.0035;
    g.lon = lo - 0.004;
  } else {
    app.viewport().centreLatLon(g.lat, g.lon);
  }
  g.pos = latLonToWorld(g.lat, g.lon);
  HeadingInfo hd;
  hd.valid = heading >= 0;
  hd.deg = heading >= 0 ? (float)heading : 0.0f;

  if (viewZoom >= 0) {
    if (viewLat < 999) {
      WorldPt c = latLonToWorld(viewLat, viewLon);
      app.viewport().cu = c.u;
      app.viewport().cv = c.v;
    }
    app.viewport().setZoom(viewZoom);
    app.setGpsForRender(g);
    if (hd.valid) app.setHeading(hd);
    save(cx, app, viewName);
    return 0;
  }

  if (!keys.empty()) {
    app.setGpsForRender(g);
    if (hd.valid) app.setHeading(hd);
    char *buf = strdup(keys.c_str());
    for (char *t = strtok(buf, " ,"); t; t = strtok(nullptr, " ,")) press(cx, app, t);
    free(buf);
    save(cx, app, "custom");
    return 0;
  }

  // ---- standard scene set
  printf("scene 01: overview (pack fitted)\n");
  cx.policy.onChange(ChangeKind::Screen, cx.now);
  save(cx, app, "01_overview");

  printf("scene 02: zoom in twice\n");
  press(cx, app, "A");
  press(cx, app, "A");
  save(cx, app, "02_zoomed");

  printf("scene 03: pan right then down\n");
  press(cx, app, "R");
  press(cx, app, "D");
  save(cx, app, "03_panned");

  printf("scene 04: GPS fix + compass heading, centred with long A\n");
  app.onGps(g, cx.now);
  hd.valid = true;
  hd.deg = heading >= 0 ? (float)heading : 125.0f;
  app.setHeading(hd);
  press(cx, app, "+A");
  save(cx, app, "04_gps_heading");

  printf("scene 05: stale fix, no heading (hollow dot)\n");
  {
    GpsInfo st = g;
    st.fixAgeMs = 10 * 60 * 1000;
    app.setGpsForRender(st);
    app.setHeading(HeadingInfo());
    save(cx, app, "05_stale_no_heading");
    app.setGpsForRender(g);
    app.setHeading(hd);
  }

  printf("scene 06: menu (long B)\n");
  press(cx, app, "+B");
  press(cx, app, "D");
  save(cx, app, "06_menu");

  printf("scene 07: status screen\n");
  press(cx, app, "D");
  press(cx, app, "D");
  press(cx, app, "D");
  press(cx, app, "A");
  save(cx, app, "07_status");
  press(cx, app, "B");

  printf("scene 08: compass calibration\n");
  press(cx, app, "U");
  press(cx, app, "A");
  for (int i = 0; i < 40; i++) {
    double a = i * 0.16;
    app.onMagRaw((int32_t)(800 + 4200 * cos(a)), (int32_t)(-300 + 3900 * sin(a)), 9000, cx.now + i * 100);
  }
  save(cx, app, "08_calibrate");
  press(cx, app, "B");

  printf("scene 09: edge of the pack (missing tiles hatched), zoomed out once\n");
  press(cx, app, "B");
  press(cx, app, "+L");
  press(cx, app, "+L");
  press(cx, app, "+U");
  save(cx, app, "09_edge_missing");

  printf("scene 10: trails hidden via the menu\n");
  app.fitViewToPack();
  press(cx, app, "+B");
  press(cx, app, "D");
  press(cx, app, "A");
  press(cx, app, "B");
  save(cx, app, "10_trails_off");

  printf("scene 11-12: update over WiFi (menu entry, joined to a network), new firmware on trial\n");
  saveUpdateScreen(cx, UpdateScreenInfo::Mode::Menu, true, "11_update_mode");
  saveUpdateScreen(cx, UpdateScreenInfo::Mode::Trial, false, "12_update_trial");

  printf("cache: %d entries, %u hits, %u misses\n", cache.entries(), (unsigned)cache.hits, (unsigned)cache.misses);
  return 0;
}
