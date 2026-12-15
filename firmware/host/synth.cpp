// Synthetic test data: a small TPK1 pack with procedural topo-style tiles
// (contours, forest tint, a river, roads, village labels) around Sa Pa,
// Vietnam, plus a GPX 1.1 file with a track, a route and waypoints.
//
// The terrain is invented; only the village coordinates are roughly real.
// This exists so the firmware can be developed before the converter in
// ../../tools produces real packs. Usage:
//   synth <out_dir>        writes <out_dir>/maps/sapa_demo.tpk and
//                          <out_dir>/trails/sapa_demo.gpx

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <string>
#include <vector>

#include "canvas.h"
#include "fonts.h"
#include "mercator.h"
#include "tpk.h"

using namespace ts;

namespace {

const double kBoxMinLat = 22.270, kBoxMaxLat = 22.350, kBoxMinLon = 103.810, kBoxMaxLon = 103.900;
const int kMinZ = 12, kMaxZ = 15;

struct Place {
  const char *name;  // ASCII for the basemap label
  double lat, lon;
};
const Place kPlaces[] = {
    {"Sa Pa", 22.3364, 103.8438}, {"Cat Cat", 22.3290, 103.8330}, {"Lao Chai", 22.3060, 103.8640},
    {"Ta Van", 22.2960, 103.8820}, {"Y Linh Ho", 22.3150, 103.8350},
};

// Roads as lat/lon polylines.
const double kRoadMain[][2] = {{22.3500, 103.8300}, {22.3420, 103.8380}, {22.3364, 103.8438}, {22.3300, 103.8520},
                               {22.3180, 103.8570}, {22.3060, 103.8640}, {22.3000, 103.8740}, {22.2960, 103.8820},
                               {22.2880, 103.8950}, {22.2800, 103.9050}};
const double kRoadCat[][2] = {{22.3364, 103.8438}, {22.3340, 103.8400}, {22.3310, 103.8360}, {22.3290, 103.8330}};

// ---------------------------------------------------------------- noise
double hash2(int x, int y, int seed) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return (h & 0xFFFFFF) / (double)0xFFFFFF;
}
double smooth(double t) { return t * t * (3 - 2 * t); }
double valueNoise(double x, double y, int seed) {
  int xi = (int)floor(x), yi = (int)floor(y);
  double fx = smooth(x - xi), fy = smooth(y - yi);
  double a = hash2(xi, yi, seed), b = hash2(xi + 1, yi, seed);
  double c = hash2(xi, yi + 1, seed), d = hash2(xi + 1, yi + 1, seed);
  return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
double fbm(double x, double y, int seed, int oct) {
  double s = 0, amp = 0.5, f = 1;
  for (int i = 0; i < oct; i++) {
    s += amp * valueNoise(x * f, y * f, seed + i * 17);
    amp *= 0.5;
    f *= 2.03;
  }
  return s;
}

// Terrain height (m) at world metres (x east, y south).
double height(double mx, double my) {
  double km = 1.0 / 1000.0;
  double h = 1200 + 1400 * fbm(mx * km / 3.0, my * km / 3.0, 7, 5);
  // valley along a sinuous line (the river)
  double rx = mx * km, ry = my * km;
  double valley = fabs(ry - 0.9 * sin(rx * 0.7) - 0.25 * rx);
  h -= 500 * exp(-valley * valley / 1.2);
  return h;
}

const double kWorldM = 40075016.686;

std::vector<uint8_t> renderTile(int z, uint32_t tx, uint32_t ty) {
  std::vector<uint8_t> buf(16384, 0xFF);
  Canvas c(256, 256, buf.data());
  const double worldPx = 256.0 * (1 << z);
  const double mPerPx = kWorldM / worldPx;
  // Anchor the noise so the valley passes through the pack.
  WorldPt anchor = latLonToWorld(22.31, 103.85);
  const double ax = anchor.u / 4294967296.0 * kWorldM, ay = anchor.v / 4294967296.0 * kWorldM;
  const double interval = z >= 15 ? 20 : z >= 14 ? 40 : z >= 13 ? 80 : 160;
  std::vector<double> hrow((257) * (257));
  for (int y = 0; y <= 256; y++)
    for (int x = 0; x <= 256; x++) {
      double mx = ((tx * 256.0 + x) * mPerPx) - ax, my = ((ty * 256.0 + y) * mPerPx) - ay;
      hrow[y * 257 + x] = height(mx, my);
    }
  for (int y = 0; y < 256; y++)
    for (int x = 0; x < 256; x++) {
      double mx = ((tx * 256.0 + x) * mPerPx) - ax, my = ((ty * 256.0 + y) * mPerPx) - ay;
      double h = hrow[y * 257 + x];
      uint8_t v = kWhite;
      // forest tint (light gray) on mid slopes
      double forest = fbm(mx / 900.0, my / 900.0, 99, 3);
      if (forest > 0.55 && h > 900) v = kLight;
      // river: lowest band
      double rx = mx / 1000.0, ry = my / 1000.0;
      double valley = fabs(ry - 0.9 * sin(rx * 0.7) - 0.25 * rx);
      double riverW = 0.025 + 0.01 * z / 15.0;
      if (valley < riverW) v = kDark;
      // contours
      int b0 = (int)floor(h / interval);
      int b1 = (int)floor(hrow[y * 257 + x + 1] / interval);
      int b2 = (int)floor(hrow[(y + 1) * 257 + x] / interval);
      if (b0 != b1 || b0 != b2) {
        int top = b0 > b1 ? b0 : b1;
        top = top > b2 ? top : b2;
        v = (top % 5 == 0) ? kBlack : kDark;
      }
      c.set(x, y, v);
    }
  // vector features in tile-local pixels
  auto toTile = [&](double lat, double lon, int &px, int &py) {
    WorldPt p = latLonToWorld(lat, lon);
    px = (int)(worldToPixel(p.u, z) - (int64_t)tx * 256);
    py = (int)(worldToPixel(p.v, z) - (int64_t)ty * 256);
  };
  auto road = [&](const double (*pts)[2], int n, int r) {
    for (int pass = 0; pass < 2; pass++)
      for (int i = 0; i + 1 < n; i++) {
        int x0, y0, x1, y1;
        toTile(pts[i][0], pts[i][1], x0, y0);
        toTile(pts[i + 1][0], pts[i + 1][1], x1, y1);
        if (pass == 0) c.thickLine(x0, y0, x1, y1, r + 1, kBlack);
        else c.thickLine(x0, y0, x1, y1, r - 1 > 0 ? r - 1 : 0, kWhite);
      }
  };
  int roadR = z >= 15 ? 3 : z >= 14 ? 2 : 1;
  road(kRoadMain, sizeof(kRoadMain) / sizeof(kRoadMain[0]), roadR);
  if (z >= 13) road(kRoadCat, sizeof(kRoadCat) / sizeof(kRoadCat[0]), roadR > 1 ? roadR - 1 : 1);
  if (z >= 13) {
    for (const Place &p : kPlaces) {
      int px, py;
      toTile(p.lat, p.lon, px, py);
      c.fillRect(px - 3, py - 3, 7, 7, kBlack);
      const TsFont *f = z >= 14 ? kFontLarge : kFontSmall;
      int tw = Canvas::textWidth(f, p.name);
      c.textHalo(f, px - tw / 2, py - 10, p.name, kDark, kWhite, 2);
    }
  }
  return buf;
}

const char *kGpx =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!-- synthetic demo trails for the Trail Slate host renderer -->\n"
    "<gpx version=\"1.1\" creator=\"trail-slate synth\" xmlns=\"http://www.topografix.com/GPX/1/1\"\n"
    "     xmlns:gpxx=\"http://www.garmin.com/xmlschemas/GpxExtensions/v3\">\n"
    "  <metadata><name>Sa Pa demo</name></metadata>\n"
    "  <wpt lat=\"22.3364\" lon=\"103.8438\"><ele>1560</ele><name>Sa Pa</name></wpt>\n"
    "  <wpt lat=\"22.3290\" lon=\"103.8330\"><name>C\xC3\xA1t C\xC3\xA1t</name><sym>Flag</sym></wpt>\n"
    "  <wpt lat=\"22.3060\" lon=\"103.8640\"><name>Lao Ch\xE1\xBA\xA3i</name></wpt>\n"
    "  <wpt lat=\"22.2960\" lon=\"103.8820\"><name>T\xE1\xBA\xA3 Van homestay</name></wpt>\n"
    "  <wpt lat=\"22.3215\" lon=\"103.8505\"><name>Viewpoint &amp; tea</name>"
    "<extensions><gpxx:WaypointExtension><gpxx:Proximity>10</gpxx:Proximity></gpxx:WaypointExtension></extensions></wpt>\n";

}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: synth <out_dir>\n");
    return 2;
  }
  std::string out = argv[1];
  mkdir(out.c_str(), 0755);
  mkdir((out + "/maps").c_str(), 0755);
  mkdir((out + "/trails").c_str(), 0755);

  std::vector<TpkTileIn> tiles;
  for (int z = kMinZ; z <= kMaxZ; z++) {
    uint32_t x0, y0, x1, y1;
    tileForLatLon(kBoxMaxLat, kBoxMinLon, z, x0, y0);
    tileForLatLon(kBoxMinLat, kBoxMaxLon, z, x1, y1);
    for (uint32_t x = x0; x <= x1; x++)
      for (uint32_t y = y0; y <= y1; y++) tiles.push_back({(uint32_t)z, x, y, renderTile(z, x, y)});
  }
  size_t n = tiles.size();
  std::vector<uint8_t> pack =
      buildTpk(tiles, kCompRLU, degToE7(kBoxMinLat), degToE7(kBoxMinLon), degToE7(kBoxMaxLat), degToE7(kBoxMaxLon));
  std::string tp = out + "/maps/sapa_demo.tpk";
  FILE *f = fopen(tp.c_str(), "wb");
  if (!f) return 1;
  fwrite(pack.data(), 1, pack.size(), f);
  fclose(f);
  printf("%s: %zu tiles, %zu bytes (%.1f%% of raw)\n", tp.c_str(), n, pack.size(),
         100.0 * pack.size() / (n * 16384.0));

  // GPX: a wandering trek through the waypoints, a short route, waypoints.
  std::string gpx = kGpx;
  const double legs[][2] = {{22.3364, 103.8438}, {22.3330, 103.8380}, {22.3290, 103.8330}, {22.3240, 103.8390},
                            {22.3215, 103.8505}, {22.3150, 103.8570}, {22.3060, 103.8640}, {22.3010, 103.8720},
                            {22.2960, 103.8820}};
  gpx += "  <trk><name>Sa Pa to Ta Van trek</name><trkseg>\n";
  char line[160];
  int nl = sizeof(legs) / sizeof(legs[0]);
  for (int i = 0; i + 1 < nl; i++) {
    for (int k = 0; k < 40; k++) {
      double t = k / 40.0;
      double lat = legs[i][0] + (legs[i + 1][0] - legs[i][0]) * t + 0.0006 * sin((i * 40 + k) * 0.45);
      double lon = legs[i][1] + (legs[i + 1][1] - legs[i][1]) * t + 0.0006 * cos((i * 40 + k) * 0.31);
      snprintf(line, sizeof(line), "    <trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%d</ele></trkpt>\n", lat, lon,
               1500 - i * 40);
      gpx += line;
    }
  }
  snprintf(line, sizeof(line), "    <trkpt lat=\"%.6f\" lon=\"%.6f\"/>\n", legs[nl - 1][0], legs[nl - 1][1]);
  gpx += line;
  gpx += "  </trkseg></trk>\n";
  gpx +=
      "  <rte><name>Ham Rong loop</name>\n"
      "    <rtept lat=\"22.3364\" lon=\"103.8438\"/><rtept lat=\"22.3400\" lon=\"103.8480\"/>\n"
      "    <rtept lat=\"22.3430\" lon=\"103.8460\"/><rtept lat=\"22.3420\" lon=\"103.8410\"/>\n"
      "    <rtept lat=\"22.3364\" lon=\"103.8438\"/>\n"
      "  </rte>\n</gpx>\n";
  std::string gp = out + "/trails/sapa_demo.gpx";
  f = fopen(gp.c_str(), "wb");
  if (!f) return 1;
  fwrite(gpx.data(), 1, gpx.size(), f);
  fclose(f);
  printf("%s: %zu bytes\n", gp.c_str(), gpx.size());
  return 0;
}
