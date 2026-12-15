// Unit tests for the map core. No framework: CHECK prints failures and the
// process exits non-zero if any failed. Run with `make -C host test`.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "charge_trend.h"
#include "app.h"
#include "bmm150_math.h"
#include "compass_gate.h"
#include "compass_math.h"
#include "dither.h"
#include "gpx.h"
#include "label_layout.h"
#include "map_layer.h"
#include "map_render.h"
#include "mercator.h"
#include "nmea.h"
#include "refresh_policy.h"
#include "tile_cache.h"
#include "tile_codec.h"
#include "tpk.h"
#include "trails.h"
#include "update_logic.h"
#include "viewport.h"
#include "wake_plan.h"
#include "host_io.h"

using namespace ts;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                \
  do {                                                             \
    if (cond) g_pass++;                                            \
    else {                                                         \
      g_fail++;                                                    \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
    }                                                              \
  } while (0)
#define NEAR(a, b, eps) CHECK(fabs((double)(a) - (double)(b)) <= (eps))

// ------------------------------------------------------------- projection
static void testMercator() {
  WorldPt p = latLonToWorld(0, 0);
  CHECK(p.u == 0x80000000u);
  CHECK(p.v == 0x80000000u);
  uint32_t x, y;
  // Well-known tiles
  tileForLatLon(51.5074, -0.1278, 10, x, y);  // London
  CHECK(x == 511 && y == 340);
  tileForLatLon(21.0285, 105.8542, 12, x, y);  // Hanoi
  CHECK(x == 3252 && y == 1803);
  tileForLatLon(-33.8688, 151.2093, 14, x, y);  // Sydney
  CHECK(x == 15073 && y == 9831);
  tileForLatLon(10, 10, 0, x, y);
  CHECK(x == 0 && y == 0);
  // Round trip
  const double pts[][2] = {{22.3364, 103.8438}, {-45.0, -170.0}, {85.0, 179.9}, {0.000001, -0.000001}};
  for (auto &q : pts) {
    WorldPt w = latLonToWorld(q[0], q[1]);
    double la, lo;
    worldToLatLon(w.u, w.v, la, lo);
    NEAR(la, q[0], 1e-6);
    NEAR(lo, q[1], 1e-6);
  }
  // Clamping at the poles
  WorldPt np = latLonToWorld(89.9, 0);
  CHECK(np.v == 0);
  // tileOrigin is the inverse of tileForLatLon at the NW corner
  double la, lo;
  tileOrigin(10, 511, 340, la, lo);
  tileForLatLon(la - 1e-7, lo + 1e-7, 10, x, y);
  CHECK(x == 511 && y == 340);
  // Resolution
  NEAR(metersPerPixel(0, 0), 156543.034, 0.01);
  NEAR(metersPerPixel(60, 10), 156543.034 * 0.5 / 1024, 0.01);
  CHECK(worldToPixel(0x80000000u, 1) == 256);
  CHECK(pixelToWorld(256, 1) == 0x80000000u);
}

static void testViewport() {
  Viewport vp;
  vp.w = 800;
  vp.h = 480;
  vp.z = 14;
  vp.setCentreLatLon(22.3364, 103.8438);
  int64_t x, y;
  vp.toScreen(vp.cu, vp.cv, x, y);
  CHECK(x == 400 && y == 240);
  WorldPt c = vp.fromScreen(400, 240);
  vp.toScreen(c, x, y);
  CHECK(x == 400 && y == 240);
  uint32_t ou = vp.cu;
  vp.panPixels(400, 0);
  vp.toScreen(ou, vp.cv, x, y);
  CHECK(x == 0);
  vp.panPixels(-400, 0);
  CHECK(vp.cu == ou);
  // Clamped at the north edge
  vp.cv = 100;
  vp.panPixels(0, -10000);
  CHECK(vp.cv == 0);
  // Antimeridian: a point just east of 180 shows right of a centre just west of it
  vp.setCentreLatLon(0, 179.999);
  WorldPt e = latLonToWorld(0, -179.999);
  vp.toScreen(e, x, y);
  CHECK(x > 400 && x < 500);
}

// ------------------------------------------------------------------ codec
static void testRluWorkedExample() {
  // FORMAT.md section 4
  const uint8_t payload[] = {0xBD, 0xFF, 0x00, 0x1B, 0xFF, 0x7F, 0x00, 0xBF, 0x40, 0x3F, 0xFF};
  std::vector<uint8_t> out(16384, 0);
  MemSource src(payload, sizeof(payload));
  CHECK(decodeTile(kCompRLU, src, out.data()));
  CHECK(src.consumed() == sizeof(payload));
  bool ok = true;
  for (int i = 0; i < 16384; i++) {
    uint8_t want = (i == 64 || i == 128) ? 0x1B : 0xFF;
    if (out[i] != want) ok = false;
  }
  CHECK(ok);
  // all white
  const uint8_t white[] = {0xBF, 0x00, 0x40, 0xFF};
  MemSource s2(white, sizeof(white));
  CHECK(decodeTile(kCompRLU, s2, out.data()));
  CHECK(out[0] == 0xFF && out[16383] == 0xFF);
}

static void testRluCorrupt() {
  std::vector<uint8_t> out(16384);
  const uint8_t upFirst[] = {0xC0};  // UP before a row exists
  MemSource a(upFirst, 1);
  CHECK(!decodeTile(kCompRLU, a, out.data()));
  const uint8_t overrun[] = {0xBF, 0x01, 0x40, 0x00};  // 16385 bytes
  MemSource b(overrun, sizeof(overrun));
  CHECK(!decodeTile(kCompRLU, b, out.data()));
  const uint8_t truncated[] = {0xBF, 0x00, 0x20, 0x00};  // only 8192
  MemSource c(truncated, sizeof(truncated));
  CHECK(!decodeTile(kCompRLU, c, out.data()));
  const uint8_t zeroLen[] = {0xBF, 0x00, 0x00, 0x00};
  MemSource d(zeroLen, sizeof(zeroLen));
  CHECK(!decodeTile(kCompRLU, d, out.data()));
  CHECK(!decodeTile(7, d, out.data()));  // unknown compression id
}

static std::vector<uint8_t> patternTile(int seed) {
  std::vector<uint8_t> t(16384);
  uint32_t s = 12345u + seed;
  for (int i = 0; i < 16384; i++) {
    int row = i / 64;
    s = s * 1103515245u + 12345u;
    uint8_t v;
    if (row % 7 == 0) v = (uint8_t)(s >> 24);         // noisy rows (literals)
    else if (row % 3 == 0) v = (uint8_t)(i / 9);      // short runs
    else if (row > 0 && row % 2 == 0) v = t[i - 64];  // repeated rows (UP)
    else v = 0xFF;
    t[i] = v;
  }
  return t;
}

static void testRluRoundTrip() {
  std::vector<uint8_t> enc(kTileMaxPayload), dec(16384);
  for (int seed = 0; seed < 6; seed++) {
    std::vector<uint8_t> t = patternTile(seed);
    if (seed == 4) std::fill(t.begin(), t.end(), 0x00);
    size_t n = rluEncode(t.data(), enc.data(), enc.size());
    CHECK(n > 0 && n <= kTileMaxPayload);
    MemSource src(enc.data(), (uint32_t)n);
    CHECK(decodeTile(kCompRLU, src, dec.data()));
    CHECK(src.consumed() == n);
    CHECK(dec == t);
  }
  // incompressible worst case stays within 16384 + 128
  std::vector<uint8_t> t(16384);
  uint32_t s = 99;
  for (auto &b : t) {
    s = s * 1664525u + 1013904223u;
    b = (uint8_t)(s >> 24);
  }
  size_t n = rluEncode(t.data(), enc.data(), enc.size());
  CHECK(n > 0 && n <= 16384 + 128);
  MemSource src(enc.data(), (uint32_t)n);
  CHECK(decodeTile(kCompRLU, src, dec.data()) && dec == t);
}

// ------------------------------------------------------------ pack reader
static std::vector<uint8_t> solidTile(uint8_t v) { return std::vector<uint8_t>(16384, v); }

static void testTpk(uint8_t comp, uint32_t ramLimit) {
  std::vector<TpkTileIn> tiles;
  // deliberately unsorted; buildTpk sorts. z13 missing (gap), duplicates share storage.
  tiles.push_back({14, 100, 200, patternTile(1)});
  tiles.push_back({12, 25, 50, solidTile(0x55)});
  tiles.push_back({14, 100, 201, solidTile(0xFF)});
  tiles.push_back({14, 101, 200, solidTile(0xFF)});
  tiles.push_back({15, 7, 9, patternTile(2)});
  tiles.push_back({14, 99, 300, solidTile(0xAA)});
  std::vector<uint8_t> bytes = buildTpk(tiles, comp, 10, 20, 30, 40);
  MemFile *mf = new MemFile(bytes);
  TpkReader r;
  CHECK(r.open(mf, ramLimit) == TpkOpenError::None);
  CHECK(r.indexInRam() == (ramLimit >= 6 * 16));
  CHECK(r.header().tileCount == 6);
  CHECK(r.header().minZoom == 12 && r.header().maxZoom == 15);
  CHECK(r.header().compression == comp);
  CHECK(r.header().minLatE7 == 10 && r.header().maxLonE7 == 40);
  CHECK(r.hasZoom(12) && !r.hasZoom(13) && r.hasZoom(14) && r.hasZoom(15) && !r.hasZoom(16));
  CHECK(r.nextZoom(12, +1) == 14);
  CHECK(r.nextZoom(14, -1) == 12);
  CHECK(r.nextZoom(15, +1) == -1);
  std::vector<uint8_t> out(16384);
  CHECK(r.readTile(14, 100, 200, out.data()) == TileStatus::Ok && out == patternTile(1));
  CHECK(r.readTile(15, 7, 9, out.data()) == TileStatus::Ok && out == patternTile(2));
  CHECK(r.readTile(12, 25, 50, out.data()) == TileStatus::Ok && out == solidTile(0x55));
  CHECK(r.readTile(14, 101, 200, out.data()) == TileStatus::Ok && out == solidTile(0xFF));
  CHECK(r.readTile(14, 99, 300, out.data()) == TileStatus::Ok && out == solidTile(0xAA));
  CHECK(r.readTile(14, 100, 202, out.data()) == TileStatus::Missing);
  CHECK(r.readTile(13, 50, 100, out.data()) == TileStatus::Missing);
  CHECK(r.readTile(0, 0, 0, out.data()) == TileStatus::Missing);
  CHECK(r.readTile(20, 0xFFFFFFFF, 0xFFFFFFFF, out.data()) == TileStatus::Missing);
  uint32_t o1, o2;
  CHECK(r.find(14, 100, 201, &o1) && r.find(14, 101, 200, &o2) && o1 == o2);  // dedup
}

static void testTpkBad() {
  std::vector<uint8_t> good = buildTpk({{10, 1, 1, solidTile(0xFF)}}, kCompRLU, 0, 0, 0, 0);
  TpkReader r;
  {
    auto b = good;
    b[0] = 'X';
    CHECK(r.open(new MemFile(b), 1 << 20) == TpkOpenError::BadMagic);
  }
  {
    auto b = good;
    b[4] = 2;
    CHECK(r.open(new MemFile(b), 1 << 20) == TpkOpenError::BadVersion);
  }
  {
    auto b = good;
    b[8] = 9;
    CHECK(r.open(new MemFile(b), 1 << 20) == TpkOpenError::Unsupported);
  }
  {
    auto b = good;
    b[12] = 200;  // tile_count past the end of the file
    CHECK(r.open(new MemFile(b), 1 << 20) == TpkOpenError::Truncated);
  }
  {
    std::vector<uint8_t> b(good.begin(), good.begin() + 20);
    CHECK(r.open(new MemFile(b), 1 << 20) == TpkOpenError::Io);
  }
  {
    // payload length pointing past the end -> corrupt, not a crash
    auto b = good;
    uint32_t off = b[32 + 12] | (b[32 + 13] << 8);
    b[off] = 0xFF;
    b[off + 1] = 0xFF;
    CHECK(r.open(new MemFile(b), 1 << 20) == TpkOpenError::None);
    std::vector<uint8_t> out(16384);
    CHECK(r.readTile(10, 1, 1, out.data()) == TileStatus::Corrupt);
  }
}

static void testTpkFileSearchReads() {
  // With the index on file, a lookup costs about log2(n) entry reads.
  std::vector<TpkTileIn> tiles;
  for (uint32_t x = 0; x < 32; x++)
    for (uint32_t y = 0; y < 32; y++) tiles.push_back({15, x, y, solidTile((uint8_t)(x * 32 + y))});
  std::vector<uint8_t> bytes = buildTpk(tiles, kCompRLU, 0, 0, 0, 0);
  MemFile *mf = new MemFile(bytes);
  TpkReader r;
  CHECK(r.open(mf, 0) == TpkOpenError::None);
  CHECK(!r.indexInRam());
  uint32_t before = mf->reads;
  uint32_t off;
  CHECK(r.find(15, 17, 23, &off));
  CHECK(mf->reads - before <= 12);
  std::vector<uint8_t> out(16384);
  CHECK(r.readTile(15, 17, 23, out.data()) == TileStatus::Ok && out[100] == (uint8_t)(17 * 32 + 23));
}

static void testTileCache() {
  std::vector<TpkTileIn> tiles;
  for (uint32_t x = 0; x < 10; x++) tiles.push_back({12, x, 0, solidTile((uint8_t)x)});
  TpkReader r;
  r.open(new MemFile(buildTpk(tiles, kCompRLU, 0, 0, 0, 0)), 1 << 20);
  TileCache c;
  CHECK(c.init(4, malloc, free));
  TileStatus st;
  const uint8_t *t = c.get(r, 12, 3, 0, &st);
  CHECK(t && st == TileStatus::Ok && t[0] == 3);
  c.get(r, 12, 3, 0, &st);
  CHECK(c.hits == 1 && c.misses == 1);
  CHECK(c.get(r, 12, 99, 0, &st) == nullptr && st == TileStatus::Missing);
  c.get(r, 12, 99, 0, &st);  // missing is cached too
  CHECK(c.hits == 2);
  for (uint32_t x = 4; x < 8; x++) c.get(r, 12, x, 0, &st);  // evicts the LRU entries
  uint32_t m = c.misses;
  t = c.get(r, 12, 7, 0, &st);
  CHECK(c.misses == m && t[5] == 7);
  t = c.get(r, 12, 3, 0, &st);
  CHECK(c.misses == m + 1 && t[5] == 3);
}

// -------------------------------------------------------------------- GPX
struct Rec : GpxSink {
  std::vector<std::string> ev;
  std::vector<std::string> kinds;  // one per waypoint
  void onSegmentStart(GpxPointKind k) override { ev.push_back(k == GpxPointKind::Track ? "seg:trk" : "seg:rte"); }
  void onPoint(GpxPointKind k, double lat, double lon) override {
    char b[64];
    snprintf(b, sizeof(b), "%s:%.4f,%.4f", k == GpxPointKind::Track ? "trkpt" : "rtept", lat, lon);
    ev.push_back(b);
  }
  void onWaypoint(double lat, double lon, const char *name, const char *kind) override {
    char b[160];
    snprintf(b, sizeof(b), "wpt:%.4f,%.4f:%s", lat, lon, name);
    ev.push_back(b);
    kinds.push_back(kind);
  }
};

