// Map screen drawing: basemap tiles, trails, waypoints, position marker,
// north arrow + heading, scale bar, status strip. Pure drawing, no state.
#pragma once

#include <stdint.h>

#include "canvas.h"
#include "label_layout.h"
#include "tile_cache.h"
#include "tpk.h"
#include "trails.h"
#include "viewport.h"

namespace ts {

struct GpsInfo {
  bool powered = false;
  bool hasFix = false;     // a fix has been received (maybe stale)
  WorldPt pos{0, 0};
  double lat = 0, lon = 0;
  uint8_t sats = 0;
  uint32_t fixAgeMs = 0;   // age of the last good fix
  float speedKmh = 0;
  float courseDeg = -1;    // -1 unknown
};

struct HeadingInfo {
  bool valid = false;    // sensor present and calibrated
  bool present = false;  // sensor answers; false = not wired or not found
  float deg = 0;       // clockwise from north
};

struct StatusInfo {
  int batteryPct = -1;  // -1 unknown
  float batteryV = 0;
  bool charging = false;  // a guess from the voltage trend; draws a bolt after the percent
  bool tracking = false;
  bool findingGps = false;
  const char *message = nullptr;  // transient message, replaces the right side of the strip
};

struct RenderStats {
  int tilesDrawn = 0, tilesMissing = 0, segmentsDrawn = 0;
};

// Basemap only.
void drawBasemap(Canvas &c, const Viewport &vp, TpkReader &pack, TileCache &cache, RenderStats *stats);
// Trails with halo (all halos first, then cores, so crossings stay clean).
void drawTrails(Canvas &c, const Viewport &vp, const TrailSet &trails, RenderStats *stats);
// Waypoints: markers (a small dot when the label is hidden at this zoom) and
// labels placed without overlaps (label_layout.h). Labels keep clear of the
// reserved boxes and of the GPS marker when haveGps is set.
struct WaypointDrawOptions {
  bool haveGps = false;
  int gpsX = 0, gpsY = 0;
  const LabelBox *reserved = nullptr;
  int reservedCount = 0;
  // Solid white box behind each label (Fast B&W) instead of the glyph halo
  // (Gray). The label's collision box is the backing box.
  bool solidBacking = false;
};
struct WaypointLayout {
  int index;      // into trails.waypoints()
  int x, y;       // marker centre on screen
  bool full;      // full marker (label allowed at this zoom) or small dot
  bool labelled;  // label placed
  int lx, ly;     // label text origin (baseline left)
  LabelBox box;   // label box incl. halo (when labelled)
};
// The layout drawWaypoints() uses, without drawing (tests). Returns how many
// on-screen waypoints were written to out.
int layoutWaypoints(int w, int h, const Viewport &vp, const TrailSet &trails, const WaypointDrawOptions &o,
                    WaypointLayout *out, int maxOut);
void drawWaypoints(Canvas &c, const Viewport &vp, const TrailSet &trails, const WaypointDrawOptions &o);
// Screen furniture boxes the labels keep clear of.
LabelBox northArrowBox(int screenW);
LabelBox scaleBarBox(int screenH);
// Arrow (heading known) or dot; hollow when the fix is stale.
void drawPositionMarker(Canvas &c, int x, int y, bool haveHeading, float headingDeg, bool stale);
// Top-right: north arrow (map is north up) and heading readout.
void drawNorthArrow(Canvas &c, const HeadingInfo &h);
// Bottom-left, above the status strip.
void drawScaleBar(Canvas &c, const Viewport &vp);
void drawStatusStrip(Canvas &c, const Viewport &vp, const GpsInfo &g, const StatusInfo &s, const char *packName,
                     bool trailsOn);

// "1.2 km", "350 m" for distances.
void formatDistance(double meters, char *out, int cap);
// Picks a round scale bar length (1/2/5 x 10^n m) that fits maxPx pixels.
double niceScaleMeters(double metersPerPx, int maxPx, int *px);

}  // namespace ts
