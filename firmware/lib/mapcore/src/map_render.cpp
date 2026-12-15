#include "map_render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ts_config.h"
#include "compass_math.h"
#include "fonts.h"
#include "label_layout.h"

namespace ts {

namespace {

// Liang-Barsky clip of a segment against a rectangle (with margin). int64 in,
// int out; false if nothing is left.
bool clipSegment(int64_t x0, int64_t y0, int64_t x1, int64_t y1, int64_t xmin, int64_t ymin, int64_t xmax,
                 int64_t ymax, int &ox0, int &oy0, int &ox1, int &oy1) {
  double t0 = 0, t1 = 1;
  double dx = (double)(x1 - x0), dy = (double)(y1 - y0);
  double p[4] = {-dx, dx, -dy, dy};
  double q[4] = {(double)(x0 - xmin), (double)(xmax - x0), (double)(y0 - ymin), (double)(ymax - y0)};
  for (int i = 0; i < 4; i++) {
    if (p[i] == 0) {
      if (q[i] < 0) return false;
    } else {
      double t = q[i] / p[i];
      if (p[i] < 0) {
        if (t > t1) return false;
        if (t > t0) t0 = t;
      } else {
        if (t < t0) return false;
        if (t < t1) t1 = t;
      }
    }
  }
  ox0 = (int)lround(x0 + t0 * dx);
  oy0 = (int)lround(y0 + t0 * dy);
  ox1 = (int)lround(x0 + t1 * dx);
  oy1 = (int)lround(y0 + t1 * dy);
  return true;
}

void trailPass(Canvas &c, const Viewport &vp, const TrailSet &t, int radius, uint8_t color, RenderStats *stats) {
  const auto &pts = t.points();
  const auto &segs = t.segmentStarts();
  const int m = radius + 2;
  for (size_t s = 0; s < segs.size(); s++) {
    uint32_t a = segs[s];
    uint32_t b = s + 1 < segs.size() ? segs[s + 1] : (uint32_t)pts.size();
    if (b <= a) continue;
    int64_t px, py;
    vp.toScreen(pts[a], px, py);
    if (b - a == 1) {
      if (vp.onScreen(px, py, m)) c.fillCircle((int)px, (int)py, radius + 1, color);
      continue;
    }
    for (uint32_t i = a + 1; i < b; i++) {
      int64_t qx, qy;
      vp.toScreen(pts[i], qx, qy);
      // Skip points that land on the same pixel (dense tracks at low zoom).
      if (qx == px && qy == py && i + 1 < b) continue;
      int x0, y0, x1, y1;
      // Clip only against a box far outside the screen: a clipped segment
      // starts its line at a different pixel, so clipping to the screen (or
      // to a strip, map_layer.cpp) would draw it slightly differently from
      // one frame to the next. Only segments over kFar px long are clipped.
      const int kFar = 4096;
      if (clipSegment(px, py, qx, qy, -kFar, -kFar, c.width() + kFar, c.height() + kFar, x0, y0, x1, y1)) {
        c.thickLine(x0, y0, x1, y1, radius, color);
        if (stats) stats->segmentsDrawn++;
      }
      px = qx;
      py = qy;
    }
  }
}

void waypointMarker(Canvas &c, int x, int y) {
  c.fillCircle(x, y, 7, kWhite);
  c.fillCircle(x, y, 5, kBlack);
  c.fillCircle(x, y, 2, kWhite);
}

// Waypoint whose label is hidden at this zoom: a small dot, so the place is
// still marked without crowding the map.
void waypointDot(Canvas &c, int x, int y) {
  c.fillCircle(x, y, 3, kWhite);
  c.fillCircle(x, y, 2, kBlack);
}

LabelBox boxAround(int x, int y, int r) {
  LabelBox b;
  b.x0 = (int16_t)(x - r);
  b.y0 = (int16_t)(y - r);
  b.x1 = (int16_t)(x + r + 1);
  b.y1 = (int16_t)(y + r + 1);
  return b;
}

// Depth of descenders below the baseline ('g' is the deepest in these fonts).
int fontDescent(const TsFont *f) {
  const TsGlyph &g = f->glyph['g' - f->first];
  int d = g.height + g.yOffset;
  return d > 0 ? d : 0;
}

}  // namespace

void drawBasemap(Canvas &c, const Viewport &vp, TpkReader &pack, TileCache &cache, RenderStats *stats) {
  const int64_t left = vp.left(), top = vp.top();
  const int64_t worldTiles = (int64_t)1 << vp.z;
  // Only the tiles under the clip rectangle (a pan redraws just a strip).
  int64_t tx0 = (left + c.clipX0()) >> 8, ty0 = (top + c.clipY0()) >> 8;  // arithmetic shift floors negatives
  int64_t tx1 = (left + c.clipX1() - 1) >> 8, ty1 = (top + c.clipY1() - 1) >> 8;
  if (c.clipX1() <= c.clipX0() || c.clipY1() <= c.clipY0()) return;
  for (int64_t ty = ty0; ty <= ty1; ty++) {
    for (int64_t tx = tx0; tx <= tx1; tx++) {
      int sx = (int)(tx * 256 - left), sy = (int)(ty * 256 - top);
      if (ty < 0 || ty >= worldTiles) {
        c.hatchRect(sx, sy, 256, 256);
        if (stats) stats->tilesMissing++;
        continue;
      }
      int64_t wx = ((tx % worldTiles) + worldTiles) % worldTiles;
      TileStatus st;
      const uint8_t *tile = cache.get(pack, (uint32_t)vp.z, (uint32_t)wx, (uint32_t)ty, &st);
      if (tile) {
        c.blitTile(tile, sx, sy);
        if (stats) stats->tilesDrawn++;
      } else {
        c.hatchRect(sx, sy, 256, 256);
        if (stats) stats->tilesMissing++;
      }
    }
  }
}

void drawTrails(Canvas &c, const Viewport &vp, const TrailSet &t, RenderStats *stats) {
  trailPass(c, vp, t, TS_TRAIL_RADIUS + TS_TRAIL_HALO, kWhite, nullptr);
  trailPass(c, vp, t, TS_TRAIL_RADIUS, kBlack, stats);
}

int layoutWaypoints(int w, int h, const Viewport &vp, const TrailSet &t, const WaypointDrawOptions &o,
                    WaypointLayout *out, int maxOut) {
  static LabelPlacer placer(0, 0, 0);  // 2 KB: static, off the loop task's stack
  placer.reset(w, h, TS_LABEL_GAP);
  const uint8_t minRank = labelMinRank(vp.z);
  const auto &wp = t.waypoints();
  // Screen furniture labels keep clear of (drawn on top of the map later).
  for (int i = 0; i < o.reservedCount; i++) placer.reserve(o.reserved[i]);
  if (o.haveGps) placer.reserve(boxAround(o.gpsX, o.gpsY, 26));
  // Markers first, so no label covers another waypoint.
  int n = 0;
  for (size_t i = 0; i < wp.size() && n < maxOut; i++) {
    int64_t x, y;
    vp.toScreen(wp[i].p, x, y);
    if (!vp.onScreen(x, y, 8)) continue;
    WaypointLayout &L = out[n++];
    L.index = (int)i;
    L.x = (int)x;
    L.y = (int)y;
    L.full = wp[i].rank >= minRank;
    L.labelled = false;
    L.lx = L.ly = 0;
    placer.reserve(boxAround(L.x, L.y, L.full ? 7 : 3));
  }
  // Labels, most important first: rank, then distance to the anchor (GPS
  // marker if shown, else the screen centre). Insertion sort: n is small.
  const int ax = o.haveGps ? o.gpsX : w / 2, ay = o.haveGps ? o.gpsY : h / 2;
  static int order[TS_MAX_WAYPOINTS];
  int m = 0;
  for (int k = 0; k < n && m < TS_MAX_WAYPOINTS; k++)
    if (out[k].full && wp[out[k].index].name[0]) order[m++] = k;
  auto before = [&](int a, int b) {
    uint8_t ra = wp[out[a].index].rank, rb = wp[out[b].index].rank;
    if (ra != rb) return ra > rb;
    int64_t da = (int64_t)(out[a].x - ax) * (out[a].x - ax) + (int64_t)(out[a].y - ay) * (out[a].y - ay);
    int64_t db = (int64_t)(out[b].x - ax) * (out[b].x - ax) + (int64_t)(out[b].y - ay) * (out[b].y - ay);
    if (da != db) return da < db;
    return out[a].index < out[b].index;
  };
  for (int i = 1; i < m; i++)
    for (int j = i; j > 0 && before(order[j], order[j - 1]); j--) {
      int tmp = order[j];
      order[j] = order[j - 1];
      order[j - 1] = tmp;
    }
  const int capH = Canvas::capHeight(kFontLabel), desc = fontDescent(kFontLabel);
  // The box is exactly what gets painted white: the halo, or the solid backing.
  const int pad = o.solidBacking ? TS_LABEL_BACKING_PAD : TS_LABEL_HALO;
  for (int i = 0; i < m; i++) {
    WaypointLayout &L = out[order[i]];
    const int tw = Canvas::textWidth(kFontLabel, wp[L.index].name);
    for (int pos = 0; pos < kLabelPositions; pos++) {
      int lx, ly;
      LabelBox b = labelCandidate(pos, L.x, L.y, tw, capH, desc, pad, lx, ly);
      if (placer.tryPlace(b)) {
        L.labelled = true;
        L.lx = lx;
        L.ly = ly;
        L.box = b;
        break;
      }
    }
  }
  return n;
}

void drawWaypoints(Canvas &c, const Viewport &vp, const TrailSet &t, const WaypointDrawOptions &o) {
  static WaypointLayout lay[TS_MAX_WAYPOINTS];
  const int n = layoutWaypoints(c.width(), c.height(), vp, t, o, lay, TS_MAX_WAYPOINTS);
  for (int i = 0; i < n; i++) {
    if (lay[i].full) waypointMarker(c, lay[i].x, lay[i].y);
    else waypointDot(c, lay[i].x, lay[i].y);
  }
  // Labels after all markers (they never overlap a marker anyway).
  for (int i = 0; i < n; i++) {
    if (!lay[i].labelled) continue;
    const char *name = t.waypoints()[lay[i].index].name;
    if (o.solidBacking) {
      // 1-bit frames: a solid white box, so no dots or lines run through the letters.
      const LabelBox &b = lay[i].box;
      c.fillRect(b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0, kWhite);
      c.text(kFontLabel, lay[i].lx, lay[i].ly, name, kBlack);
    } else {
      c.textHalo(kFontLabel, lay[i].lx, lay[i].ly, name, kBlack, kWhite, TS_LABEL_HALO);
    }
  }
}

LabelBox northArrowBox(int w) {
  LabelBox b;  // ring, "N" above it and the heading readout below
  b.x0 = (int16_t)(w - 110);
  b.y0 = 0;
  b.x1 = (int16_t)w;
  b.y1 = 100;
  return b;
}

LabelBox scaleBarBox(int h) {
  LabelBox b;  // bar + distance text (at most 160 px + 60 px of text)
  b.x0 = 0;
  b.y0 = (int16_t)(h - TS_STATUS_STRIP_H - 40);
  b.x1 = 240;
  b.y1 = (int16_t)h;
  return b;
}

void drawPositionMarker(Canvas &c, int x, int y, bool haveHeading, float hdg, bool stale) {
  if (!haveHeading) {
    c.fillCircle(x, y, 12, kWhite);
    c.fillCircle(x, y, 9, kBlack);
    c.fillCircle(x, y, stale ? 6 : 3, kWhite);
    return;
  }
  // Arrow: tip 18 px ahead, tail notch, rotated by heading (clockwise from up).
  const float a = hdg * 0.0174532925f;
  const float sn = sinf(a), cs = cosf(a);
  auto rot = [&](float px, float py, int &ox, int &oy) {
    // screen y grows down; heading 0 points up
    ox = x + (int)lroundf(px * cs - py * sn);
    oy = y + (int)lroundf(px * sn + py * cs);
  };
  const float shape[4][2] = {{0, -18}, {12, 13}, {0, 6}, {-12, 13}};
  const float halo[4][2] = {{0, -24}, {17, 17}, {0, 10}, {-17, 17}};
  int xs[4], ys[4];
  for (int i = 0; i < 4; i++) rot(halo[i][0], halo[i][1], xs[i], ys[i]);
  c.fillPolygon(xs, ys, 4, kWhite);
  for (int i = 0; i < 4; i++) rot(shape[i][0], shape[i][1], xs[i], ys[i]);
  c.fillPolygon(xs, ys, 4, kBlack);
  if (stale) {
    const float inner[4][2] = {{0, -10}, {6, 8}, {0, 4}, {-6, 8}};
    for (int i = 0; i < 4; i++) rot(inner[i][0], inner[i][1], xs[i], ys[i]);
    c.fillPolygon(xs, ys, 4, kWhite);
  }
}

void drawNorthArrow(Canvas &c, const HeadingInfo &h) {
  const int cx = c.width() - 40, cy = 44;
  c.fillCircle(cx, cy, 30, kWhite);
  c.circle(cx, cy, 30, kBlack);
  c.circle(cx, cy, 29, kBlack);
  // north half black, south half white with outline
  int nx[3] = {cx, cx + 9, cx - 9}, ny[3] = {cy - 24, cy, cy};
  c.fillPolygon(nx, ny, 3, kBlack);
  int sx[3] = {cx, cx + 9, cx - 9}, sy[3] = {cy + 24, cy, cy};
  c.fillPolygon(sx, sy, 3, kWhite);
  c.line(cx, cy + 24, cx + 9, cy, kBlack);
  c.line(cx, cy + 24, cx - 9, cy, kBlack);
  c.line(cx - 9, cy, cx + 9, cy, kBlack);
  int nw = Canvas::textWidth(kFontBold, "N");
  c.textHalo(kFontBold, cx - nw / 2, cy - 33, "N", kBlack, kWhite, 2);
  // heading tick on the ring
  char buf[24];
  if (h.valid) {
    float a = h.deg * 0.0174532925f;
    int ex = cx + (int)lroundf(30 * sinf(a)), ey = cy - (int)lroundf(30 * cosf(a));
    c.fillCircle(ex, ey, 5, kWhite);
    c.fillCircle(ex, ey, 3, kBlack);
    snprintf(buf, sizeof(buf), "%03d\xB0 %s", (int)lroundf(h.deg) % 360, compassPoint(h.deg));
  } else {
    snprintf(buf, sizeof(buf), h.present ? "calibrate" : "no compass");
  }
  int tw = Canvas::textWidth(kFontSmall, buf);
  c.textHalo(kFontSmall, cx - tw / 2 > c.width() - tw - 4 ? c.width() - tw - 4 : cx - tw / 2, cy + 50, buf, kBlack,
             kWhite, 2);
}

double niceScaleMeters(double mpp, int maxPx, int *px) {
  double maxM = mpp * maxPx;
  double p = pow(10.0, floor(log10(maxM)));
  double best = p;
  const double steps[3] = {5, 2, 1};
  for (double s : steps)
    if (s * p <= maxM) {
      best = s * p;
      break;
    }
  if (px) *px = (int)lround(best / mpp);
  return best;
}

void formatDistance(double m, char *out, int cap) {
  if (m >= 1000) {
    double km = m / 1000.0;
    if (fabs(km - lround(km)) < 1e-6) snprintf(out, cap, "%ld km", lround(km));
    else snprintf(out, cap, "%.1f km", km);
  } else {
    snprintf(out, cap, "%ld m", lround(m));
  }
}

void drawScaleBar(Canvas &c, const Viewport &vp) {
  double lat, lon;
  vp.centreLatLon(lat, lon);
  int px = 0;
  double m = niceScaleMeters(metersPerPixel(lat, vp.z), 160, &px);
  const int x = 12, y = c.height() - TS_STATUS_STRIP_H - 14;
  c.fillRect(x - 4, y - 22, px + 8 + 60, 30, kWhite);
  c.fillRect(x, y, px, 5, kBlack);
  c.fillRect(x, y - 6, 3, 11, kBlack);
  c.fillRect(x + px - 3, y - 6, 3, 11, kBlack);
  c.fillRect(x + px / 2 - 1, y - 3, 2, 3, kBlack);
  char buf[24];
  formatDistance(m, buf, sizeof(buf));
  c.text(kFontSmall, x + px + 8, y + 5, buf, kBlack);
}

void drawStatusStrip(Canvas &c, const Viewport &vp, const GpsInfo &g, const StatusInfo &s, const char *packName,
                     bool trailsOn) {
  const int h = TS_STATUS_STRIP_H, y0 = c.height() - h;
  c.fillRect(0, y0, c.width(), h, kWhite);
  c.fillRect(0, y0, c.width(), 2, kBlack);
  const int base = y0 + h - 7;
  char buf[64];
  int x = 8;
  // battery icon + percent
  c.rect(x, base - 12, 24, 13, kBlack, 2);
  c.fillRect(x + 24, base - 8, 3, 5, kBlack);
  if (s.batteryPct >= 0) {
    int fill = (20 * s.batteryPct + 50) / 100;
    c.fillRect(x + 2, base - 10, fill, 9, kBlack);
    snprintf(buf, sizeof(buf), "%d%%", s.batteryPct);
  } else {
    snprintf(buf, sizeof(buf), "--");
  }
  x = c.text(kFontSmall, x + 32, base, buf, kBlack);
  if (s.charging && s.batteryPct >= 0) {
    // small lightning bolt, 8 x 14 px, three pixels thick
    const int bx = x + 5, by = base - 13;
    for (int d = 0; d < 3; d++) {
      c.line(bx + 5 + d, by, bx + d, by + 7, kBlack);
      c.line(bx + d, by + 7, bx + 5 + d, by + 6, kBlack);
      c.line(bx + 5 + d, by + 6, bx + d, by + 13, kBlack);
    }
    x = bx + 8;
  }
  x += 18;
  // GPS
  if (s.findingGps && !(g.hasFix && g.fixAgeMs < TS_GPS_STALE_MS)) {
    snprintf(buf, sizeof(buf), "GPS: searching (%u sats)", (unsigned)g.sats);
  } else if (!g.powered && !g.hasFix) {
    snprintf(buf, sizeof(buf), "GPS off");
  } else if (!g.hasFix) {
    snprintf(buf, sizeof(buf), "GPS: no fix (%u sats)", (unsigned)g.sats);
  } else {
    uint32_t age = g.fixAgeMs / 1000;
    if (age < 60) snprintf(buf, sizeof(buf), "GPS %u sats, %us ago", (unsigned)g.sats, (unsigned)age);
    else if (age < 3600) snprintf(buf, sizeof(buf), "GPS %u sats, %um ago", (unsigned)g.sats, (unsigned)(age / 60));
    else snprintf(buf, sizeof(buf), "GPS fix %uh old", (unsigned)(age / 3600));
  }
  x = c.text(kFontSmall, x, base, buf, kBlack) + 18;
  if (s.tracking) x = c.text(kFontBold, x, base, "TRK", kBlack) + 18;
  // right side: message, or zoom + pack
  if (s.message && s.message[0]) {
    int tw = Canvas::textWidth(kFontBold, s.message);
    c.text(kFontBold, c.width() - 8 - tw, base, s.message, kBlack);
  } else {
    snprintf(buf, sizeof(buf), "%s%s  z%d", packName ? packName : "", trailsOn ? "" : " (trails off)", vp.z);
    int tw = Canvas::textWidth(kFontSmall, buf);
    c.text(kFontSmall, c.width() - 8 - tw, base, buf, kBlack);
  }
}

}  // namespace ts