static const char *kGpxSample =
    "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE gpx [ <!ENTITY x \"y\"> ]>\n"
    "<!-- a comment with <trkpt lat=\"1\" lon=\"1\"/> inside -->\n"
    "<gpx:gpx version=\"1.1\" xmlns:gpx=\"http://www.topografix.com/GPX/1/1\">\n"
    " <gpx:metadata><gpx:name>Meta name is not a waypoint</gpx:name></gpx:metadata>\n"
    " <gpx:wpt lon='103.5' lat='22.25'><gpx:name>Caf&#233; &amp; <![CDATA[<View>]]></gpx:name></gpx:wpt>\n"
    " <gpx:wpt lat=\"10\" lon=\"20\"/>\n"
    " <gpx:trk><gpx:name>Track</gpx:name>\n"
    "  <gpx:trkseg>\n"
    "   <gpx:trkpt lat=\"1.5\" lon=\"2.5\"><gpx:ele>10</gpx:ele><gpx:time>2026-01-01T00:00:00Z</gpx:time></gpx:trkpt>\n"
    "   <gpx:trkpt lat = \"1.6\"   lon=\"2.6\" />\n"
    "   <gpx:trkpt lat=\"bad\" lon=\"2.7\"/>\n"
    "   <gpx:trkpt lat=\"95\" lon=\"2.7\"/>\n"
    "   <gpx:extensions><gpx:trkpt lat=\"9\" lon=\"9\"/><ns3:TrackPointExtension><ns3:hr>120</ns3:hr>"
    "</ns3:TrackPointExtension></gpx:extensions>\n"
    "  </gpx:trkseg>\n"
    "  <gpx:trkseg><gpx:trkpt lat=\"-1\" lon=\"-2\"></gpx:trkpt></gpx:trkseg>\n"
    " </gpx:trk>\n"
    " <gpx:rte><gpx:name>R</gpx:name><gpx:rtept lat=\"5\" lon=\"6\"/><gpx:rtept lat=\"5.1\" lon=\"6.1\"/></gpx:rte>\n"
    " <gpx:trkpt lat=\"7\" lon=\"7\"/>\n"  // stray point outside trkseg: ignored
    "</gpx:gpx>\n";

static void checkGpxEvents(const Rec &r) {
  std::vector<std::string> want = {"wpt:22.2500,103.5000:Caf\xC3\xA9 & <View>",
                                   "wpt:10.0000,20.0000:",
                                   "seg:trk",
                                   "trkpt:1.5000,2.5000",
                                   "trkpt:1.6000,2.6000",
                                   "seg:trk",
                                   "trkpt:-1.0000,-2.0000",
                                   "seg:rte",
                                   "rtept:5.0000,6.0000",
                                   "rtept:5.1000,6.1000"};
  CHECK(r.ev.size() == want.size());
  for (size_t i = 0; i < want.size() && i < r.ev.size(); i++) {
    if (r.ev[i] != want[i]) printf("  gpx event %zu: got '%s' want '%s'\n", i, r.ev[i].c_str(), want[i].c_str());
    CHECK(r.ev[i] == want[i]);
  }
}

static void testGpx() {
  {
    Rec r;
    GpxParser p(r);
    p.feed(kGpxSample, strlen(kGpxSample));
    checkGpxEvents(r);
    CHECK(p.points() == 5);
    CHECK(p.waypoints() == 2);
    CHECK(p.badPoints() == 2);
  }
  {
    // byte by byte gives the same result
    Rec r;
    GpxParser p(r);
    for (const char *c = kGpxSample; *c; c++) p.feed(*c);
    checkGpxEvents(r);
  }
  {
    // TrailSet: projected storage, folded names
    TrailSet t;
    t.loadGpxText(kGpxSample, (uint32_t)strlen(kGpxSample));
    CHECK(t.points().size() == 4);         // the single-point second trkseg is dropped
    CHECK(t.segmentStarts().size() == 2);  // first trkseg, rte
    CHECK(t.waypoints().size() == 2);
    CHECK(!strcmp(t.waypoints()[0].name, "Cafe & <View>"));
  }
  {
    TrailSet t(3, 1);  // limits
    t.loadGpxText(kGpxSample, (uint32_t)strlen(kGpxSample));
    CHECK(t.truncated());
    CHECK(t.points().size() <= 3);
    CHECK(t.waypoints().size() == 1);
  }
  {
    // Waypoint kind: <type>, <sym>, <desc> joined; <name> unaffected; none -> ""
    const char *g =
        "<gpx><wpt lat='1' lon='2'><ele>5</ele><name>Nui Den</name><desc>peak</desc></wpt>"
        "<wpt lat='1' lon='2'><type>Camp&amp;site</type><name>A</name><sym>Campground</sym></wpt>"
        "<wpt lat='1' lon='2'><name>Mine</name></wpt>"
        "<wpt lat='1' lon='2'><name>Long</name><desc>0123456789012345678901234567890123456789"
        "0123456789</desc></wpt>"
        "<trk><desc>not a waypoint</desc></trk></gpx>";
    Rec r;
    GpxParser p(r);
    for (const char *c = g; *c; c++) p.feed(*c);
    CHECK(r.kinds.size() == 4);
    if (r.kinds.size() == 4) {
      CHECK(r.kinds[0] == "peak");
      CHECK(r.kinds[1] == "Camp&site Campground");
      CHECK(r.kinds[2] == "");
      CHECK(r.kinds[3].size() == (size_t)GpxParser::kKindMax);  // truncated, no overflow
    }
    CHECK(r.ev.size() >= 2 && r.ev[0] == "wpt:1.0000,2.0000:Nui Den" && r.ev[1] == "wpt:1.0000,2.0000:A");
    TrailSet t;
    t.loadGpxText(g, (uint32_t)strlen(g));
    CHECK(t.waypoints().size() == 4);
    if (t.waypoints().size() == 4) {
      CHECK(t.waypoints()[0].rank == kRankMajor);
      CHECK(t.waypoints()[1].rank == kRankMinor);
      CHECK(t.waypoints()[2].rank == kRankNormal);
    }
  }
}

static void testFold() {
  char out[64];
  foldToAscii("\xC4\x90\xC3\xA0 L\xE1\xBA\xA1t", out, sizeof(out));  // Đà Lạt
  CHECK(!strcmp(out, "Da Lat"));
  foldToAscii("Ph\xC6\xB0\xE1\xBB\x9D\x6E\x67", out, sizeof(out));  // Phường
  CHECK(!strcmp(out, "Phuong"));
  foldToAscii("M\xC3\xBCnchen \xE2\x80\x93 Z\xC3\xBCrich", out, sizeof(out));
  CHECK(!strcmp(out, "Munchen - Zurich"));
  foldToAscii("\xE6\x9D\xB1\xE4\xBA\xAC", out, sizeof(out));  // CJK -> ??
  CHECK(!strcmp(out, "??"));
  foldToAscii("abcdefghij", out, 5);
  CHECK(!strcmp(out, "abcd"));
}

// ------------------------------------------------------------------- NMEA
static void testNmea() {
  char buf[64];
  size_t n = nmeaBuild("PCAS03,1,0,0,0,1,0,0,0,0,0,,,0,0", buf, sizeof(buf));
  CHECK(n > 0 && buf[0] == '$' && !strcmp(buf + n - 2, "\r\n"));
  NmeaParser p;
  const char *s =
      "$GNGGA,083000.000,2220.1840,N,10350.6280,E,1,08,1.2,1560.3,M,0.0,M,,*49\r\n"
      "$GNRMC,083000.000,A,2220.1840,N,10350.6280,E,1.50,87.30,251126,,,A*43\r\n";
  // Fix the checksums so the sample does not depend on hand-computed values.
  std::string fixed;
  for (const char *line = s; *line;) {
    const char *end = strstr(line, "\r\n");
    std::string body(line + 1, strchr(line, '*'));
    char out[128];
    nmeaBuild(body.c_str(), out, sizeof(out));
    fixed += out;
    line = end + 2;
  }
  int updates = 0;
  for (char c : fixed) updates += p.feed(c) ? 1 : 0;
  CHECK(updates == 2);
  const GpsFix &f = p.fix();
  CHECK(f.valid);
  NEAR(f.lat, 22 + 20.1840 / 60, 1e-7);
  NEAR(f.lon, 103 + 50.6280 / 60, 1e-7);
  CHECK(f.sats == 8);
  NEAR(f.hdop, 1.2, 1e-4);
  NEAR(f.speedKmh, 1.5 * 1.852, 1e-3);
  NEAR(f.courseDeg, 87.3, 1e-3);
  CHECK(f.hh == 8 && f.mm == 30 && f.year == 2026 && f.month == 11 && f.day == 25);
  // bad checksum ignored
  NmeaParser q;
  const char *bad = "$GPGGA,083000.000,2220.1840,N,10350.6280,E,1,08,1.2,1560.3,M,0.0,M,,*00\r\n";
  for (const char *c = bad; *c; c++) q.feed(*c);
  CHECK(!q.fix().valid && q.fix().badChecksums == 1);
  // no fix: RMC status V
  NmeaParser v;
  nmeaBuild("GPRMC,083000.000,V,,,,,,,251126,,,N", buf, sizeof(buf));
  for (char *c = buf; *c; c++) v.feed(*c);
  CHECK(!v.fix().valid && v.fix().sentences == 1);
  double d;
  CHECK(nmeaParseCoord("4807.038", 'S', d));
  NEAR(d, -(48 + 7.038 / 60), 1e-9);
  CHECK(!nmeaParseCoord("", 'N', d));
}

// ---------------------------------------------------------------- compass
static void testCompass() {
  MagCalibrator cal;
  // A device turning flat in a 4000-count horizontal field with a hard-iron
  // offset of (+1500, -800) and a slightly squashed Y axis.
  for (int i = 0; i < 72; i++) {
    double a = i * 5 * M_PI / 180;
    cal.add((int32_t)(1500 + 4000 * cos(a)), (int32_t)(-800 + 3600 * sin(a)), 5000);
  }
  CHECK(cal.good());
  MagCalibration c = cal.result();
  CHECK(c.valid);
  NEAR(c.offX, 1500, 2);
  NEAR(c.offY, -800, 2);
  MagAxisMap axes;
  // Facing north: field along +X
  NEAR(magHeading(1500 + 4000, -800, c, axes, 0), 0, 0.5);
  // Facing east: north is to the left (-Y with Y pointing right)
  NEAR(magHeading(1500, -800 - 3600, c, axes, 0), 90, 0.5);
  NEAR(magHeading(1500 - 4000, -800, c, axes, 0), 180, 0.5);
  NEAR(magHeading(1500, -800 + 3600, c, axes, 0), 270, 0.5);
  NEAR(magHeading(1500 + 4000, -800, c, axes, -1.5f), 358.5, 0.5);
  CHECK(!strcmp(compassPoint(0), "N") && !strcmp(compassPoint(350), "N") && !strcmp(compassPoint(100), "E") &&
        !strcmp(compassPoint(225), "SW"));
  MagCalibrator few;
  few.add(0, 0, 0);
  CHECK(!few.good() && !few.result().valid);
}

// ---------------------------------------------------------------- BMM150
// Bosch BMM150_SensorAPI v2.0.0 integer compensate_x() and compensate_z()
// (the non-float branch of bmm150.c), copied here only to cross-check the
// float versions the firmware uses: the two are independent Bosch codings of
// the same formula, and the integer one truncates to whole microtesla.
static int16_t boschIntX(int16_t mag_data_x, uint16_t data_rhall, const Bmm150Trim &t) {
  int16_t retval;
  uint16_t process_comp_x0 = 0;
  if (mag_data_x == kBmm150OverflowXY) return INT16_MIN;
  if (data_rhall != 0) process_comp_x0 = data_rhall;
  else if (t.dig_xyz1 != 0) process_comp_x0 = t.dig_xyz1;
  if (process_comp_x0 == 0) return INT16_MIN;
  int32_t process_comp_x1 = ((int32_t)t.dig_xyz1) * 16384;
  uint16_t process_comp_x2 = ((uint16_t)(process_comp_x1 / process_comp_x0)) - ((uint16_t)0x4000);
  retval = ((int16_t)process_comp_x2);
  int32_t process_comp_x3 = (((int32_t)retval) * ((int32_t)retval));
  int32_t process_comp_x4 = (((int32_t)t.dig_xy2) * (process_comp_x3 / 128));
  int32_t process_comp_x5 = (int32_t)(((int16_t)t.dig_xy1) * 128);
  int32_t process_comp_x6 = ((int32_t)retval) * process_comp_x5;
  int32_t process_comp_x7 = (((process_comp_x4 + process_comp_x6) / 512) + ((int32_t)0x100000));
  int32_t process_comp_x8 = ((int32_t)(((int16_t)t.dig_x2) + ((int16_t)0xA0)));
  int32_t process_comp_x9 = ((process_comp_x7 * process_comp_x8) / 4096);
  int32_t process_comp_x10 = ((int32_t)mag_data_x) * process_comp_x9;
  retval = ((int16_t)(process_comp_x10 / 8192));
  retval = (retval + (((int16_t)t.dig_x1) * 8)) / 16;
  return retval;
}

static int16_t boschIntZ(int16_t mag_data_z, uint16_t data_rhall, const Bmm150Trim &t) {
  if (mag_data_z == kBmm150OverflowZ) return INT16_MIN;
  if (!(t.dig_z2 != 0 && t.dig_z1 != 0 && data_rhall != 0 && t.dig_xyz1 != 0)) return INT16_MIN;
  int16_t process_comp_z0 = ((int16_t)data_rhall) - ((int16_t)t.dig_xyz1);
  int32_t process_comp_z1 = (((int32_t)t.dig_z3) * ((int32_t)(process_comp_z0))) / 4;
  int32_t process_comp_z2 = (((int32_t)(mag_data_z - t.dig_z4)) * 32768);
  int32_t process_comp_z3 = ((int32_t)t.dig_z1) * (((int16_t)data_rhall) * 2);
  int16_t process_comp_z4 = (int16_t)((process_comp_z3 + (32768)) / 65536);
  int32_t retval = ((process_comp_z2 - process_comp_z1) / (t.dig_z2 + process_comp_z4));
  if (retval > 32767) retval = 32767;
  else if (retval < -32767) retval = -32767;
  return (int16_t)(retval / 16);
}

static void testBmm150() {
  // Register unpacking (datasheet layout: X/Y LSB bits 7:3, Z LSB bits 7:1,
  // RHALL LSB bits 7:2, data ready 0x48 bit 0). X = 321 = 10 * 32 + 1, with
  // the low "fixed 0" / self-test bits of 0x42 set to prove they are masked;
  // Y = -1; Z = 200 = 1 * 128 + 72; RHALL = 6000 = 93 * 64 + 48.
  const uint8_t d1[8] = {0x0F, 0x0A, 0xF8, 0xFF, 0x90, 0x01, 0xC1, 0x5D};
  Bmm150Raw r = bmm150Unpack(d1);
  CHECK(r.x == 321 && r.y == -1 && r.z == 200 && r.rhall == 6000 && r.drdy);
  // Extremes: X = -4096 and Z = -16384 are Bosch's overflow markers, Y = +4095
  // the largest 13 bit value, RHALL = 16383 the largest 14 bit value.
  const uint8_t d2[8] = {0x00, 0x80, 0xF8, 0x7F, 0x00, 0x80, 0xFC, 0xFF};
  r = bmm150Unpack(d2);
  CHECK(r.x == kBmm150OverflowXY && r.y == 4095 && r.z == kBmm150OverflowZ && r.rhall == 16383 && !r.drdy);

  // Trim parsing (Bosch read_trim_registers): little endian pairs, signed where
  // Bosch casts to int8/int16, top bit of XYZ1 MSB dropped.
  const uint8_t x1y1[2] = {0xFE, 0x03};                   // x1 = -2, y1 = 3
  const uint8_t xyz[4] = {0x18, 0xFC, 0x1A, 0xE6};        // z4 = -1000, x2 = 26, y2 = -26
  const uint8_t xy1xy2[10] = {0xFB, 0x02, 0xAB, 0x60,     // z2 = 763, z1 = 24747
                              0xD7, 0x99, 0xF6, 0xFF,     // xyz1 = 0x19D7 = 6615 (bit 7 of 0x99 dropped), z3 = -10
                              0xFD, 0x1D};                // xy2 = -3, xy1 = 29
  Bmm150Trim t = bmm150ParseTrim(x1y1, xyz, xy1xy2);
  CHECK(t.dig_x1 == -2 && t.dig_y1 == 3 && t.dig_x2 == 26 && t.dig_y2 == -26);
  CHECK(t.dig_z1 == 24747 && t.dig_z2 == 763 && t.dig_z3 == -10 && t.dig_z4 == -1000);
  CHECK(t.dig_xy1 == 29 && t.dig_xy2 == -3 && t.dig_xyz1 == 6615);

  // Worked by hand from the Bosch float formulas with made-up trims.
  float v;
  // (a) RHALL == XYZ1 makes the hall term vanish: x = (raw * 256 * (x2 + 160)
  //     / 8192 + 8 * x1) / 16; with x2 = 0 that is (5 * raw + 8 * x1) / 16.
  Bmm150Trim a;
  a.dig_xyz1 = 6000;
  CHECK(bmm150CompX(320, 6000, a, v));
  NEAR(v, 100.0, 1e-3);
  CHECK(bmm150CompX(-320, 6000, a, v));
  NEAR(v, -100.0, 1e-3);
  a.dig_x1 = 2;
  CHECK(bmm150CompX(320, 6000, a, v));
  NEAR(v, 101.0, 1e-3);
  a.dig_y1 = -2;
  CHECK(bmm150CompY(320, 6000, a, v));
  NEAR(v, 99.0, 1e-3);
  // (b) XYZ1 = 8192, RHALL = 4096: x0 = 32768, rv = 16384, xy2 term = xy2 * 1,
  //     xy1 term = xy1, so x2 = xy2 + xy1 = -4 + 20 = 16; x3 = -32 + 160 = 128;
  //     x4 = 100 * (272 * 128) = 3481600; (3481600 / 8192 - 64) / 16 = 22.5625.
  Bmm150Trim b;
  b.dig_xyz1 = 8192;
  b.dig_xy2 = -4;
  b.dig_xy1 = 20;
  b.dig_x2 = -32;
  b.dig_x1 = -8;
  b.dig_y2 = -32;
  b.dig_y1 = -8;
  CHECK(bmm150CompX(100, 4096, b, v));
  NEAR(v, 22.5625, 1e-3);
  CHECK(bmm150CompY(100, 4096, b, v));  // Y has the same formula with the Y trims
  NEAR(v, 22.5625, 1e-3);
  // (c) Z: z0 = 300 - 100 = 200; z1 = 6100 - 6000 = 100; z2 = -50 * 100 = -5000;
  //     z3 = 16384 * 6100 / 32768 = 3050; z4 = 1096 + 3050 = 4146;
  //     z5 = 200 * 131072 + 5000 = 26219400; 26219400 / (4146 * 4) / 16 = 98.81286.
  Bmm150Trim c;
  c.dig_xyz1 = 6000;
  c.dig_z1 = 16384;
  c.dig_z2 = 1096;
  c.dig_z3 = -50;
  c.dig_z4 = 100;
  CHECK(bmm150CompZ(300, 6100, c, v));
  NEAR(v, 98.81286, 1e-3);
  // Simplest Z: RHALL == XYZ1 = 6000, z1 = 16384 (z3 = 3000), z2 = 1096: z = raw / 2.
  c.dig_z3 = 0;
  c.dig_z4 = 0;
  CHECK(bmm150CompZ(200, 6000, c, v));
  NEAR(v, 100.0, 1e-3);

  // Overflow and undefined cases: Bosch returns 0.0f, we report false.
  CHECK(!bmm150CompX(kBmm150OverflowXY, 6000, a, v));
  CHECK(!bmm150CompY(kBmm150OverflowXY, 6000, a, v));
  CHECK(!bmm150CompZ(kBmm150OverflowZ, 6000, c, v));
  CHECK(!bmm150CompX(320, 0, a, v));  // RHALL 0
  CHECK(!bmm150CompZ(200, 0, c, v));
  Bmm150Trim zero;  // all trims 0 (blank NVM / failed read)
  CHECK(!bmm150CompX(320, 6000, zero, v) && !bmm150CompY(320, 6000, zero, v) && !bmm150CompZ(200, 6000, zero, v));
  Bmm150Trim noZ2 = c;
  noZ2.dig_z2 = 0;
  CHECK(!bmm150CompZ(200, 6000, noZ2, v));

  // Float against Bosch's integer coding, realistic trims t (parsed above) and
  // RHALL near XYZ1: they must agree to within the integer's truncations (the
  // final / 16 loses up to 1 uT, the / 8192 before it up to 1/16 uT more).
  // Z stays inside the integer coding's +/- 2047 uT saturation.
  const int16_t xs[] = {-4000, -1500, -300, -1, 0, 1, 250, 800, 2000, 4095};
  for (int16_t raw : xs) {
    CHECK(bmm150CompX(raw, 6500, t, v));
    NEAR(v, boschIntX(raw, 6500, t), 1.1);
  }
  const int16_t zs[] = {-5000, -800, 0, 700, 3000};
  for (int16_t raw : zs) {
    CHECK(bmm150CompZ(raw, 6500, t, v));
    NEAR(v, boschIntZ(raw, 6500, t), 1.1);
  }

  // Unit conversion to the app's MMC5983MA counts (16384 per gauss).
  CHECK(microteslaToMagCounts(100.0f) == 16384);
  CHECK(microteslaToMagCounts(-25.0f) == -4096);
  CHECK(microteslaToMagCounts(0.3f) == 49);
}

// ---------------------------------------------------------------- refresh
static void testRefreshPolicy() {
  RefreshPolicy g(true, 3, 4000);
  CHECK(g.onChange(ChangeKind::Pan, 0) == RefreshKind::FullGray);  // first frame is full
  CHECK(g.onChange(ChangeKind::Pan, 100) == RefreshKind::Partial1);
  CHECK(g.poll(2000) == RefreshKind::None);
  CHECK(g.msUntilDue(2000) == 2100);
  CHECK(g.poll(4100) == RefreshKind::FullGray);  // settles back to gray
  CHECK(g.poll(9000) == RefreshKind::None);
  CHECK(g.onChange(ChangeKind::Pan, 10000) == RefreshKind::Partial1);
  CHECK(g.onChange(ChangeKind::Pan, 10100) == RefreshKind::Partial1);
  CHECK(g.onChange(ChangeKind::Overlay, 10200) == RefreshKind::Partial1);
  CHECK(g.onChange(ChangeKind::Pan, 10300) == RefreshKind::FullGray);  // 4th partial -> full
  CHECK(g.onChange(ChangeKind::Zoom, 10400) == RefreshKind::FullGray);
  CHECK(g.onChange(ChangeKind::None, 10500) == RefreshKind::None);
  RefreshPolicy m(false, 2, 4000);
  CHECK(m.onChange(ChangeKind::Screen, 0) == RefreshKind::Full1);
  CHECK(m.onChange(ChangeKind::Pan, 1) == RefreshKind::Partial1);
  CHECK(m.poll(100000) == RefreshKind::None);  // no settle in mono mode
  CHECK(m.onChange(ChangeKind::Pan, 2) == RefreshKind::Partial1);
  CHECK(m.onChange(ChangeKind::Pan, 3) == RefreshKind::Full1);

  // Fast B&W mode (1.2.0)
  CHECK(!strcmp(displayModeName(DisplayMode::Fast), "Fast B&W"));
  CHECK(!strcmp(displayModeName(DisplayMode::Gray), "Gray"));
  RefreshPolicy f(true, 3, 4000);
  f.setMode(DisplayMode::Fast);
  f.setFastParams(FastParams{14000, 4, 3000});
  CHECK(!f.gray4());  // gray build, but fast mode: no 4-gray frames
  CHECK(f.onChange(ChangeKind::Screen, 0) == RefreshKind::FastSettle);  // first frame: stock full
  CHECK(f.msUntilDue(0) == 0xFFFFFFFFu);  // already full strength, nothing due
  CHECK(f.onChange(ChangeKind::Zoom, 100) == RefreshKind::FastPartial);  // zooms are partials too
  CHECK(f.poll(14099) == RefreshKind::None);
  CHECK(f.poll(14100) == RefreshKind::FastSettle);  // one partial is enough: never rest on a fast frame
  CHECK(f.poll(50000) == RefreshKind::None);        // once
  CHECK(f.msUntilDue(50000) == 0xFFFFFFFFu);
  CHECK(f.onChange(ChangeKind::Screen, 50100) == RefreshKind::FastPartial);  // menu open: partial
  CHECK(f.msUntilDue(52100) == 12000);
  CHECK(f.poll(64099) == RefreshKind::None);
  CHECK(f.poll(64100) == RefreshKind::FastSettle);
  CHECK(f.poll(90000) == RefreshKind::None);
  CHECK(f.onChange(ChangeKind::Page, 90100) == RefreshKind::FastSettle);  // Status page: stock full
  CHECK(f.poll(104100) == RefreshKind::None);  // nothing more due
  // Sleep and power-off screens go straight to full strength; nothing is due after.
  CHECK(f.onChange(ChangeKind::Pan, 105000) == RefreshKind::FastPartial);
  CHECK(f.resting(ChangeKind::Overlay, 105500) == RefreshKind::FastSettle);
  CHECK(f.msUntilDue(105600) == 0xFFFFFFFFu);
  CHECK(f.resting(ChangeKind::None, 105700) == RefreshKind::None);
  // A change never gets a full, however many partials came before; after
  // maxPartials the clean is just due sooner.
  for (int i = 0; i < 10; i++) CHECK(f.onChange(ChangeKind::Pan, 91000 + i) == RefreshKind::FastPartial);
  CHECK(f.msUntilDue(91009) == 3000);
  CHECK(f.poll(94009) == RefreshKind::FastSettle);
  CHECK(f.onChange(ChangeKind::None, 95000) == RefreshKind::None);
  // Switching mode: next change is full in the new mode; switching to the same mode is not.
  f.setMode(DisplayMode::Gray);
  CHECK(f.gray4());
  CHECK(f.onChange(ChangeKind::Overlay, 40000) == RefreshKind::FullGray);
  CHECK(f.onChange(ChangeKind::Pan, 40100) == RefreshKind::Partial1);
  f.setMode(DisplayMode::Gray);
  CHECK(f.onChange(ChangeKind::Pan, 40200) == RefreshKind::Partial1);
  CHECK(f.resting(ChangeKind::Overlay, 40250) == RefreshKind::Partial1);  // gray mode: as onChange
  f.setMode(DisplayMode::Fast);
  CHECK(f.onChange(ChangeKind::Overlay, 40300) == RefreshKind::FastSettle);
  CHECK(f.poll(44300) == RefreshKind::None);  // the gray settle (4 s) does not leak into fast mode
  CHECK(f.poll(54300) == RefreshKind::None);
  CHECK(f.poll(99000) == RefreshKind::None);
  // Saved setting -> mode
  CHECK(displayModeFromNvs(-1, true, true) == DisplayMode::Fast);  // first boot of 1.2.0: default
  CHECK(displayModeFromNvs(-1, true, false) == DisplayMode::Gray);
  CHECK(displayModeFromNvs(0, true, true) == DisplayMode::Gray);
  CHECK(displayModeFromNvs(1, true, false) == DisplayMode::Fast);
  CHECK(displayModeFromNvs(0xFF, true, true) == DisplayMode::Fast);  // garbage: default
  CHECK(displayModeFromNvs(7, true, false) == DisplayMode::Gray);
  CHECK(displayModeFromNvs(0, false, false) == DisplayMode::Fast);  // mono build: always fast
    // Fast mode in a mono build (gray4 false) behaves the same.
  RefreshPolicy fm(false, 6, 0);
  fm.setMode(DisplayMode::Fast);
  CHECK(fm.onChange(ChangeKind::Screen, 0) == RefreshKind::FastSettle);
  CHECK(fm.onChange(ChangeKind::Pan, 1) == RefreshKind::FastPartial);
}

// ----------------------------------------------------------------- dither
static void testDither() {
  // 8 x 4 image: columns of black, dark, light, white (2 px each)
  uint8_t src[2 * 4];
  for (int y = 0; y < 4; y++) {
    src[y * 2 + 0] = 0x05;  // 00 00 01 01
    src[y * 2 + 1] = 0xAF;  // 10 10 11 11
  }
  uint8_t dst[4];
  ditherTo1bpp(src, 8, 4, dst);
  int white[4] = {0, 0, 0, 0};
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 8; x++)
      if (dst[y] & (0x80 >> x)) white[x / 2]++;
  CHECK(white[0] == 0);              // black: never white
  CHECK(white[3] == 8);              // white: always
  CHECK(white[1] > 0 && white[1] < white[2]);  // dark has fewer white dots than light
  uint8_t p1, p2;
  uint8_t row[2] = {0x1B, 0x1B};  // black dark light white x2
  gray4PlanesRow(row, 8, &p1, &p2);
  CHECK(p1 == 0xAA);  // black(1) dark(0) light(1) white(0)
  CHECK(p2 == 0xCC);  // black(1) dark(1) light(0) white(0)

  // mapTo1bpp on a 32 x 24 test frame (white background):
  //   a 1 px dark line (contour) at y = 2, x 0..31
  //   a dark 12 x 12 block (water) at x 2..13, y 8..19
  //   a light 12 x 12 block (forest) at x 18..29, y 8..19
  //   one isolated light pixel at (30, 22), a black pixel at (31, 23)
  const int W = 32, H = 24;
  std::vector<uint8_t> fb(W * H / 4), out(W * H / 8);
  Canvas cv(W, H, fb.data());
  cv.clear(kWhite);
  cv.hline(0, 31, 2, kDark);
  cv.fillRect(2, 8, 12, 12, kDark);
  cv.fillRect(18, 8, 12, 12, kLight);
  cv.set(30, 22, kLight);
  cv.set(31, 23, kBlack);
  mapTo1bpp(fb.data(), W, H, out.data());
  auto isWhite = [&](int x, int y) { return (out[y * (W / 8) + x / 8] & (0x80 >> (x & 7))) != 0; };
  bool contourBlack = true;
  for (int x = 0; x < W; x++) contourBlack = contourBlack && !isWhite(x, 2);
  CHECK(contourBlack);  // continuous, not dotted
  CHECK(isWhite(5, 1) && isWhite(5, 3));
  bool edgeBlack = true;  // water outline
  for (int x = 2; x <= 13; x++) edgeBlack = edgeBlack && !isWhite(x, 8) && !isWhite(x, 19);
  for (int y = 8; y <= 19; y++) edgeBlack = edgeBlack && !isWhite(2, y) && !isWhite(13, y);
  CHECK(edgeBlack);
  int waterBlack = 0, waterRowsBlack = 0;
  for (int y = 9; y <= 18; y++) {
    int rowBlack = 0;
    for (int x = 3; x <= 12; x++) rowBlack += !isWhite(x, y);
    waterBlack += rowBlack;
    if (rowBlack == 10) waterRowsBlack++;
    CHECK(rowBlack == 0 || rowBlack == 10);  // whole hatch lines, nothing in between
  }
  CHECK(waterRowsBlack >= 3 && waterRowsBlack <= 4);  // every 3rd row
  int forestBlack = 0;
  for (int y = 9; y <= 18; y++)
    for (int x = 19; x <= 28; x++) forestBlack += !isWhite(x, y);
  CHECK(forestBlack >= 8 && forestBlack <= 18);  // sparse: about 2 in 16 of 100 px
  CHECK(!isWhite(30, 22));                       // isolated light pixel shows (hatch lines)
  CHECK(!isWhite(31, 23) && isWhite(0, 23));     // black and white unchanged
  (void)waterBlack;
}

// ------------------------------------------------------------ map labels
static void testLabels() {
  CHECK(waypointRank("peak") == kRankMajor);
  CHECK(waypointRank("Summit") == kRankMajor);
  CHECK(waypointRank("lake") == kRankMajor);
  CHECK(waypointRank("camp site") == kRankMinor);
  CHECK(waypointRank("Campground") == kRankMinor);
  CHECK(waypointRank("drinking water") == kRankMinor);
  CHECK(waypointRank("Waterfall") == kRankNormal);
  CHECK(waypointRank("viewpoint") == kRankNormal);
  CHECK(waypointRank("") == kRankNormal);
  CHECK(waypointRank(nullptr) == kRankNormal);
  CHECK(labelMinRank(12) == kRankMajor);
  CHECK(labelMinRank(TS_LABEL_NORMAL_FROM_Z) == kRankNormal);
  CHECK(labelMinRank(TS_LABEL_ALL_FROM_Z) == kRankMinor);
  CHECK(labelMinRank(18) == kRankMinor);

  // Placer: overlap with gap, screen bounds, reserve
  LabelPlacer pl(100, 50, 2);
  CHECK(pl.tryPlace(LabelBox{10, 10, 30, 20}));
  CHECK(!pl.tryPlace(LabelBox{25, 15, 40, 25}));  // overlaps
  CHECK(!pl.tryPlace(LabelBox{31, 10, 40, 20}));  // 1 px apart: inside the gap
  CHECK(pl.tryPlace(LabelBox{32, 10, 40, 20}));   // 2 px apart: ok
  CHECK(!pl.tryPlace(LabelBox{95, 0, 101, 5}));   // off screen
  CHECK(!pl.tryPlace(LabelBox{-1, 30, 5, 35}));
  pl.reserve(LabelBox{50, 30, 60, 40});
  CHECK(!pl.fits(LabelBox{55, 35, 70, 45}));
  CHECK(pl.count() == 3);
  // Candidates: right of the marker clears a 7 px marker box with the gap, and
  // so do left, above and below.
  for (int pos = 0; pos < kLabelPositions; pos++) {
    int lx, ly;
    LabelBox b = labelCandidate(pos, 200, 200, 40, 9, 2, TS_LABEL_HALO, lx, ly);
    LabelBox marker{193, 193, 208, 208};
    CHECK(!boxesOverlap(b, marker, TS_LABEL_GAP));
    CHECK(b.x1 - b.x0 == 40 + 2 * TS_LABEL_HALO);
  }

  // Layout of a crowded set of waypoints: no two labels overlap, no label
  // covers a marker, the GPS box or the reserved furniture; importance wins.
  TrailSet t;
  const char *g =
      "<gpx>"
      "<wpt lat='22.3100' lon='103.8500'><name>Big Peak</name><desc>peak</desc></wpt>"
      "<wpt lat='22.3101' lon='103.8501'><name>Camp One</name><desc>camp site</desc></wpt>"
      "<wpt lat='22.3099' lon='103.8502'><name>Camp Two</name><desc>camp site</desc></wpt>"
      "<wpt lat='22.3102' lon='103.8499'><name>View Point Three</name><desc>viewpoint</desc></wpt>"
      "<wpt lat='22.3098' lon='103.8498'><name>Lake Four</name><desc>lake</desc></wpt>"
      "<wpt lat='22.3100' lon='103.8503'><name>Tower Five</name><desc>tower</desc></wpt>"
      "<wpt lat='22.3103' lon='103.8500'><name>Mine Six</name></wpt>"
      "<wpt lat='22.3097' lon='103.8501'><name>Camp Seven</name><desc>camp</desc></wpt>"
      "</gpx>";
  t.loadGpxText(g, (uint32_t)strlen(g));
  CHECK(t.waypoints().size() == 8);
  Viewport vp;
  vp.w = 800;
  vp.h = 480;
  WorldPt c = latLonToWorld(22.31, 103.85);
  vp.cu = c.u;
  vp.cv = c.v;
  static WaypointLayout lay[TS_MAX_WAYPOINTS];
  for (int z : {12, 13, 14, 16, 18}) {
    vp.z = z;
    WaypointDrawOptions o;
    const LabelBox furn[2] = {northArrowBox(800), scaleBarBox(480)};
    o.reserved = furn;
    o.reservedCount = 2;
    o.haveGps = true;
    o.gpsX = 400;
    o.gpsY = 300;
    int n = layoutWaypoints(800, 480, vp, t, o, lay, TS_MAX_WAYPOINTS);
    CHECK(n == 8);
    int labelled = 0;
    bool clean = true;
    for (int i = 0; i < n; i++) {
      if (!lay[i].labelled) continue;
      labelled++;
      const LabelBox &b = lay[i].box;
      CHECK(t.waypoints()[lay[i].index].rank >= labelMinRank(z));
      clean = clean && b.x0 >= 0 && b.y0 >= 0 && b.x1 <= 800 && b.y1 <= 480;
      for (int j = 0; j < n; j++) {
        if (j != i && lay[j].labelled) clean = clean && !boxesOverlap(b, lay[j].box, 0);
        LabelBox mk{(int16_t)(lay[j].x - 7), (int16_t)(lay[j].y - 7), (int16_t)(lay[j].x + 8),
                    (int16_t)(lay[j].y + 8)};
        clean = clean && !boxesOverlap(b, mk, 0);
      }
      clean = clean && !boxesOverlap(b, furn[0], 0) && !boxesOverlap(b, furn[1], 0);
      clean = clean && !boxesOverlap(b, LabelBox{374, 274, 427, 327}, 0);  // GPS box
    }
    CHECK(clean);
    printf("labels: z%d: %d of 8 labelled\n", z, labelled);
    if (z >= 18) {
      // Spread out (about 19 px apart): most fit; the peak and the lake always.
      CHECK(labelled >= 5);
      for (int i = 0; i < n; i++)
        if (t.waypoints()[lay[i].index].rank == kRankMajor) CHECK(lay[i].labelled);
    }
    if (z == 12) {
      // Only peaks and lakes may be labelled; minor ones are dots.
      for (int i = 0; i < n; i++)
        if (t.waypoints()[lay[i].index].rank < kRankMajor) CHECK(!lay[i].full && !lay[i].labelled);
      // All 8 are within a few pixels: the peak or the lake (most important,
      // nearest the GPS among majors) gets its label.
      CHECK(labelled >= 1);
    }
  }
  // Drawing does not crash and only uses black and white for labels.
  std::vector<uint8_t> fb(800 * 480 / 4);
  Canvas cv(800, 480, fb.data());
  cv.clear(kLight);
  vp.z = 14;
  WaypointDrawOptions o;
  drawWaypoints(cv, vp, t, o);
  int light = 0;
  for (int y = 0; y < 480; y++)
    for (int x = 0; x < 800; x++) light += cv.get(x, y) == kLight;
  CHECK(light < 800 * 480 && light > 800 * 470);
  // Fast B&W: solid backing. Every placed label box is only black text on
  // white (no map pixels inside), boxes still never overlap, and the box is
  // the backing (padding TS_LABEL_BACKING_PAD).
  {
    cv.clear(kLight);
    WaypointDrawOptions ob;
    ob.solidBacking = true;
    vp.z = 18;
    drawWaypoints(cv, vp, t, ob);
    int nb = layoutWaypoints(800, 480, vp, t, ob, lay, TS_MAX_WAYPOINTS);
    int boxes = 0;
    bool pure = true, apart = true, black = false;
    for (int i = 0; i < nb; i++) {
      if (!lay[i].labelled) continue;
      boxes++;
      const LabelBox &b = lay[i].box;
      CHECK(lay[i].lx - b.x0 == TS_LABEL_BACKING_PAD);
      for (int y = b.y0; y < b.y1; y++)
        for (int x = b.x0; x < b.x1; x++) {
          uint8_t v = cv.get(x, y);
          pure = pure && (v == kWhite || v == kBlack);
          black = black || v == kBlack;
        }
      for (int j = 0; j < nb; j++)
        if (j != i && lay[j].labelled) apart = apart && !boxesOverlap(b, lay[j].box, TS_LABEL_GAP - 1);
    }
    CHECK(boxes >= 5);
    CHECK(pure && black && apart);
  }
}

// ------------------------------------------------------------- formatting
static void testScale() {
  int px;
  double m = niceScaleMeters(10.0, 160, &px);
  CHECK(m == 1000 && px == 100);
  m = niceScaleMeters(2.3, 160, &px);
  CHECK(m == 200 && px == 87);
  char b[16];
  formatDistance(1000, b, sizeof(b));
  CHECK(!strcmp(b, "1 km"));
  formatDistance(2500, b, sizeof(b));
  CHECK(!strcmp(b, "2.5 km"));
  formatDistance(50, b, sizeof(b));
  CHECK(!strcmp(b, "50 m"));
}

// --------------------------------------------------------------- app flow
struct MemHost : AppHost {
  std::vector<uint8_t> pack;
  int listFiles(const char *dir, const char *ext, char names[][kNameLen], int max) override {
    if (!strcmp(dir, TS_MAPS_DIR) && !strcmp(ext, ".tpk") && max > 0) {
      snprintf(names[0], kNameLen, "t.tpk");
      return 1;
    }
    return 0;
  }
  RandomAccessFile *openFile(const char *path) override {
    return !strcmp(path, "/maps/t.tpk") ? new MemFile(pack) : nullptr;
  }
};

static void testAppFlow() {
  MemHost h;
  std::vector<TpkTileIn> tiles;
  uint32_t x, y;
  tileForLatLon(22.31, 103.85, 12, x, y);
  tiles.push_back({12, x, y, solidTile(0xFF)});
  tileForLatLon(22.31, 103.85, 14, x, y);
  tiles.push_back({14, x, y, solidTile(0xAA)});
  h.pack = buildTpk(tiles, kCompRLU, degToE7(22.30), degToE7(103.84), degToE7(22.32), degToE7(103.86));
  TileCache c;
  c.init(8, malloc, free);
  MapApp app(800, 480);
  app.begin(h, c, nullptr, nullptr);
  CHECK(app.pack().isOpen());
  CHECK(app.viewport().z == 14);  // highest zoom where the small bbox fits
  CHECK(app.onButton(Button::A, Press::Short, 10) == ChangeKind::Overlay);  // already at max
  CHECK(app.onButton(Button::B, Press::Short, 20) == ChangeKind::Zoom);
  CHECK(app.viewport().z == 12);  // skips the missing z13
  CHECK(app.onButton(Button::Right, Press::Short, 30) == ChangeKind::Pan);
  CHECK(app.onButton(Button::B, Press::Long, 40) == ChangeKind::Screen);
  CHECK(app.screen() == MapApp::Screen::Menu);
  CHECK(app.onButton(Button::B, Press::Short, 50) == ChangeKind::Screen);
  CHECK(app.screen() == MapApp::Screen::Map);
  // Long A without a fix starts a GPS search; a fix then recentres.
  CHECK(app.onButton(Button::A, Press::Long, 60) == ChangeKind::Overlay);
  CHECK(app.gpsWanted());
  GpsInfo g;
  g.powered = g.hasFix = true;
  g.fixAgeMs = 1000;
  g.lat = 22.305;
  g.lon = 103.845;
  g.pos = latLonToWorld(g.lat, g.lon);
  CHECK(app.onGps(g, 70) == ChangeKind::Pan);
  CHECK(app.viewport().cu == g.pos.u && app.viewport().cv == g.pos.v);
  CHECK(!app.gpsWanted());
  // Save view after the delay only
  SavedView sv;
  CHECK(!app.takeViewToSave(sv, 100, 20000, false));
  CHECK(app.takeViewToSave(sv, 30000, 20000, false));
  CHECK(sv.valid && !strcmp(sv.pack, "t.tpk") && sv.z == 12);
  CHECK(!app.takeViewToSave(sv, 60000, 20000, false));
  // Restore from saved view
  MapApp app2(800, 480);
  TileCache c2;
  c2.init(8, malloc, free);
  app2.begin(h, c2, &sv, nullptr);
  CHECK(app2.viewport().z == 12 && app2.viewport().cu == sv.u);
  // Render does not crash and draws something
  std::vector<uint8_t> fb(800 * 480 / 4);
  Canvas cv(800, 480, fb.data());
  app2.render(cv);
  CHECK(app2.lastStats().tilesDrawn + app2.lastStats().tilesMissing >= 8);
  // Calibration flow
  app2.setMagPresent(true);
  app2.onButton(Button::B, Press::Long, 100);
  for (int i = 0; i < 3; i++) app2.onButton(Button::Down, Press::Short, 110);
  CHECK(app2.onButton(Button::A, Press::Short, 120) == ChangeKind::Page);  // full-screen page
  CHECK(app2.screen() == MapApp::Screen::Calibrate);
  CHECK(app2.onButton(Button::A, Press::Short, 130) == ChangeKind::Overlay);  // not enough turning
  for (int i = 0; i < 60; i++) {
    double a = i * 0.11;
    app2.onMagRaw((int32_t)(4000 * cos(a)), (int32_t)(4000 * sin(a)), 0, 200 + i);
  }
  CHECK(app2.onButton(Button::A, Press::Short, 300) == ChangeKind::Screen);
  MagCalibration mc;
  CHECK(app2.takeCalibrationToSave(mc) && mc.valid);
  app2.onMagRaw(4000, 0, 0, 400);
  app2.render(cv);
}

// ------------------------------------------------- update over WiFi: menu
// Builds the same one-pack app as testAppFlow.
static void makeSmallApp(MemHost &h, TileCache &c, MapApp &app) {
  std::vector<TpkTileIn> tiles;
  uint32_t x, y;
  tileForLatLon(22.31, 103.85, 12, x, y);
  tiles.push_back({12, x, y, solidTile(0xFF)});
  h.pack = buildTpk(tiles, kCompRLU, degToE7(22.30), degToE7(103.84), degToE7(22.32), degToE7(103.86));
  c.init(8, malloc, free);
  app.begin(h, c, nullptr, nullptr);
}

static void testUpdateMenu() {
  MemHost h;
  TileCache c;
  MapApp app(800, 480);
  makeSmallApp(h, c, app);
  CHECK(!app.takeUpdateRequest());
  // Menu: Map pack, Trails, GPS tracking, Calibrate compass, Status, Display, Map detail, Update over WiFi, Close.
  CHECK(app.onButton(Button::B, Press::Long, 10) == ChangeKind::Screen);
  for (int i = 0; i < 7; i++) CHECK(app.onButton(Button::Down, Press::Short, 20 + i) == ChangeKind::Overlay);
  std::vector<uint8_t> fb(800 * 480 / 4);
  Canvas cv(800, 480, fb.data());
  app.render(cv);  // menu with 9 rows fits and draws
  CHECK(app.onButton(Button::A, Press::Short, 30) == ChangeKind::Screen);
  CHECK(app.screen() == MapApp::Screen::Map);
  CHECK(app.takeUpdateRequest());
  CHECK(!app.takeUpdateRequest());  // only once
  // Up from the top wraps to Close, one more Up is Update; RIGHT also selects.
  app.onButton(Button::B, Press::Long, 40);
  app.onButton(Button::Up, Press::Short, 41);  // Close
  app.onButton(Button::Up, Press::Short, 42);  // Update over WiFi
  CHECK(app.onButton(Button::Right, Press::Short, 43) == ChangeKind::Screen);
  CHECK(app.takeUpdateRequest());
  // Close (last row) still closes the menu and does not request an update.
  app.onButton(Button::B, Press::Long, 50);
  app.onButton(Button::Up, Press::Short, 51);
  CHECK(app.onButton(Button::A, Press::Short, 52) == ChangeKind::Screen);
  CHECK(app.screen() == MapApp::Screen::Map);
  CHECK(!app.takeUpdateRequest());
  // Status (row 4) is unchanged and shows the firmware lines.
  app.setFirmwareInfo("Firmware 1.1.0, built today", "Update WiFi: trail-slate-0A0B");
  app.setPerfInfo("Last frame, fast partial: render 85, 1-bit 22, wake 0, SPI 98, panel 452, press to end 712 ms");
  app.onButton(Button::B, Press::Long, 60);
  for (int i = 0; i < 4; i++) app.onButton(Button::Down, Press::Short, 61);
  CHECK(app.onButton(Button::A, Press::Short, 62) == ChangeKind::Page);
  CHECK(app.screen() == MapApp::Screen::Status);
  app.render(cv);
  CHECK(!app.takeUpdateRequest());
  // Display (row 5): toggles Fast B&W <-> Gray, reports the change once, never
  // requests an update; the menu stays open.
  {
    DisplayMode dm;
    CHECK(app.displayMode() == DisplayMode::Fast);  // default
    CHECK(!app.takeDisplayModeChange(dm));
    app.onButton(Button::B, Press::Short, 63);  // status -> menu (selection still on Status)
    CHECK(app.onButton(Button::Down, Press::Short, 64) == ChangeKind::Overlay);  // Display
    CHECK(app.onButton(Button::A, Press::Short, 65) == ChangeKind::Overlay);
    CHECK(app.screen() == MapApp::Screen::Menu);
    CHECK(app.takeDisplayModeChange(dm) && dm == DisplayMode::Gray);
    CHECK(!app.takeDisplayModeChange(dm));
    app.render(cv);  // "Display: Gray"
    CHECK(app.onButton(Button::Right, Press::Short, 66) == ChangeKind::Overlay);
    CHECK(app.takeDisplayModeChange(dm) && dm == DisplayMode::Fast);
    CHECK(!app.takeUpdateRequest());
    // A mono build: the item refuses and says why.
    app.setDisplayMode(DisplayMode::Gray, false);
    CHECK(app.displayMode() == DisplayMode::Fast);
    CHECK(app.onButton(Button::A, Press::Short, 67) == ChangeKind::Overlay);
    CHECK(!app.takeDisplayModeChange(dm));
    CHECK(app.displayMode() == DisplayMode::Fast);
    app.setDisplayMode(DisplayMode::Fast, true);
    app.onButton(Button::Up, Press::Short, 68);  // back to Status, as the code below expects
    CHECK(app.onButton(Button::A, Press::Short, 69) == ChangeKind::Page);
    CHECK(app.screen() == MapApp::Screen::Status);
  }
  // Leaving the menu with B never requests an update.
  app.onButton(Button::B, Press::Short, 70);  // status -> menu
  for (int i = 0; i < 5; i++) app.onButton(Button::Down, Press::Short, 71);
  CHECK(app.onButton(Button::B, Press::Short, 72) == ChangeKind::Screen);
  CHECK(!app.takeUpdateRequest());
}

// ------------------------------------------------ update over WiFi: logic
static std::vector<uint8_t> fakeImage(uint8_t magic, uint16_t chip, uint8_t hashAppended, bool marker, size_t size) {
  std::vector<uint8_t> img(size, 0x5A);
  img[0] = magic;
  img[12] = (uint8_t)chip;
  img[13] = (uint8_t)(chip >> 8);
  img[23] = hashAppended;
  if (marker) {
    size_t ml = strlen(kOtaMarker);
    memcpy(img.data() + size / 2 - ml / 2, kOtaMarker, ml);
  }
  return img;
}

static void testUpdateLogic() {
  char path[64];
  // names
  CHECK(classifyUploadName("hamlon.tpk", path, sizeof(path)) == UploadKind::Map && !strcmp(path, "/maps/hamlon.tpk"));
  CHECK(classifyUploadName("ham_lon-2.gpx", path, sizeof(path)) == UploadKind::Trail &&
        !strcmp(path, "/trails/ham_lon-2.gpx"));
  CHECK(classifyUploadName("a.tpk", path, sizeof(path)) == UploadKind::Map);
  CHECK(classifyUploadName("abcdefghijklmnopqrstuvwxyz0.tpk", path, sizeof(path)) == UploadKind::Map);   // 31 chars
  CHECK(classifyUploadName("abcdefghijklmnopqrstuvwxyz01.tpk", path, sizeof(path)) == UploadKind::Invalid);  // 32
  CHECK(classifyUploadName(".tpk", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName(".hidden.tpk", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName("x.TPK", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName("x.bin", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName("../x.tpk", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName("a b.gpx", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName("", path, sizeof(path)) == UploadKind::Invalid);
  CHECK(classifyUploadName(nullptr, path, sizeof(path)) == UploadKind::Invalid);
  char tiny[8];
  CHECK(classifyUploadName("hamlon.tpk", tiny, sizeof(tiny)) == UploadKind::Invalid);
  CHECK(classifyFilePath("/maps/hamlon.tpk") == UploadKind::Map);
  CHECK(classifyFilePath("/trails/hamlon.gpx") == UploadKind::Trail);
  CHECK(classifyFilePath("/maps/hamlon.gpx") == UploadKind::Invalid);
  CHECK(classifyFilePath("/trails/hamlon.tpk") == UploadKind::Invalid);
  CHECK(classifyFilePath("/maps/../x.tpk") == UploadKind::Invalid);
  CHECK(classifyFilePath("/maps/sub/x.tpk") == UploadKind::Invalid);
  CHECK(classifyFilePath("/mapsx/x.tpk") == UploadKind::Invalid);
  CHECK(classifyFilePath("maps/x.tpk") == UploadKind::Invalid);
  CHECK(classifyFilePath("/.upload.part") == UploadKind::Invalid);
  CHECK(isDeletablePath("/maps/hamlon.tpk") && isDeletablePath("/trails/hamlon.gpx"));
  CHECK(isDeletablePath("/maps/notes.txt") && isDeletablePath("/trails/a b.gpx"));  // strays from uploadfs
  CHECK(!isDeletablePath("/maps/") && !isDeletablePath("/maps/..") && !isDeletablePath("/maps/sub/x.tpk"));
  CHECK(!isDeletablePath("/.upload.part") && !isDeletablePath("/maps") && !isDeletablePath("maps/x.tpk"));
  CHECK(!isDeletablePath(nullptr) && !isDeletablePath("/trails/..\\x"));
  // space: Ham Lon pack (1,272,354 B) needs about 1.29 MB free
  uint32_t need = uploadNeedBytes(1272354, TS_UPDATE_FS_RESERVE);
  CHECK(need > 1272354 + TS_UPDATE_FS_RESERVE && need < 1272354 + TS_UPDATE_FS_RESERVE + 12000);
  CHECK(uploadNeedBytes(0xFFFFFFF0u, 1u << 20) == 0xFFFFFFFFu);
  // md5
  char md5[33];
  CHECK(parseMd5Hex("D41D8CD98F00B204E9800998ECF8427E", md5) && !strcmp(md5, "d41d8cd98f00b204e9800998ecf8427e"));
  CHECK(!parseMd5Hex("d41d8cd98f00b204e9800998ecf8427", md5));   // 31
  CHECK(!parseMd5Hex("g41d8cd98f00b204e9800998ecf8427e", md5));  // not hex
  CHECK(!parseMd5Hex(nullptr, md5));
  // firmware sniffer: the marker's first byte must not recur (matcher rule)
  CHECK(strchr(kOtaMarker + 1, kOtaMarker[0]) == nullptr);
  {
    FirmwareSniffer s;
    std::vector<uint8_t> good = fakeImage(0xE9, 9, 1, true, 5000);
    s.feed(good.data(), good.size());
    CHECK(s.headerOk() && s.markerFound() && s.problem() == nullptr);
    // byte by byte, and in odd chunks across the marker, give the same answer
    FirmwareSniffer b;
    for (uint8_t v : good) b.feed(&v, 1);
    CHECK(b.problem() == nullptr);
    FirmwareSniffer ch;
    for (size_t o = 0; o < good.size(); o += 7) ch.feed(good.data() + o, good.size() - o < 7 ? good.size() - o : 7);
    CHECK(ch.problem() == nullptr);
    // overlapping near-match before the real marker
    std::vector<uint8_t> tricky = fakeImage(0xE9, 9, 1, false, 3000);
    const size_t ml = strlen(kOtaMarker);
    memcpy(tricky.data() + 1000, kOtaMarker, ml - 1);  // almost
    memcpy(tricky.data() + 1000 + ml - 1, kOtaMarker, ml);  // then the whole thing right after
    FirmwareSniffer t;
    t.feed(tricky.data(), tricky.size());
    CHECK(t.markerFound());
  }
  {
    FirmwareSniffer s;
    std::vector<uint8_t> noMarker = fakeImage(0xE9, 9, 1, false, 5000);
    s.feed(noMarker.data(), noMarker.size());
    CHECK(s.headerOk() && !s.markerFound() && s.problem() != nullptr);
    FirmwareSniffer m;
    std::vector<uint8_t> badMagic = fakeImage(0x7F, 9, 1, true, 100);
    m.feed(badMagic.data(), 30);
    CHECK(m.headerBad());
    m.feed(badMagic.data() + 30, 70);
    CHECK(m.problem() != nullptr);
    FirmwareSniffer c;
    std::vector<uint8_t> esp32 = fakeImage(0xE9, 0, 1, true, 100);  // classic ESP32 image
    c.feed(esp32.data(), esp32.size());
    CHECK(c.headerBad() && c.problem() != nullptr);
    FirmwareSniffer h;
    std::vector<uint8_t> noHash = fakeImage(0xE9, 9, 0, true, 100);
    h.feed(noHash.data(), noHash.size());
    CHECK(h.headerBad());
    FirmwareSniffer shortImg;
    uint8_t one = 0xE9;
    shortImg.feed(&one, 1);
    CHECK(!shortImg.headerOk() && !shortImg.headerBad() && shortImg.problem() != nullptr);
    s.reset();
    CHECK(!s.headerOk() && !s.markerFound());
  }
  // upload header checks (run before an old file is deleted for replace)
  {
    std::vector<TpkTileIn> tl;
    tl.push_back({12, 100, 200, solidTile(0xFF)});
    tl.push_back({14, 400, 800, solidTile(0xAA)});
    std::vector<uint8_t> pk = buildTpk(tl, kCompRLU, 10, 20, 30, 40);
    CHECK(tpkHeaderProblem(pk.data(), (uint32_t)pk.size()) == nullptr);
    CHECK(tpkHeaderProblem(pk.data(), 40) != nullptr);  // index (2 x 16 B) does not fit in 40 bytes
    std::vector<uint8_t> b = pk;
    b[0] = 'X';
    CHECK(tpkHeaderProblem(b.data(), (uint32_t)b.size()) != nullptr);
    b = pk;
    b[4] = 2;  // version
    CHECK(tpkHeaderProblem(b.data(), (uint32_t)b.size()) != nullptr);
    b = pk;
    b[7] = 1;  // bpp
    CHECK(tpkHeaderProblem(b.data(), (uint32_t)b.size()) != nullptr);
    b = pk;
    b[8] = 7;  // compression
    CHECK(tpkHeaderProblem(b.data(), (uint32_t)b.size()) != nullptr);
    b = pk;
    b[9] = 15;  // min zoom above max zoom
    CHECK(tpkHeaderProblem(b.data(), (uint32_t)b.size()) != nullptr);
    b = pk;
    b[12] = b[13] = b[14] = b[15] = 0;  // no tiles
    CHECK(tpkHeaderProblem(b.data(), (uint32_t)b.size()) != nullptr);
    const char *g1 = "<?xml version=\"1.0\"?>\n<!-- x -->\n<gpx version=\"1.1\">";
    CHECK(looksLikeGpx((const uint8_t *)g1, strlen(g1)));
    const char *g2 = "TPK1 not a gpx at all";
    CHECK(!looksLikeGpx((const uint8_t *)g2, strlen(g2)));
    CHECK(!looksLikeGpx((const uint8_t *)"<gp", 3));
  }
  // physical check on the trial screen: released first, then both held 2 s
  {
    HoldDetector hd(2000);
    CHECK(!hd.feed(true, true, 0) && !hd.releaseSeen());   // already held at the start: does not count
    CHECK(!hd.feed(true, true, 5000) && !hd.done());       // however long
    CHECK(!hd.feed(true, false, 5100) && !hd.releaseSeen()); // one still down
    CHECK(!hd.feed(false, false, 5200) && hd.releaseSeen());
    CHECK(!hd.feed(true, false, 5300) && hd.progressPct(5300) == 0);
    CHECK(!hd.feed(true, true, 5400));
    CHECK(hd.progressPct(6400) == 50);
    CHECK(!hd.feed(true, true, 6000));
    CHECK(!hd.feed(false, true, 6100));  // let go: starts over
    CHECK(!hd.feed(true, true, 6200));
    CHECK(!hd.feed(true, true, 8100) && !hd.done());
    CHECK(hd.feed(true, true, 8200) && hd.done());  // 2000 ms after 6200
    CHECK(!hd.feed(true, true, 9000));               // reported once
    CHECK(hd.done() && hd.progressPct(9000) == 100);
    hd.reset();
    CHECK(!hd.done() && !hd.releaseSeen());
    CHECK(!hd.feed(true, true, 10000) && !hd.feed(true, true, 13000) && !hd.done());  // stuck low: never arms
  }
  // deep sleep wake masks (src/power.cpp)
  {
    const uint64_t all = 0x3F, up = 1, down = 2, left = 4, right = 8, a = 16, b = 32;
    bool cancel = true;
    CHECK(idleWakeMask(all, all, true, &cancel) == all && !cancel);        // nothing held: all arm
    CHECK(idleWakeMask(all, all & ~a, true, &cancel) == 0 && cancel);      // pressed during "Asleep": stay awake
    CHECK(idleWakeMask(all, all & ~(up | down), false, &cancel) == (all & ~(up | down)) && !cancel);  // bag
    CHECK(idleWakeMask(all, 0, false, &cancel) == all);                    // every button down: keep all
    CHECK(idleWakeMask(all, 0, true, &cancel) == 0 && cancel);
    OffWakePlan p = offWakePlan(left | b, up | down, all);
    CHECK(p.mask == (left | b | up | down) && !p.timer);
    p = offWakePlan(left | b, up | down, all & ~(left | b));               // power pair stuck: timer
    CHECK(p.timer && p.mask == (up | down));
    p = offWakePlan(left | b, up | down, all & ~left);                     // one let go: arm it, no timer
    CHECK(!p.timer && p.mask == (b | up | down));
    p = offWakePlan(left | b, up | down, right | a);                       // all four held: timer only
    CHECK(p.timer && p.mask == 0);
  }
  // credentials
  uint8_t mac[6] = {0x10, 0x20, 0x30, 0x40, 0x0A, 0xBC};
  char ssid[40];
  formatDeviceSsid(mac, ssid, sizeof(ssid));
  CHECK(!strcmp(ssid, "trail-slate-0ABC"));
  uint8_t dg[32];
  for (int i = 0; i < 32; i++) dg[i] = (uint8_t)(i * 37 + 11);
  // device word list: >= 1024 words, each exactly 8 lowercase letters, sorted, no duplicates
  CHECK(kDeviceWordCount >= 1024);
  CHECK(strlen(kDeviceWords) == (size_t)kDeviceWordCount * kDeviceWordLen);
  {
    bool lettersOk = true, sortedNoDup = true;
    for (size_t i = 0; i < strlen(kDeviceWords); i++)
      if (kDeviceWords[i] < 'a' || kDeviceWords[i] > 'z') lettersOk = false;
    for (int i = 1; i < kDeviceWordCount; i++)
      if (strncmp(kDeviceWords + (i - 1) * 8, kDeviceWords + i * 8, 8) >= 0) sortedNoDup = false;
    CHECK(lettersOk);
    CHECK(sortedNoDup);  // strictly increasing: sorted and no duplicates
  }
  // word picker: deterministic, always 8 lowercase letters from the list
  char pw[20], pw2[20];
  pickDeviceWord(dg, pw, sizeof(pw));
  pickDeviceWord(dg, pw2, sizeof(pw2));
  CHECK(strlen(pw) == 8 && !strcmp(pw, pw2));  // stable
  {
    // the index is the first 8 digest bytes, big endian, modulo the count
    uint64_t bits = 0;
    for (int i = 0; i < 8; i++) bits = (bits << 8) | dg[i];
    CHECK(!strncmp(pw, kDeviceWords + (bits % (uint64_t)kDeviceWordCount) * 8, 8));
  }
  uint8_t zero[32] = {0}, ones[32];
  memset(ones, 0xFF, sizeof(ones));
  pickDeviceWord(zero, pw, sizeof(pw));
  CHECK(!strncmp(pw, kDeviceWords, 8) && strlen(pw) == 8);  // index 0: the first word
  pickDeviceWord(ones, pw, sizeof(pw));
  CHECK(strlen(pw) == 8 && !strncmp(pw, kDeviceWords + (UINT64_MAX % (uint64_t)kDeviceWordCount) * 8, 8));
  {
    // many digests: always 8 lowercase letters, and they spread over the list
    std::vector<int> hit(kDeviceWordCount, 0);
    bool allOk = true;
    uint32_t x = 12345;
    for (int t = 0; t < 20000; t++) {
      uint8_t d[32];
      for (int i = 0; i < 32; i++) {
        x = x * 1664525u + 1013904223u;
        d[i] = (uint8_t)(x >> 24);
      }
      char w[9];
      pickDeviceWord(d, w, sizeof(w));
      if (strlen(w) != 8) allOk = false;
      for (int i = 0; i < 8; i++)
        if (w[i] < 'a' || w[i] > 'z') allOk = false;
      for (int i = 0; i < kDeviceWordCount; i++)
        if (!strncmp(w, kDeviceWords + i * 8, 8)) {
          hit[i]++;
          break;
        }
    }
    int used = 0;
    for (int h : hit) used += h > 0;
    CHECK(allOk);
    CHECK(used > kDeviceWordCount * 9 / 10);  // 20000 picks reach nearly every word
  }
  dg[0] ^= 0x80;
  pickDeviceWord(dg, pw, sizeof(pw));
  CHECK(strcmp(pw, pw2) != 0);  // a different device gets a different password (for this digest)
  char small[8] = "x";
  pickDeviceWord(dg, small, sizeof(small));
  CHECK(small[0] == 0);  // needs 9 bytes
  char exact[9];
  pickDeviceWord(dg, exact, sizeof(exact));
  CHECK(strlen(exact) == 8);
  // saved networks: add, replace, evict oldest, forget, clear, migrate
  {
    CHECK(wifiCredsProblem("Home", "") == nullptr);           // open network
    CHECK(wifiCredsProblem("Home", "12345678") == nullptr);
    CHECK(wifiCredsProblem("Home", "1234567") != nullptr);    // too short
    CHECK(wifiCredsProblem("", "12345678") != nullptr);
    CHECK(wifiCredsProblem("123456789012345678901234567890123", "") != nullptr);  // 33 chars
    CHECK(wifiCredsProblem("12345678901234567890123456789012", "") == nullptr);   // 32 chars
    std::string p63(63, 'a'), p64(64, 'a');
    CHECK(wifiCredsProblem("Home", p63.c_str()) == nullptr);
    CHECK(wifiCredsProblem("Home", p64.c_str()) != nullptr);
    SavedNets ns;
    char ev[33] = "junk";
    CHECK(ns.add("Phone", "phonepass", ev, sizeof(ev)) == SavedNets::Added::New && ev[0] == 0);
    CHECK(ns.add("Home", "homepass1") == SavedNets::Added::New);
    CHECK(ns.add("Work", "") == SavedNets::Added::New);
    CHECK(ns.count == 3 && ns.find("Home") == 1 && ns.find("Nope") < 0);
    CHECK(ns.add("Home", "newpass12") == SavedNets::Added::Replaced);  // same name: password replaced
    CHECK(ns.count == 3 && ns.find("Home") == 1 && !strcmp(ns.net[1].pass, "newpass12"));  // keeps its place
    CHECK(ns.add("Cafe", "cafepass") == SavedNets::Added::New);
    CHECK(ns.add("Lab", "labpass1") == SavedNets::Added::New);
    CHECK(ns.count == 5);
    CHECK(ns.add("Hut", "hutpass1", ev, sizeof(ev)) == SavedNets::Added::EvictedOldest);  // sixth
    CHECK(!strcmp(ev, "Phone") && ns.count == 5 && ns.find("Phone") < 0);
    CHECK(!strcmp(ns.net[0].ssid, "Home") && !strcmp(ns.net[4].ssid, "Hut") && !strcmp(ns.net[4].pass, "hutpass1"));
    CHECK(ns.add("Hut", "hutpass2", ev, sizeof(ev)) == SavedNets::Added::Replaced && ev[0] == 0 && ns.count == 5);
    CHECK(ns.forget("Cafe") && ns.count == 4 && ns.find("Cafe") < 0);
    CHECK(!strcmp(ns.net[2].ssid, "Lab") && !strcmp(ns.net[3].ssid, "Hut"));  // order kept
    CHECK(ns.net[4].ssid[0] == 0 && ns.net[4].pass[0] == 0);                  // freed slot wiped
    CHECK(!ns.forget("Cafe"));
    CHECK(ns.forget("Home") && ns.count == 3 && !strcmp(ns.net[0].ssid, "Work"));
    ns.clear();
    CHECK(ns.count == 0 && ns.find("Work") < 0 && ns.net[0].pass[0] == 0);
    // migration of the 1.3.1 single network into slot 1
    SavedNets m;
    migrateLegacyNet(m, false, "OldHome", "oldpass12");
    CHECK(m.count == 1 && !strcmp(m.net[0].ssid, "OldHome") && !strcmp(m.net[0].pass, "oldpass12"));
    SavedNets m2;
    m2.add("Phone", "phonepass");
    migrateLegacyNet(m2, true, "OldHome", "oldpass12");  // list format present: legacy ignored
    CHECK(m2.count == 1 && !strcmp(m2.net[0].ssid, "Phone"));
    SavedNets m3;
    migrateLegacyNet(m3, false, "", "");  // nothing saved
    CHECK(m3.count == 0);
    migrateLegacyNet(m3, false, "Open", "");  // open network
    CHECK(m3.count == 1 && m3.net[0].pass[0] == 0);
    // join order: seen ones strongest first, else all in saved order
    SavedNets j;
    j.add("Phone", "phonepass");
    j.add("Home", "homepass1");
    j.add("Work", "workpass1");
    ScanHit hits[5];
    snprintf(hits[0].ssid, 33, "Neighbour");
    hits[0].rssi = -30;
    snprintf(hits[1].ssid, 33, "Work");
    hits[1].rssi = -80;
    snprintf(hits[2].ssid, 33, "Home");
    hits[2].rssi = -70;
    snprintf(hits[3].ssid, 33, "Home");
    hits[3].rssi = -50;  // second access point of Home, stronger
    snprintf(hits[4].ssid, 33, "phone");  // case differs: not a match
    hits[4].rssi = -20;
    int order[kMaxSavedNets], hidx[kMaxSavedNets];
    int n = planJoinOrder(j, hits, 5, order, hidx);
    CHECK(n == 2 && order[0] == 1 && hidx[0] == 3 && order[1] == 2 && hidx[1] == 1);
    n = planJoinOrder(j, hits, 1, order, hidx);  // only a stranger seen
    CHECK(n == 3 && order[0] == 0 && order[1] == 1 && order[2] == 2 && hidx[0] == -1 && hidx[2] == -1);
    n = planJoinOrder(j, nullptr, 0, order, hidx);  // scan failed
    CHECK(n == 3 && order[0] == 0);
    hits[1].rssi = -50;  // Work as strong as Home: saved order wins (Home saved first)
    n = planJoinOrder(j, hits, 4, order, hidx);
    CHECK(n == 2 && order[0] == 1 && order[1] == 2);
    SavedNets empty;
    CHECK(planJoinOrder(empty, hits, 4, order, hidx) == 0);
    // join budget
    CHECK(joinAttemptMs(13000, 1, 5000) == 13000);
    CHECK(joinAttemptMs(13000, 2, 5000) == 6500);
    CHECK(joinAttemptMs(13000, 5, 5000) == 5000);
    CHECK(joinAttemptMs(3000, 3, 5000) == 3000);
  }
  // redraw gate: text changes draw now, progress waits for gap + step
  UpdateRedrawGate g(10000, 10);
  g.set("waiting", -1, 0);
  CHECK(g.due(0));
  g.drawn(0);
  CHECK(!g.due(50000));
  g.set("waiting", -1, 100);
  CHECK(!g.due(100));  // same text: nothing to do
  g.set("receiving firmware", 0, 1000);
  CHECK(g.due(1000) && !strcmp(g.line(), "receiving firmware 0%"));
  g.drawn(1000);
  g.set("receiving firmware", 5, 2000);
  CHECK(!g.due(2000));
  g.set("receiving firmware", 43, 9000);
  CHECK(!g.due(9000));   // big step, but too soon
  CHECK(g.due(11000));   // gap passed
  CHECK(!strcmp(g.line(), "receiving firmware 43%"));
  g.drawn(11000);
  g.set("receiving firmware", 50, 30000);
  CHECK(!g.due(30000));  // gap passed, step too small
  g.set("done, restarting", -1, 30100);
  CHECK(g.due(30100) && !strcmp(g.line(), "done, restarting"));
  g.drawn(30100);
  g.touch();
  CHECK(g.due(30200));
  // screen renders in every mode
  UpdateScreenInfo si;
  snprintf(si.version, sizeof(si.version), "%s", TS_FW_VERSION);
  snprintf(si.build, sizeof(si.build), "Dec  6 2026 18:00:00");
  snprintf(si.ssid, sizeof(si.ssid), "trail-slate-0ABC");
  snprintf(si.password, sizeof(si.password), "lanterns");
  snprintf(si.user, sizeof(si.user), "%s", TS_UPDATE_USER);
  snprintf(si.apUrl, sizeof(si.apUrl), "http://192.168.4.1");
  snprintf(si.status, sizeof(si.status), "waiting");
  std::vector<uint8_t> fb(800 * 480 / 4);
  Canvas cv(800, 480, fb.data());
  for (int m = 0; m < 4; m++) {
    si.mode = (UpdateScreenInfo::Mode)(m < 3 ? m : 2);
    si.armed = m == 3;
    snprintf(si.fsNote, sizeof(si.fsNote), "%s", m == 1 ? "Storage not mounted" : "");
    si.minutesLeft = m == 2 ? 9 : -1;
    snprintf(si.netSsid, sizeof(si.netSsid), "%s", m == 1 ? "Home" : "");
    snprintf(si.netUrl, sizeof(si.netUrl), "http://192.168.1.23");
    snprintf(si.mdnsUrl, sizeof(si.mdnsUrl), "http://trail-slate.local");
    renderUpdateScreen(cv, si);
    int black = 0;
    for (int y = 0; y < 480; y++)
      for (int x = 0; x < 800; x++)
        if (cv.get(x, y) == kBlack) black++;
    CHECK(black > 2000);
  }
}

// ------------------------------------------------- converter interop (optional)
// Decodes every tile of the converter's sample pack, if it is there.
static void testConverterSample() {
  const char *path = "../../tools/samples/bavi.tpk";
  StdioFile *f = StdioFile::open(path);
  if (!f) {
    printf("note: %s not found, interop test skipped\n", path);
    return;
  }
  TpkReader r;
  CHECK(r.open(f, 1 << 20) == TpkOpenError::None);
  CHECK(r.header().compression == kCompRLU);
  std::vector<uint8_t> t(16384);
  int ok = 0, bad = 0;
  for (int z = r.header().minZoom; z <= r.header().maxZoom; z++) {
    uint32_t x0, y0, x1, y1;
    tileForLatLon(e7ToDeg(r.header().maxLatE7), e7ToDeg(r.header().minLonE7), z, x0, y0);
    tileForLatLon(e7ToDeg(r.header().minLatE7), e7ToDeg(r.header().maxLonE7), z, x1, y1);
    for (uint32_t x = x0; x <= x1; x++)
      for (uint32_t y = y0; y <= y1; y++) {
        TileStatus st = r.readTile(z, x, y, t.data());
        if (st == TileStatus::Ok) ok++;
        else if (st == TileStatus::Corrupt) bad++;
      }
  }
  printf("interop: %s: %d tiles decoded, %d corrupt (header says %u)\n", path, ok, bad,
         (unsigned)r.header().tileCount);
  CHECK(bad == 0);
  CHECK(ok > 0 && (uint32_t)ok <= r.header().tileCount);
}


// ------------------------------------------------------------ 1.3.0 speed
struct PanHost : AppHost {
  std::vector<uint8_t> pack;
  std::string gpx;
  int listFiles(const char *dir, const char *ext, char names[][kNameLen], int max) override {
    if (max <= 0) return 0;
    if (!strcmp(dir, TS_MAPS_DIR) && !strcmp(ext, ".tpk")) {
      snprintf(names[0], kNameLen, "p.tpk");
      return 1;
    }
    if (!strcmp(dir, TS_TRAILS_DIR) && !strcmp(ext, ".gpx") && !gpx.empty()) {
      snprintf(names[0], kNameLen, "p.gpx");
      return 1;
    }
    return 0;
  }
  RandomAccessFile *openFile(const char *path) override {
    if (!strcmp(path, "/maps/p.tpk")) return new MemFile(pack);
    if (!strcmp(path, "/trails/p.gpx")) {
      std::vector<uint8_t> b(gpx.begin(), gpx.end());
      return new MemFile(b);
    }
    return nullptr;
  }
};

// A tile with every gray: forest blocks, 1 px and 2 px "contours", a water
// block, black lines, at positions that depend on the seed.
static std::vector<uint8_t> grayTile(int seed) {
  std::vector<uint8_t> fb(16384);
  Canvas c(256, 256, fb.data());
  c.clear(kWhite);
  c.fillRect((seed * 37) % 160, (seed * 53) % 160, 90, 70, kLight);
  for (int k = 0; k < 6; k++) c.line(0, (seed * 11 + k * 40) % 256, 255, (seed * 29 + k * 40 + 30) % 256, kDark);
  c.thickLine(10, (seed * 17) % 256, 245, (seed * 31) % 256, 1, kDark);
  c.fillRect((seed * 71) % 200, (seed * 13) % 200, 40, 30, kDark);
  c.line((seed * 19) % 256, 0, (seed * 23) % 256, 255, kBlack);
  return fb;
}

static void makePanApp(PanHost &h, TileCache &c, MapApp &app, bool withTrail) {
  std::vector<TpkTileIn> tiles;
  uint32_t x0, y0;
  tileForLatLon(22.31, 103.85, 14, x0, y0);
  int seed = 1;
  for (int dy = -3; dy <= 3; dy++)
    for (int dx = -5; dx <= 5; dx++) tiles.push_back({14, x0 + dx, y0 + dy, grayTile(seed++)});
  tileForLatLon(22.31, 103.85, 15, x0, y0);
  for (int dy = -2; dy <= 2; dy++)
    for (int dx = -3; dx <= 3; dx++) tiles.push_back({15, x0 + dx, y0 + dy, grayTile(seed++)});
  h.pack = buildTpk(tiles, kCompRLU, degToE7(22.25), degToE7(103.78), degToE7(22.37), degToE7(103.92));
  if (withTrail)
    h.gpx = "<gpx><trk><trkseg><trkpt lat='22.300' lon='103.830'/><trkpt lat='22.315' lon='103.850'/>"
            "<trkpt lat='22.305' lon='103.875'/><trkpt lat='22.320' lon='103.890'/></trkseg></trk>"
            "<wpt lat='22.312' lon='103.852'><name>Peak</name><desc>peak</desc></wpt></gpx>";
  c.init(60, malloc, free);
  app.begin(h, c, nullptr, nullptr);
  WorldPt p = latLonToWorld(22.31, 103.85);
  app.viewport().cu = p.u;
  app.viewport().cv = p.v;
  app.viewport().setZoom(14);
}

static void testButtonLogic() {
  const bool none[6] = {false, false, false, false, false, false};
  auto with = [](int i, int j = -1) {
    static bool d[6];
    for (int k = 0; k < 6; k++) d[k] = (k == i || k == j);
    return (const bool *)d;
  };
  const int U = 0, D = 1, L = 2, R = 3, A = 4, B = 5;
  ButtonEvent ev;
  // Immediate mode: a press reports on the first low reading.
  {
    ButtonLogic bl(30, 700, 90);
    bl.setImmediate(true);
    bl.setChord(Button::Left, Button::B);
    bl.begin(none, 0);
    bl.sample(with(R), 100);
    CHECK(bl.next(ev) && ev.button == Button::Right && ev.press == Press::Short);
    CHECK(!bl.next(ev));
    bl.sample(none, 105);  // bounce: ignored
    bl.sample(with(R), 107);
    bl.sample(with(R), 300);
    CHECK(!bl.next(ev));
    bl.sample(none, 320);
    bl.sample(none, 360);  // released (stable 30 ms): no second event
    CHECK(!bl.next(ev));
    // held: Short at once, Long after 700 ms, nothing at release
    bl.sample(with(U), 1000);
    CHECK(bl.next(ev) && ev.button == Button::Up && ev.press == Press::Short);
    bl.sample(with(U), 1699);
    CHECK(!bl.next(ev));
    bl.sample(with(U), 1700);
    CHECK(bl.next(ev) && ev.button == Button::Up && ev.press == Press::Long);
    bl.sample(none, 1800);
    bl.sample(none, 1840);
    CHECK(!bl.next(ev));
    // Chord buttons wait for the window: lone B reports after 90 ms...
    bl.sample(with(B), 2000);
    bl.sample(with(B), 2089);
    CHECK(!bl.next(ev));
    bl.sample(with(B), 2090);
    CHECK(bl.next(ev) && ev.button == Button::B && ev.press == Press::Short);
    bl.sample(with(B), 2700);
    CHECK(bl.next(ev) && ev.button == Button::B && ev.press == Press::Long);
    bl.sample(none, 2800);
    bl.sample(none, 2840);
    // ...a quick lone tap on LEFT reports at release...
    bl.sample(with(L), 3000);
    bl.sample(none, 3040);
    bl.sample(none, 3075);
    CHECK(bl.next(ev) && ev.button == Button::Left && ev.press == Press::Short);
    CHECK(!bl.next(ev));
    // ...and LEFT then B within the window is the chord: nothing reported,
    // not even Long, however long it is held.
    bl.sample(with(L), 4000);
    bl.sample(with(L, B), 4060);
    CHECK(bl.chordDown());
    bl.sample(with(L, B), 6500);
    CHECK(!bl.next(ev));
    bl.sample(none, 6600);
    bl.sample(none, 6640);
    CHECK(!bl.next(ev));
    // UP + DOWN (not the chord) pan at once, both.
    bl.sample(with(U, D), 7000);
    int n = 0;
    while (bl.next(ev)) n++;
    CHECK(n == 2);
    bl.sample(none, 7100);
    bl.sample(none, 7140);
    // A button held at begin() never reports.
    ButtonLogic b2(30, 700, 90);
    b2.setImmediate(true);
    b2.begin(with(A), 0);
    b2.sample(with(A), 2000);
    CHECK(!b2.next(ev));
  }
  // Release mode (update mode, 1.2.0 behaviour): debounced, Short on release,
  // Long replaces Short; isDown for the UP + DOWN hold.
  {
    ButtonLogic bl(30, 700, 90);
    bl.setChord(Button::Left, Button::B);
    bl.begin(none, 0);
    bl.sample(with(A), 100);
    bl.sample(with(A), 120);
    CHECK(!bl.isDown(Button::A));
    bl.sample(with(A), 130);
    CHECK(bl.isDown(Button::A));
    CHECK(!bl.next(ev));
    bl.sample(none, 200);
    bl.sample(none, 230);
    CHECK(bl.next(ev) && ev.button == Button::A && ev.press == Press::Short);
    bl.sample(with(B), 300);
    bl.sample(with(B), 330);
    bl.sample(with(B), 1030);
    CHECK(bl.next(ev) && ev.press == Press::Long);
    bl.sample(none, 1100);
    bl.sample(none, 1130);
    CHECK(!bl.next(ev));
    bl.sample(with(U, D), 2000);
    bl.sample(with(U, D), 2030);
    CHECK(bl.isDown(Button::Up) && bl.isDown(Button::Down));
  }
}

static void testFrameGate() {
  FrameGate<ChangeKind> g;
  CHECK(!g.any());
  g.add(ChangeKind::Pan);
  g.add(ChangeKind::Overlay);
  g.add(ChangeKind::Zoom);
  CHECK(g.any() && g.pending == ChangeKind::Zoom);  // merged: the biggest change
  CHECK(g.dropStale(true));                          // new input: drop the frame
  CHECK(g.dropStale(true));
  CHECK(!g.dropStale(true));  // but not forever
  CHECK(g.take() == ChangeKind::Zoom);
  CHECK(!g.any() && g.skipped == 0);
  g.add(ChangeKind::Pan);
  CHECK(!g.dropStale(false));

  // Three presses queued while a frame was drawing: applied together, one
  // frame shows the end state (three pans right).
  PanHost h;
  TileCache c;
  MapApp app(800, 480);
  makePanApp(h, c, app, false);
  const uint32_t u0 = app.viewport().cu;
  ButtonLogic bl(30, 700, 90);
  bl.setImmediate(true);
  const bool none[6] = {false, false, false, false, false, false};
  const bool right[6] = {false, false, false, true, false, false};
  bl.begin(none, 0);
  for (int i = 0; i < 3; i++) {
    bl.sample(right, 100 + i * 200);
    bl.sample(none, 150 + i * 200);
    bl.sample(none, 190 + i * 200);
  }
  FrameGate<ChangeKind> g2;
  ButtonEvent ev;
  int frames = 0;
  while (bl.next(ev)) g2.add(app.onButton(ev.button, ev.press, 800));
  if (g2.any()) {
    g2.take();
    frames++;
  }
  CHECK(frames == 1);
  CHECK(app.viewport().cu > u0);
  CHECK(worldToPixel(app.viewport().cu, 14) - worldToPixel(u0, 14) == 3 * 400);
}

static void testLongPressUndo() {
  PanHost h;
  TileCache c;
  MapApp app(800, 480);
  makePanApp(h, c, app, false);
  CHECK(app.viewport().z == 14);
  // Long B: its Short zoomed out first (if the pack had a lower zoom); the
  // Long opens the menu at the zoom from before. Here z14 is the lowest, so
  // Short says "Min zoom" and Long just opens the menu.
  CHECK(app.onButton(Button::B, Press::Short, 10) == ChangeKind::Overlay);
  CHECK(app.onButton(Button::B, Press::Long, 710) == ChangeKind::Screen);
  CHECK(app.screen() == MapApp::Screen::Menu && app.viewport().z == 14);
  app.onButton(Button::B, Press::Short, 800);  // close
  // Long A: Short zooms in to z15, Long takes it back and starts GPS search.
  CHECK(app.onButton(Button::A, Press::Short, 1000) == ChangeKind::Zoom);
  CHECK(app.viewport().z == 15);
  CHECK(app.onButton(Button::A, Press::Long, 1700) == ChangeKind::Zoom);
  CHECK(app.viewport().z == 14 && app.gpsWanted());
  // From z15: Short B zooms out to z14, Long B undoes it and opens the menu.
  app.onButton(Button::A, Press::Short, 2000);
  CHECK(app.viewport().z == 15);
  CHECK(app.onButton(Button::B, Press::Short, 2100) == ChangeKind::Zoom);
  CHECK(app.viewport().z == 14);
  CHECK(app.onButton(Button::B, Press::Long, 2800) == ChangeKind::Screen);
  CHECK(app.viewport().z == 15 && app.screen() == MapApp::Screen::Menu);
  // In the menu a held button does nothing more.
  CHECK(app.onButton(Button::Down, Press::Short, 2900) == ChangeKind::Overlay);
  CHECK(app.onButton(Button::Down, Press::Long, 3600) == ChangeKind::None);
  app.onButton(Button::B, Press::Short, 3700);
  // A held D-pad button: half a screen at once, another half on Long.
  const int64_t x0 = worldToPixel(app.viewport().cu, app.viewport().z);
  app.onButton(Button::Right, Press::Short, 4000);
  CHECK(worldToPixel(app.viewport().cu, app.viewport().z) - x0 == 400);
  app.onButton(Button::Right, Press::Long, 4700);
  CHECK(worldToPixel(app.viewport().cu, app.viewport().z) - x0 == 800);
}

static void testPanReuse() {
  for (int bwMode = 0; bwMode < 2; bwMode++) {
    PanHost h1, h2;
    TileCache c1, c2;
    MapApp a(800, 480), b(800, 480);
    makePanApp(h1, c1, a, true);
    makePanApp(h2, c2, b, true);
    const DisplayMode dm = bwMode ? DisplayMode::Fast : DisplayMode::Gray;
    a.setDisplayMode(dm, true);
    b.setDisplayMode(dm, true);
    std::vector<uint8_t> lg1(96000), lb1(96000), lg2(96000), lb2(96000), f1(96000), f2(96000);
    a.setLayerBuffers(lg1.data(), lb1.data());
    b.setLayerBuffers(lg2.data(), lb2.data());
    Canvas ca(800, 480, f1.data()), cb(800, 480, f2.data());
    a.render(ca);
    CHECK(!a.lastLayerResult().reused);
    // Pans: a reuses its layer, b redraws at the same view; frames must match.
    const char *keys = "RRDLUUL";
    bool allSame = true, allReused = true;
    for (const char *k = keys; *k; k++) {
      Button bt = *k == 'R' ? Button::Right : *k == 'L' ? Button::Left : *k == 'U' ? Button::Up : Button::Down;
      a.onButton(bt, Press::Short, 100);
      b.onButton(bt, Press::Short, 100);
      a.render(ca);
      allReused = allReused && a.lastLayerResult().reused && a.lastLayerResult().drawnPx < 800 * 480;
      b.setLayerBuffers(lg2.data(), lb2.data());  // forget: full redraw
      b.render(cb);
      allSame = allSame && f1 == f2;
    }
    CHECK(allReused);
    CHECK(allSame);
    // A zoom redraws the layer.
    a.onButton(Button::A, Press::Short, 200);
    a.render(ca);
    CHECK(!a.lastLayerResult().reused);
    // Without a layer the gray frame is the same as with one.
    if (!bwMode) {
      PanHost h3;
      TileCache c3;
      MapApp n(800, 480);
      makePanApp(h3, c3, n, true);
      n.setDisplayMode(DisplayMode::Gray, true);
      for (const char *k = keys; *k; k++) {
        Button bt = *k == 'R' ? Button::Right : *k == 'L' ? Button::Left : *k == 'U' ? Button::Up : Button::Down;
        n.onButton(bt, Press::Short, 100);
      }
      n.onButton(Button::A, Press::Short, 200);
      std::vector<uint8_t> f3(96000);
      Canvas cn(800, 480, f3.data());
      n.render(cn);
      CHECK(f3 == f1);
    }
    if (bwMode) {
      // B&W frames hold only black and white.
      bool bw = true;
      for (int y = 0; y < 480 && bw; y++)
        for (int x = 0; x < 800; x++) {
          uint8_t v = ca.get(x, y);
          if (v == kDark || v == kLight) {
            // the scale bar and status strip use only black/white too; any gray is a bug
            bw = false;
            break;
          }
        }
      CHECK(bw);
    }
  }
}

static void testBlitAndConvert() {
  // Unaligned blit (2 bpp shifts) == pixel by pixel.
  std::vector<uint8_t> t = grayTile(7), fa(64 * 300 / 4 * 4), fb2;
  for (int off = 0; off < 4; off++) {
    std::vector<uint8_t> a(300 * 280 / 4), b(300 * 280 / 4);
    Canvas ca(300, 280, a.data()), cb(300, 280, b.data());
    ca.clear(kWhite);
    cb.clear(kWhite);
    ca.setClip(5, 3, 290, 270);
    cb.setClip(5, 3, 290, 270);
    ca.blitTile(t.data(), 13 + off, 9);
    for (int y = 0; y < 256; y++)
      for (int x = 0; x < 256; x++) cb.set(13 + off + x, 9 + y, (t[y * 64 + (x >> 2)] >> (6 - 2 * (x & 3))) & 3);
    CHECK(a == b);
  }
  // convertToBW in strips == in one go (neighbours read across the seams).
  std::vector<uint8_t> src(96000), d1(96000), d2(96000);
  Canvas cs(800, 480, src.data());
  cs.resetClip();
  for (int ty = 0; ty < 2; ty++)
    for (int tx = 0; tx < 4; tx++) {
      std::vector<uint8_t> tt = grayTile(tx + ty * 4 + 3);
      cs.blitTile(tt.data(), tx * 200 - 30, ty * 256 - 20);
    }
  for (int st = 0; st < 2; st++) {
    const MonoStyle &ms = st ? kMonoHigh : kMonoLow;
    convertToBW(src.data(), d1.data(), 800, 480, 0, 0, 800, 480, ms);
    memset(d2.data(), 0x55, d2.size());
    convertToBW(src.data(), d2.data(), 800, 480, 0, 0, 400, 480, ms);
    convertToBW(src.data(), d2.data(), 800, 480, 400, 0, 800, 200, ms);
    convertToBW(src.data(), d2.data(), 800, 480, 400, 200, 800, 480, ms);
    CHECK(d1 == d2);
  }
  // Low detail: forest white, 1 px dark lines gone, 2 px lines and water edges
  // black, water inside mostly white; High keeps the 1 px lines.
  std::vector<uint8_t> g(32 * 24 / 4), o(32 * 24 / 4);
  Canvas cg(32, 24, g.data());
  cg.clear(kWhite);
  cg.hline(0, 31, 2, kDark);                  // 1 px contour
  cg.fillRect(0, 5, 32, 2, kDark);            // 2 px index contour
  cg.fillRect(2, 10, 12, 12, kDark);          // water
  cg.fillRect(18, 10, 12, 12, kLight);        // forest
  convertToBW(g.data(), o.data(), 32, 24, 0, 0, 32, 24, kMonoLow);
  Canvas co(32, 24, o.data());
  int thin = 0, idx = 0, forest = 0, waterIn = 0;
  for (int x = 2; x < 30; x++) thin += co.get(x, 2) == kBlack, idx += co.get(x, 5) == kBlack;
  for (int y = 11; y < 21; y++)
    for (int x = 19; x < 29; x++) forest += co.get(x, y) == kBlack;
  for (int y = 11; y < 21; y++)
    for (int x = 3; x < 13; x++) waterIn += co.get(x, y) == kBlack;
  CHECK(thin == 0);
  CHECK(idx == 28);
  CHECK(forest == 0);
  CHECK(waterIn > 0 && waterIn <= 20);  // a line every 6th row
  CHECK(co.get(2, 15) == kBlack && co.get(13, 15) == kBlack);  // outline
  convertToBW(g.data(), o.data(), 32, 24, 0, 0, 32, 24, kMonoHigh);
  thin = 0;
  for (int x = 2; x < 30; x++) thin += co.get(x, 2) == kBlack;
  CHECK(thin == 28);
  // packTo1bpp: black and dark -> 0, light and white -> 1.
  uint8_t px[2] = {0x1B, 0xE4}, out1 = 0;  // 0 1 2 3 | 3 2 1 0
  packTo1bpp(px, 8, 1, &out1);
  CHECK(out1 == 0x3C);
}

static void testPrefetchAndMenu() {
  PanHost h;
  TileCache c;
  MapApp app(800, 480);
  makePanApp(h, c, app, false);
  std::vector<uint8_t> lg(96000), lb(96000), f(96000);
  app.setLayerBuffers(lg.data(), lb.data());
  Canvas cv(800, 480, f.data());
  app.render(cv);
  const uint32_t m0 = c.misses;
  int steps = 0;
  while (app.prefetchStep() && steps < 100) steps++;
  CHECK(steps > 10);
  CHECK(c.prefetched > 0 && c.misses == m0);  // prefetches are not render misses
  // The tiles a right pan needs are now cached: the pan decodes nothing.
  app.onButton(Button::Right, Press::Short, 10);
  const uint32_t m1 = c.misses;
  app.render(cv);
  CHECK(c.misses == m1);
  CHECK(app.lastLayerResult().reused);
  // Menu highlight: an outline, not a filled black bar.
  app.onButton(Button::B, Press::Long, 20);
  app.render(cv);
  int black = 0;
  const int bh = 64 + 9 * 38, x0 = (800 - 420) / 2, y0 = (480 - bh) / 2 - 10, ry = y0 + 52;
  for (int y = ry + 3; y < ry + 32; y++)
    for (int x = x0 + 40; x < x0 + 400; x++) black += cv.get(x, y) == kBlack;
  CHECK(black < 360 * 29 / 4);
}


// ------------------------------------------------------------ 1.3.1 input
static void testTapWhileBusy() {
  const bool none[6] = {false, false, false, false, false, false};
  ButtonEvent ev;
  // Immediate mode: a 20 ms tap that began and ended inside a 500 ms busy
  // stretch (edges latched by the interrupt, replayed afterwards) still acts,
  // timed at its press-down.
  {
    ButtonLogic bl(30, 700, 90);
    bl.setImmediate(true);
    bl.setChord(Button::Left, Button::B);
    bl.begin(none, 0);
    bl.sample(none, 1000);  // last look before the busy stretch
    bl.edge(0, true, 1200);  // UP down
    bl.edge(0, false, 1220); // UP up
    bl.sample(none, 1500);   // busy stretch over
    CHECK(bl.next(ev) && ev.button == Button::Up && ev.press == Press::Short && ev.at == 1200);
    CHECK(!bl.next(ev));
    // Two taps in one busy stretch are two presses (they used to merge into
    // one hold when the release fell inside the stretch).
    bl.edge(0, true, 2000);
    bl.edge(0, false, 2060);
    bl.edge(0, true, 2150);
    bl.edge(0, false, 2210);
    bl.sample(none, 2600);
    int n = 0;
    while (bl.next(ev)) n += ev.button == Button::Up && ev.press == Press::Short;
    CHECK(n == 2);
    // Contact bounce right after the press: one press.
    bl.edge(3, true, 3000);
    bl.edge(3, false, 3002);
    bl.edge(3, true, 3003);
    bl.edge(3, false, 3040);
    bl.sample(none, 3400);
    n = 0;
    while (bl.next(ev)) n++;
    CHECK(n == 1);
    // A press held through the whole stretch: Short at the press, Long at 0.7 s.
    bl.edge(4, true, 4000);
    bl.edge(4, false, 4800);
    bl.sample(none, 5000);
    CHECK(bl.next(ev) && ev.press == Press::Short && ev.at == 4000);
    CHECK(bl.next(ev) && ev.press == Press::Long && ev.at == 4700);
    // LEFT + B pressed together during a busy stretch: the chord, no action.
    bl.edge(2, true, 6000);
    bl.edge(5, true, 6040);
    bool lb[6] = {false, false, true, false, false, true};
    bl.sample(lb, 6500);
    CHECK(bl.chordDown());
    CHECK(!bl.next(ev));
    bl.edge(2, false, 9000);
    bl.edge(5, false, 9005);
    bl.sample(none, 9100);
    CHECK(!bl.next(ev));
    // A lone LEFT tap inside a busy stretch, shorter than the chord window:
    // reported at its release, timed at its press.
    bl.edge(2, true, 10000);
    bl.edge(2, false, 10040);
    bl.sample(none, 10500);
    CHECK(bl.next(ev) && ev.button == Button::Left && ev.at == 10000);
  }
  // Release mode (update mode): a 50 ms tap inside a busy stretch is a press;
  // a 10 ms glitch is not (debounce), as before.
  {
    ButtonLogic bl(30, 700, 90);
    bl.begin(none, 0);
    bl.edge(5, true, 1000);
    bl.edge(5, false, 1050);
    bl.sample(none, 1600);
    CHECK(bl.next(ev) && ev.button == Button::B && ev.press == Press::Short);
    bl.edge(5, true, 2000);
    bl.edge(5, false, 2010);
    bl.sample(none, 2600);
    CHECK(!bl.next(ev));
    // The UP + DOWN Keep hold still reads as held.
    bl.edge(0, true, 3000);
    bl.edge(1, true, 3005);
    bool ud[6] = {true, true, false, false, false, false};
    bl.sample(ud, 3100);
    CHECK(bl.isDown(Button::Up) && bl.isDown(Button::Down));
  }
}

static void testPrefetchYields() {
  PanHost h;
  TileCache c;
  MapApp app(800, 480);
  makePanApp(h, c, app, false);
  std::vector<uint8_t> lg(96000), lb(96000), f(96000);
  app.setLayerBuffers(lg.data(), lb.data());
  Canvas cv(800, 480, f.data());
  app.render(cv);
  // A press is latched: prefetch does nothing, caches nothing.
  volatile bool edge = true;
  const uint32_t p0 = c.prefetched;
  CHECK(!app.prefetchStep(&edge));
  CHECK(c.prefetched == p0);
  // Cleared: it works again, tile by tile.
  edge = false;
  CHECK(app.prefetchStep(&edge));
  CHECK(c.prefetched == p0 + 1);
  // A press arriving in the middle of a decode abandons it: nothing cached
  // for that tile (it is not marked corrupt), and the next step retries it.
  struct FlagFile : RandomAccessFile {
    RandomAccessFile *in;
    volatile bool *flag;
    int reads = 0;
    uint32_t size() const override { return in->size(); }
    bool readAt(uint32_t off, void *dst, uint32_t n) override {
      if (++reads == 3) *flag = true;  // the button goes down during the decode
      return in->readAt(off, dst, n);
    }
  };
  TpkReader pr;
  MemFile *mf = new MemFile(h.pack);
  FlagFile *ff = new FlagFile;
  ff->in = mf;
  ff->flag = &edge;
  CHECK(pr.open(ff, 1 << 20) == TpkOpenError::None);
  TileCache c2;
  c2.init(8, malloc, free);
  uint32_t x0, y0;
  tileForLatLon(22.31, 103.85, 14, x0, y0);
  ff->reads = 0;
  edge = false;
  CHECK(c2.prefetch(pr, 14, x0, y0, &edge) == TileStatus::Aborted);
  CHECK(!c2.contains(14, x0, y0));
  edge = false;
  ff->reads = 100;
  CHECK(c2.prefetch(pr, 14, x0, y0, &edge) == TileStatus::Ok);
  CHECK(c2.contains(14, x0, y0));
  pr.close();
  delete mf;
  // The current view's tiles survive a full run of prefetch.
  edge = false;
  int steps = 0;
  while (app.prefetchStep(&edge) && steps < 200) steps++;
  const uint32_t m = c.misses;
  app.render(cv);  // same view: no tile decoded again
  app.setLayerBuffers(lg.data(), lb.data());  // force a full layer redraw
  app.render(cv);
  CHECK(c.misses == m);
}

static void testCompassGate() {
  CompassGate g;
  CHECK(g.due(0, 1000));  // first read at once
  g.report(true, 0);
  CHECK(!g.due(999, 1000) && g.due(1000, 1000) && g.answering());
  g.report(false, 1000);  // fails: next try after 2 s
  CHECK(!g.answering());
  CHECK(!g.due(2999, 1000) && g.due(3000, 1000));
  g.report(false, 3000);  // fails again: 10 s
  CHECK(!g.due(12999, 1000) && g.due(13000, 1000));
  g.report(false, 13000);
  CHECK(!g.due(22999, 100) && g.due(23000, 100));  // calibration's fast period does not shorten the back-off
  g.report(true, 23000);  // answers again: normal period
  CHECK(g.answering() && g.due(23100, 100) && !g.due(23999, 1000));
  // Status screen line.
  PanHost h;
  TileCache c;
  MapApp app(800, 480);
  makePanApp(h, c, app, false);
  app.setMagPresent(true);
  app.setMagAnswering(false);
  std::vector<uint8_t> f(96000);
  Canvas cv(800, 480, f.data());
  app.onButton(Button::B, Press::Long, 10);
  for (int i = 0; i < 4; i++) app.onButton(Button::Down, Press::Short, 20);
  CHECK(app.onButton(Button::A, Press::Short, 30) == ChangeKind::Page);
  app.render(cv);
}

static void testChargeTrend() {
  using ts::ChargeTrend;
  ChargeTrend t;
  CHECK(!t.charging());
  // steady pack with a little noise: never charging
  const float noisy[] = {3.80f, 3.81f, 3.79f, 3.80f, 3.82f, 3.80f, 3.79f, 3.81f, 3.80f, 3.80f, 3.81f, 3.79f};
  for (float v : noisy) {
    t.add(v);
    CHECK(!t.charging());
  }
  // one low reading and back is not a charger
  t.add(3.75f);
  t.add(3.80f);
  CHECK(!t.charging());
  // charger plugged in: a step up, seen on the first reading after it
  t.add(3.80f);
  t.add(3.86f);
  CHECK(t.charging());
  // stays on while it climbs and wobbles
  for (float v : {3.87f, 3.86f, 3.88f, 3.90f, 3.89f, 3.95f, 4.05f}) {
    t.add(v);
    CHECK(t.charging());
  }
  // unplugged: a step down
  t.add(4.00f);
  CHECK(!t.charging());
  for (float v : {4.00f, 3.99f, 4.00f, 4.00f}) {
    t.add(v);
    CHECK(!t.charging());
  }
  // a slow climb with no step is caught over a full history
  ChargeTrend s;
  float v = 3.700f;
  bool seen = false;
  for (int i = 0; i < 20; i++) {
    s.add(v);
    v += 0.005f;
    seen = seen || s.charging();
  }
  CHECK(seen);
  // across a deep sleep: charger plugged in while asleep
  ChargeTrend w;
  w.restore(3.70f, false);
  w.add(3.76f);
  CHECK(w.charging());
  // still charging on waking, then unplugged
  ChargeTrend w2;
  w2.restore(3.90f, true);
  w2.add(3.93f);
  CHECK(w2.charging());
  w2.add(3.88f);
  CHECK(!w2.charging());
  // first boot (no stored reading) and a missing pack
  ChargeTrend w3;
  w3.restore(0, true);
  w3.add(3.9f);
  CHECK(!w3.charging());
  w2.restore(3.9f, true);
  w2.add(0.1f);
  CHECK(!w2.charging());
}

int main() {
  testMercator();
  testViewport();
  testRluWorkedExample();
  testRluCorrupt();
  testRluRoundTrip();
  testTpk(kCompRLU, 1 << 20);
  testTpk(kCompRLU, 0);
  testTpk(kCompNone, 1 << 20);
  testTpkBad();
  testTpkFileSearchReads();
  testTileCache();
  testGpx();
  testFold();
  testNmea();
  testCompass();
  testBmm150();
  testRefreshPolicy();
  testDither();
  testLabels();
  testButtonLogic();
  testFrameGate();
  testLongPressUndo();
  testPanReuse();
  testBlitAndConvert();
  testPrefetchAndMenu();
  testTapWhileBusy();
  testPrefetchYields();
  testCompassGate();
  testScale();
  testAppFlow();
  testUpdateMenu();
  testUpdateLogic();
  testConverterSample();
  testChargeTrend();
  printf("%d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
