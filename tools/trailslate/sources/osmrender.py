"""Local renderer: draws tiles from OpenStreetMap vector data (Overpass API) plus contours from open DEM tiles.

Why: no tile server is involved, so no tile usage policy is strained; the style is designed for 4-gray e-ink
instead of being squashed from colour; flat fills compress far better than raster tiles.

Data:
- OSM vector data: one Overpass API query per pack area (ODbL, attribution "(c) OpenStreetMap contributors").
- Elevation: Terrarium-encoded DEM tiles from the AWS Open Data "Terrain Tiles" set (Mapzen/Linux Foundation,
  public sources such as SRTM, free, no key). Contours are derived locally.
Both are cached under tools/cache/ so re-rendering with a different style costs no network traffic.
"""
import hashlib
import io
import json
import math
import os
import time

import numpy as np
import requests
from PIL import Image, ImageDraw, ImageFont

from ..tiles import TILE, lonlat_to_pixel, pixel_to_lonlat, tiles_for_bbox
from .base import CACHE_ROOT, USER_AGENT, RateLimiter, SourceError, TileSource

OVERPASS_URL = os.environ.get("TRAILSLATE_OVERPASS", "https://overpass-api.de/api/interpreter")
TERRARIUM_URL = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png"

BLACK, DARK, LIGHT, WHITE = 0, 85, 170, 255
META = 8          # metatile size in tiles
BUFFER = 160      # px of context rendered around a metatile so lines and labels continue across edges

FONT_CANDIDATES = [
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/Library/Fonts/Arial.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "C:/Windows/Fonts/arial.ttf",
]
BOLD_CANDIDATES = [
    "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
    "C:/Windows/Fonts/arialbd.ttf",
]


def _font(cands, size, override=None):
    for p in ([override] if override else []) + cands:
        if p and os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default(size=size)


# ---------------------------------------------------------------- style tables (by zoom)

NICE_INTERVALS = [(10, 50), (20, 100), (25, 100), (50, 250), (100, 500), (200, 1000), (250, 1000), (500, 2500)]


def contour_interval(z, slope_m_per_px=None, min_spacing_px=8.0):
    """(interval_m, index_interval_m) for zoom z.

    With slope statistics (95th percentile elevation change per rendered pixel) the interval is chosen so that
    steep slopes still have about min_spacing_px between lines; otherwise a fixed table is used. Dense contours are
    both unreadable on e-ink and expensive to compress.
    """
    if slope_m_per_px is None:
        table = {11: 200, 12: 100, 13: 50, 14: 25, 15: 20}
        want = table.get(z, 200 if z < 11 else 10)
    else:
        want = slope_m_per_px * min_spacing_px
    for iv, idx in NICE_INTERVALS:
        if iv >= want:
            return iv, idx
    return NICE_INTERVALS[-1]


ROAD_CLASSES = {
    # class: (min_zoom, kind)
    "motorway": (8, "major"), "trunk": (8, "major"), "primary": (9, "major"),
    "motorway_link": (11, "major"), "trunk_link": (11, "major"), "primary_link": (12, "major"),
    "secondary": (10, "mid"), "secondary_link": (12, "mid"), "tertiary": (11, "mid"), "tertiary_link": (13, "mid"),
    "unclassified": (12, "minor"), "residential": (13, "minor"), "living_street": (14, "minor"),
    "service": (14, "minor"), "road": (13, "minor"),
    "track": (12, "track"),
    "path": (12, "path"), "footway": (13, "path"), "bridleway": (12, "path"), "steps": (14, "path"),
    "cycleway": (13, "path"), "via_ferrata": (12, "path"),
}


# --detail low (2026-12-08, for the 1-bit Fast B&W screen): unclassified
# roads from z14, residential from z15, service roads and living streets only
# at z16, buildings only at z16. Trails, tracks, paths and the bigger roads are unchanged.
# --profile overview: which roads appear from which zoom (z9 is the whole province on one screen).
OVERVIEW_ROAD_MIN_ZOOM = {"motorway": 9, "trunk": 9, "primary": 10, "secondary": 11, "tertiary": 12,
                          "motorway_link": 12, "trunk_link": 12, "primary_link": 12}

LOW_DETAIL_MIN_ZOOM = {"unclassified": 14, "residential": 15, "road": 15, "living_street": 16, "service": 16}


def fold_name(s):
    """Lower-case ASCII letters and digits only (Vietnamese marks dropped), for matching names."""
    import unicodedata
    s = (s or "").replace("\u0111", "d").replace("\u0110", "D")
    s = unicodedata.normalize("NFKD", s)
    return "".join(c for c in s.lower() if c.isascii() and c.isalnum())


def road_width(kind, z):
    """(fill_px, casing_px) for cased roads, or line width for single lines."""
    s = max(0, z - 12)
    if kind == "major":
        return 3 + s * 2, 2
    if kind == "mid":
        return 2 + s * 2 - (1 if z <= 12 else 0), 1 if z <= 13 else 2
    if kind == "minor":
        return {13: 1, 14: 2, 15: 3}.get(z, 1 if z < 13 else 5), 1
    return (1 if z <= 14 else 2), 0


# ---------------------------------------------------------------- data fetching

# --profile overview (2026-12-10, for a whole province at z9 to z12): only what
# reads at those zooms. Bigger roads, rivers and canals, water and forest areas,
# towns, villages and suburbs, peaks. No tracks, paths, small roads, streams,
# buildings or small POIs. Light enough that a province (Hanoi, 3,360 km2 in a
# 7,000 km2 box) is a few polite queries instead of millions of objects.
OVERVIEW_CHUNK_KM2 = 2500
OVERVIEW_MIN_FOREST_PX2 = 400  # forest/rock rings with a smaller box (in px at the zoom drawn) are left out
OVERVIEW_MIN_WATER_PX2 = 36    # ponds likewise  # an overview area larger than this is fetched as several queries


def overpass_query_overview(s, w, n, e):
    bb = f"({s:.6f},{w:.6f},{n:.6f},{e:.6f})"
    return f"""[out:json][timeout:180];
(
  way["highway"~"^(motorway|trunk|primary|secondary|tertiary)(_link)?$"]{bb};
  way["waterway"~"^(river|canal)$"]{bb};
  way["natural"~"^(water|wood|bare_rock|scree)$"]{bb};
  relation["natural"~"^(water|wood)$"]{bb};
  way["landuse"~"^(forest|reservoir|basin)$"]{bb};
  relation["landuse"~"^(forest|reservoir)$"]{bb};
  way["waterway"="riverbank"]{bb};
  node["place"~"^(city|town|village|suburb)$"]{bb};
  node["natural"="peak"]{bb};
);
out geom qt;"""


def fetch_overpass_overview(bbox, offline=False):
    """Overview data for any size of area: split into a grid of chunks of at most OVERVIEW_CHUNK_KM2, one query
    each (each cached on its own), merged with duplicates (objects crossing a chunk edge) dropped."""
    w, s, e, n = bbox
    area_km2 = (e - w) * 111.32 * math.cos(math.radians((s + n) / 2)) * (n - s) * 110.57
    k = max(1, math.ceil(math.sqrt(area_km2 / OVERVIEW_CHUNK_KM2)))
    seen, elements = set(), []
    for i in range(k):
        for j in range(k):
            cw, ce = w + (e - w) * i / k, w + (e - w) * (i + 1) / k
            cs, cn = s + (n - s) * j / k, s + (n - s) * (j + 1) / k
            q = overpass_query_overview(cs, cw, cn, ce)
            data = _fetch_query(q, f"overview chunk {i * k + j + 1}/{k * k}", offline)
            for el in data.get("elements", []):
                key = (el["type"], el["id"])
                if key not in seen:
                    seen.add(key)
                    elements.append(el)
    return {"elements": elements}


def _fetch_query(q, what, offline):
    p = _cache_file(q)
    if p.exists():
        return json.loads(p.read_text())
    if offline:
        raise SourceError(f"Overpass data ({what}) is not cached and --offline is set")
    print(f"  overpass: fetching {what} (one query)...", flush=True)
    for attempt in range(4):
        r = requests.post(OVERPASS_URL, data={"data": q}, headers={"User-Agent": USER_AGENT}, timeout=240)
        if r.status_code == 200:
            break
        if r.status_code in (429, 502, 503, 504):
            time.sleep(45 * (attempt + 1))
            continue
        raise SourceError(f"overpass HTTP {r.status_code}: {r.text[:200]}")
    else:
        raise SourceError("overpass busy, try again later")
    data = r.json()
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(data))
    time.sleep(5)  # be gentle between chunk queries
    return data


def overpass_query(s, w, n, e, with_buildings):
    bb = f"({s:.6f},{w:.6f},{n:.6f},{e:.6f})"
    b = f'way["building"]{bb};' if with_buildings else ""
    return f"""[out:json][timeout:120];
(
  way["highway"]{bb};
  way["waterway"~"river|stream|canal|drain|brook"]{bb};
  way["natural"~"water|wood|bare_rock|scree"]{bb};
  relation["natural"~"water|wood"]{bb};
  way["landuse"~"forest|reservoir|basin"]{bb};
  relation["landuse"~"forest|reservoir"]{bb};
  way["waterway"="riverbank"]{bb};
  {b}
  node["place"~"city|town|village|hamlet|suburb|locality"]{bb};
  node["natural"~"peak|saddle|spring|cave_entrance"]{bb};
  node["tourism"~"viewpoint|camp_site|alpine_hut|wilderness_hut"]{bb};
  node["amenity"~"shelter|drinking_water"]{bb};
  node["historic"~"memorial|monument"]["name"]{bb};
  node["amenity"="place_of_worship"]["name"]{bb};
);
out geom qt;"""


def _cache_file(q):
    return CACHE_ROOT / "overpass" / f"{hashlib.sha1(q.encode()).hexdigest()[:16]}.json"


def fetch_overpass(bbox, with_buildings, offline=False):
    w, s, e, n = bbox
    q = overpass_query(s, w, n, e, with_buildings)
    p = _cache_file(q)
    if p.exists():
        return json.loads(p.read_text())
    if not with_buildings:  # a cached superset (same area with buildings) is just as good
        sup = _cache_file(overpass_query(s, w, n, e, True))
        if sup.exists():
            return json.loads(sup.read_text())
    if offline:
        raise SourceError("Overpass data for this area is not cached and --offline is set")
    area_km2 = (e - w) * 111.32 * math.cos(math.radians((s + n) / 2)) * (n - s) * 110.57
    if area_km2 > 5000:
        raise SourceError(f"area {area_km2:.0f} km2 is too large for one polite Overpass query (limit 5000). "
                          "Use a smaller bbox, or a local OSM extract (see SOURCES.md).")
    print(f"  overpass: fetching OSM data for {area_km2:.0f} km2 (one query)...", flush=True)
    for attempt in range(3):
        r = requests.post(OVERPASS_URL, data={"data": q}, headers={"User-Agent": USER_AGENT}, timeout=200)
        if r.status_code == 200:
            break
        if r.status_code in (429, 504):
            time.sleep(30 * (attempt + 1))
            continue
        raise SourceError(f"overpass HTTP {r.status_code}: {r.text[:200]}")
    else:
        raise SourceError("overpass busy, try again later")
    data = r.json()
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(data))
    return data


class DEM:
    """Terrarium DEM mosaic for an area at one zoom, sampled in Web Mercator pixel space."""

    def __init__(self, bbox, z, offline=False):
        self.z = z
        tiles = tiles_for_bbox(bbox, z)
        xs = sorted({t[0] for t in tiles})
        ys = sorted({t[1] for t in tiles})
        self.x0, self.y0 = xs[0], ys[0]
        w, h = len(xs) * TILE, len(ys) * TILE
        self.elev = np.zeros((h, w), np.float32)
        limiter = RateLimiter(0.1)
        sess = requests.Session()
        sess.headers["User-Agent"] = USER_AGENT
        for x, y in tiles:
            p = CACHE_ROOT / "terrarium" / str(z) / str(x) / f"{y}.png"
            if not p.exists():
                if offline:
                    raise SourceError("DEM tile not cached and --offline is set")
                limiter.wait()
                r = sess.get(TERRARIUM_URL.format(z=z, x=x, y=y), timeout=30)
                if r.status_code != 200:
                    raise SourceError(f"terrarium HTTP {r.status_code} for {z}/{x}/{y}")
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(r.content)
            a = np.asarray(Image.open(p).convert("RGB"), np.float32)
            e = a[..., 0] * 256 + a[..., 1] + a[..., 2] / 256 - 32768
            self.elev[(y - self.y0) * TILE:(y - self.y0 + 1) * TILE, (x - self.x0) * TILE:(x - self.x0 + 1) * TILE] = e
        self.elev = _box_blur(self.elev, 1)
        gy, gx = np.gradient(self.elev)
        self.slope_p95 = float(np.percentile(np.hypot(gx, gy), 95))  # metres per DEM pixel

    def slope_at_zoom(self, z):
        return self.slope_p95 * 2.0 ** (self.z - z)

    def sample(self, z, gx0, gy0, w, h):
        """Bilinear elevation grid for global pixel window at zoom z."""
        f = 2.0 ** (self.z - z)
        xs = (gx0 + np.arange(w) + 0.5) * f - self.x0 * TILE - 0.5
        ys = (gy0 + np.arange(h) + 0.5) * f - self.y0 * TILE - 0.5
        H, W = self.elev.shape
        xs = np.clip(xs, 0, W - 1.001)
        ys = np.clip(ys, 0, H - 1.001)
        xi = xs.astype(int)
        yi = ys.astype(int)
        fx = (xs - xi)[None, :]
        fy = (ys - yi)[:, None]
        e = self.elev
        a = e[yi][:, xi]
        b = e[yi][:, xi + 1]
        c = e[yi + 1][:, xi]
        d = e[yi + 1][:, xi + 1]
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def _box_blur(a, r):
    if r <= 0:
        return a
    k = 2 * r + 1
    p = np.pad(a, r, mode="edge")
    c = p.cumsum(0)
    c = np.vstack([np.zeros((1, c.shape[1]), c.dtype), c])
    v = (c[k:] - c[:-k]) / k
    c = v.cumsum(1)
    c = np.hstack([np.zeros((c.shape[0], 1), c.dtype), c])
    return (c[:, k:] - c[:, :-k]) / k


# ---------------------------------------------------------------- geometry helpers

def _join_rings(ways):
    """Join open way geometries (lists of (lon, lat)) into closed rings."""
    rings = []
    pool = [list(w) for w in ways if len(w) >= 2]
    while pool:
        cur = pool.pop(0)
        changed = True
        while cur[0] != cur[-1] and changed:
            changed = False
            for i, w in enumerate(pool):
                if w[0] == cur[-1]:
                    cur += w[1:]
                elif w[-1] == cur[-1]:
                    cur += w[-2::-1]
                elif w[-1] == cur[0]:
                    cur = w[:-1] + cur
                elif w[0] == cur[0]:
                    cur = w[:0:-1] + cur
                else:
                    continue
                pool.pop(i)
                changed = True
                break
        if len(cur) >= 4:
            rings.append(cur)
    return rings


class Features:
    def __init__(self, data):
        self.areas = []   # (cls, outers, inners)
        self.lines = []   # (cls, sub, coords, tags)
        self.points = []  # (cls, lon, lat, tags)
        for el in data.get("elements", []):
            t = el.get("tags", {})
            if el["type"] == "node":
                cls = self._point_class(t)
                if cls:
                    self.points.append((cls, el["lon"], el["lat"], t))
            elif el["type"] == "way" and "geometry" in el:
                g = [(p["lon"], p["lat"]) for p in el["geometry"]]
                self._way(t, g)
            elif el["type"] == "relation":
                cls = self._area_class(t)
                if not cls:
                    continue
                outer = [[(p["lon"], p["lat"]) for p in m["geometry"]] for m in el.get("members", [])
                         if m.get("type") == "way" and m.get("role") != "inner" and "geometry" in m]
                inner = [[(p["lon"], p["lat"]) for p in m["geometry"]] for m in el.get("members", [])
                         if m.get("type") == "way" and m.get("role") == "inner" and "geometry" in m]
                self.areas.append((cls, _join_rings(outer), _join_rings(inner)))

    @staticmethod
    def _area_class(t):
        if t.get("natural") == "wood" or t.get("landuse") == "forest":
            return "forest"
        if t.get("natural") == "water" or t.get("landuse") in ("reservoir", "basin") or t.get("waterway") == "riverbank":
            return "water"
        if t.get("natural") in ("bare_rock", "scree"):
            return "rock"
        if "building" in t:
            return "building"
        return None

    @staticmethod
    def _point_class(t):
        if t.get("natural") == "peak":
            return "peak"
        if t.get("place") in ("city", "town"):
            return "town"
        if t.get("place") in ("village", "suburb"):
            return "village"
        if t.get("place") in ("hamlet", "locality"):
            return "hamlet"
        if t.get("tourism") in ("camp_site",):
            return "camp"
        if t.get("tourism") in ("alpine_hut", "wilderness_hut") or t.get("amenity") == "shelter":
            return "shelter"
        if t.get("tourism") == "viewpoint":
            return "viewpoint"
        if t.get("natural") == "spring" or t.get("amenity") == "drinking_water":
            return "water_point"
        if t.get("natural") == "saddle":
            return "saddle"
        if t.get("historic") or t.get("amenity") == "place_of_worship":
            return "landmark"
        if t.get("natural") == "cave_entrance":
            return "cave"
        return None

    def _way(self, t, g):
        closed = len(g) >= 4 and g[0] == g[-1]
        hw = t.get("highway")
        if hw in ROAD_CLASSES and t.get("area") != "yes":
            self.lines.append(("road", hw, g, t))
            return
        wt = t.get("waterway")
        if wt in ("river", "stream", "canal", "drain", "brook"):
            self.lines.append(("water", wt, g, t))
            return
        cls = self._area_class(t)
        if cls and closed:
            self.areas.append((cls, [g], []))


# ---------------------------------------------------------------- renderer

class OSMRenderSource(TileSource):
    name = "osm-render"
    attribution = "(c) OpenStreetMap contributors (ODbL). Elevation: AWS Terrain Tiles (SRTM and others)"
    min_zoom = 8
    max_zoom = 17

    def __init__(self, offline=False, font=None, contours=True, dem_zoom=None, label_scale=1.0,
                 contour_spacing=8.0, detail="normal", skip_labels=None, profile="full"):
        # profile "overview" (2026-12-10): light query (see overpass_query_overview), any area size (fetched in
        # chunks), water and forest polygons smaller than about 3 x 3 px at a zoom are left out, and the contour
        # interval comes from the fixed table, because the slope statistics of a mostly flat province would give
        # an interval far too fine for its mountains.
        self.profile = profile
        # skip_labels: [(lon, lat, name)] of trail-file waypoints; a point
        # label (peak, village, ...) with the same name within 400 m is left
        # out, symbol and all, because the device draws that waypoint itself.
        self.detail = detail
        self.skip_labels = [(lon, lat, fold_name(n)) for lon, lat, n in (skip_labels or []) if fold_name(n)]
        self.contour_spacing = contour_spacing
        self.offline = offline
        self.font_path = font
        self.contours = contours
        self.dem_zoom = dem_zoom
        self.label_scale = label_scale
        self.features = None
        self.dem = None
        self._meta = {}

    def prepare(self, bbox, zooms):
        zmin, zmax = min(zooms), max(zooms)
        # Data area = union of the lowest-zoom tiles, so edge tiles are not half empty. The overview profile uses
        # the highest zoom instead: its lowest-zoom tiles reach far outside the area (a z9 tile is about 70 km)
        # and the data stops near the area's edge on purpose.
        dzoom = zmax if self.profile == "overview" else zmin
        tl = tiles_for_bbox(bbox, dzoom)
        x0 = min(t[0] for t in tl)
        x1 = max(t[0] for t in tl) + 1
        y0 = min(t[1] for t in tl)
        y1 = max(t[1] for t in tl) + 1
        w, n = pixel_to_lonlat(x0 * TILE, y0 * TILE, dzoom)
        e, s = pixel_to_lonlat(x1 * TILE, y1 * TILE, dzoom)
        self.data_bbox = (w, s, e, n)
        if self.profile == "overview":
            data = fetch_overpass_overview(self.data_bbox, offline=self.offline)
        else:
            data = fetch_overpass(self.data_bbox, with_buildings=zmax >= 15, offline=self.offline)
        self.features = Features(data)
        if self.contours:
            dz = self.dem_zoom or max(10, min(13, zmax - 1))
            self.dem = DEM(self.data_bbox, dz, offline=self.offline)
            self.contour_info = {z: self._contour_interval(z) for z in zooms}
            print("  contours (interval, index) m: " +
                  ", ".join(f"z{z} {iv}/{ix}" for z, (iv, ix) in self.contour_info.items()))
        self._proj_cache = {}

    def _contour_interval(self, z):
        if self.profile == "overview":
            return contour_interval(z)
        return contour_interval(z, self.dem.slope_at_zoom(z), self.contour_spacing)

    def _tiny(self, pts, min_px2):
        """Overview profile: a ring whose box is under min_px2 square pixels at this zoom is noise on the 1-bit
        screen and costs bytes (scattered wood patches in farmland were most of a z12 tile)."""
        if self.profile != "overview":
            return False
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        return (max(xs) - min(xs)) * (max(ys) - min(ys)) < min_px2

    def get_tile(self, z, x, y):
        if self.features is None:
            raise SourceError("prepare() must be called before get_tile()")
        mx, my = x // META, y // META
        key = (z, mx, my)
        if key not in self._meta:
            if len(self._meta) > 4:
                self._meta.pop(next(iter(self._meta)))
            self._meta[key] = self._render_meta(z, mx, my)
        img = self._meta[key]
        ox = (x - mx * META) * TILE + BUFFER
        oy = (y - my * META) * TILE + BUFFER
        return img.crop((ox, oy, ox + TILE, oy + TILE))

    # -- drawing

    def _render_meta(self, z, mx, my):
        n = 1 << z
        tiles_w = min(META, n - mx * META)
        tiles_h = min(META, n - my * META)
        gx0 = mx * META * TILE - BUFFER
        gy0 = my * META * TILE - BUFFER
        W = tiles_w * TILE + 2 * BUFFER
        H = tiles_h * TILE + 2 * BUFFER
        img = Image.new("L", (W, H), WHITE)
        d = ImageDraw.Draw(img)

        def proj(coords):
            out = []
            for lon, lat in coords:
                px, py = lonlat_to_pixel(lon, lat, z)
                out.append((px - gx0, py - gy0))
            return out

        def visible(pts):
            xs = [p[0] for p in pts]
            ys = [p[1] for p in pts]
            return max(xs) >= 0 and min(xs) <= W and max(ys) >= 0 and min(ys) <= H

        F = self.features
        # 1. land cover
        for cls, outers, inners in F.areas:
            if cls not in ("forest", "rock"):
                continue
            for ring in outers:
                pts = proj(ring)
                if visible(pts) and not self._tiny(pts, OVERVIEW_MIN_FOREST_PX2):
                    d.polygon(pts, fill=LIGHT)
            for ring in inners:
                pts = proj(ring)
                if visible(pts):
                    d.polygon(pts, fill=WHITE)
        a = np.asarray(img).copy()  # rock and scree currently share the forest fill

        # 2. contours
        if self.dem is not None and z >= 11:
            iv, idx = self._contour_interval(z)
            e = self.dem.sample(z, gx0, gy0, W, H)
            k = np.floor(e / iv).astype(np.int32)
            edge_r = np.zeros_like(k, bool)
            edge_d = np.zeros_like(k, bool)
            edge_r[:, :-1] = k[:, :-1] != k[:, 1:]
            edge_d[:-1, :] = k[:-1, :] != k[1:, :]
            kmax_r = np.zeros_like(k)
            kmax_r[:, :-1] = np.maximum(k[:, :-1], k[:, 1:])
            kmax_d = np.zeros_like(k)
            kmax_d[:-1, :] = np.maximum(k[:-1, :], k[1:, :])
            line = edge_r | edge_d
            every = idx // iv
            index = (edge_r & (kmax_r % every == 0)) | (edge_d & (kmax_d % every == 0))
            index_thick = index.copy()
            index_thick[1:, :] |= index[:-1, :]
            index_thick[:, 1:] |= index[:, :-1]
            # dark gray reads on both white and the light gray forest fill; index contours are 2 px
            a[line | index_thick] = DARK
        img = Image.fromarray(a, "L")
        d = ImageDraw.Draw(img)

        # 3. water areas (cover contours)
        for cls, outers, inners in F.areas:
            if cls != "water":
                continue
            for ring in outers:
                pts = proj(ring)
                if visible(pts) and not self._tiny(pts, OVERVIEW_MIN_WATER_PX2):
                    d.polygon(pts, fill=DARK)
            for ring in inners:
                pts = proj(ring)
                if visible(pts):
                    d.polygon(pts, fill=WHITE)
        # 4. waterways
        for cls, sub, g, t in F.lines:
            if cls != "water":
                continue
            if sub in ("stream", "drain", "brook") and z < 13:
                continue
            wdt = {"river": max(2, z - 10), "canal": 2}.get(sub, 1 if z < 16 else 2)
            pts = proj(g)
            if visible(pts):
                d.line(pts, fill=DARK, width=wdt, joint="curve")
        # 5. buildings
        if z >= (16 if self.detail == "low" else 15):
            for cls, outers, _ in F.areas:
                if cls == "building":
                    for ring in outers:
                        pts = proj(ring)
                        if visible(pts):
                            d.polygon(pts, fill=DARK, outline=BLACK)
        # 6. roads
        roads = [(ROAD_CLASSES[sub][1], sub, g, t) for cls, sub, g, t in F.lines
                 if cls == "road" and z >= self._road_min_zoom(sub)]
        rank = {"path": 0, "track": 1, "minor": 2, "mid": 3, "major": 4}
        roads.sort(key=lambda r: rank[r[0]])
        for kind, sub, g, t in roads:
            pts = proj(g)
            if not visible(pts):
                continue
            wd, cas = self._road_width(kind, z)
            if kind == "path":
                _dashed(d, pts, BLACK, wd, (3, 3) if wd == 1 else (6, 4))
            elif kind == "track":
                _dashed(d, pts, BLACK, wd, (8, 3) if wd == 1 else (12, 4))
            elif kind == "minor" and wd == 1:
                d.line(pts, fill=BLACK, width=1)
            else:
                d.line(pts, fill=BLACK, width=wd + 2 * cas, joint="curve")
        for kind, sub, g, t in roads:  # fills on top of all casings so junctions read cleanly
            if kind not in ("minor", "mid", "major"):
                continue
            wd, cas = self._road_width(kind, z)
            if (kind == "minor" and wd == 1) or cas == 0:  # cas 0: a plain line, no fill (overview)
                continue
            pts = proj(g)
            if visible(pts):
                d.line(pts, fill=LIGHT if kind == "major" else WHITE, width=wd, joint="curve")

        # 7. labels and symbols
        self._labels(img, d, z, proj, W, H)
        return img

    def _road_width(self, kind, z):
        if self.profile == "overview" and z <= 12:
            # thinner than the trail style: at these zooms a city is mostly roads, and every pixel of
            # line costs bytes. Up to z11 roads are plain black lines (no casing).
            if kind == "major":
                return ((2, 0) if z <= 10 else (3, 0)) if z <= 11 else (3, 1)
            return (1, 0) if z <= 11 else (1, 1)
        return road_width(kind, z)

    def _road_min_zoom(self, sub):
        if self.profile == "overview":
            return OVERVIEW_ROAD_MIN_ZOOM.get(sub, 99)
        z = ROAD_CLASSES[sub][0]
        if self.detail == "low":
            z = max(z, LOW_DETAIL_MIN_ZOOM.get(sub, z))
        return z

    def _is_waypoint(self, lon, lat, name, t):
        if not self.skip_labels:
            return False
        keys = {fold_name(name), fold_name(t.get("name", ""))} - {""}
        for wlon, wlat, wkey in self.skip_labels:
            dx = (lon - wlon) * 111320.0 * math.cos(math.radians(lat))
            dy = (lat - wlat) * 110540.0
            if dx * dx + dy * dy <= 400.0 ** 2 and wkey in keys:
                return True
        return False

    def _labels(self, img, d, z, proj, W, H):
        if z < 11:
            return
        s = self.label_scale
        f_town = _font(BOLD_CANDIDATES, int(15 * s), None)
        f_vil = _font(FONT_CANDIDATES, int(13 * s), self.font_path)
        f_small = _font(FONT_CANDIDATES, int(11 * s), self.font_path)
        f_peak = _font(BOLD_CANDIDATES, int(12 * s), None)
        taken = []

        def free(box):
            for b in taken:
                if box[0] < b[2] and box[2] > b[0] and box[1] < b[3] and box[3] > b[1]:
                    return False
            return True

        def ele_of(t):
            try:
                return float(str(t.get("ele", "")).split()[0].replace(",", "."))
            except (ValueError, IndexError):
                return None

        items = []
        for cls, lon, lat, t in self.features.points:
            name = t.get("name:vi") or t.get("name") or ""
            if self._is_waypoint(lon, lat, name, t):
                continue
            pri = {"peak": 0, "town": 1, "shelter": 2, "camp": 2, "village": 3, "viewpoint": 4,
                   "water_point": 4, "saddle": 5, "landmark": 6, "cave": 6, "hamlet": 7}[cls]
            minz = {"peak": 12, "town": 11, "village": 13, "hamlet": 15, "shelter": 14, "camp": 14,
                    "viewpoint": 14, "water_point": 15, "saddle": 15, "landmark": 15, "cave": 15}[cls]
            if z < minz:
                continue
            e = ele_of(t)
            items.append((pri, -(e or 0), cls, lon, lat, name, e))
        items.sort()
        for pri, _, cls, lon, lat, name, e in items:
            (x, y), = proj([(lon, lat)])
            if not (-50 <= x <= W + 50 and -50 <= y <= H + 50):
                continue
            sym = 0
            if cls == "peak":
                sym = 5
                tri = [(x, y - sym), (x - sym, y + sym - 1), (x + sym, y + sym - 1)]
            elif cls in ("shelter", "camp", "viewpoint", "water_point", "saddle", "landmark", "cave"):
                sym = 3
            sym_box = (x - sym - 1, y - sym - 1, x + sym + 1, y + sym + 1)
            if sym and not free(sym_box):
                continue
            if cls == "peak":
                label = name + (f" {int(round(e))}" if e is not None else "") if name else (
                    f"{int(round(e))}" if e is not None else "")
                font = f_peak
            elif cls == "town":
                label, font = name, f_town
            elif cls in ("village", "hamlet"):
                label, font = name, (f_vil if cls == "village" else f_small)
            else:
                label, font = (name if z >= 15 else ""), f_small
            # symbol
            if cls == "peak":
                d.polygon(tri, fill=BLACK, outline=WHITE)
            elif cls == "shelter":
                d.polygon([(x, y - 4), (x - 4, y + 3), (x + 4, y + 3)], fill=WHITE, outline=BLACK)
            elif cls == "camp":
                d.polygon([(x, y - 4), (x - 4, y + 3), (x + 4, y + 3)], fill=BLACK)
            elif cls in ("viewpoint", "landmark", "saddle", "cave"):
                d.ellipse((x - 3, y - 3, x + 3, y + 3), fill=WHITE, outline=BLACK, width=2)
            elif cls == "water_point":
                d.ellipse((x - 3, y - 3, x + 3, y + 3), fill=DARK, outline=BLACK)
            if sym:
                taken.append(sym_box)
            if not label:
                continue
            tb = d.textbbox((0, 0), label, font=font)
            tw, th = tb[2] - tb[0], tb[3] - tb[1]
            cands = ([(x - tw / 2, y + sym + 2), (x + sym + 3, y - th / 2), (x - tw / 2, y - sym - th - 4),
                      (x - tw - sym - 3, y - th / 2)] if sym else [(x - tw / 2, y - th / 2)])
            for tx, ty in cands:
                box = (tx - 2, ty - 2, tx + tw + 2, ty + th + 2)
                if free(box):
                    d.text((tx - tb[0], ty - tb[1]), label, font=font, fill=BLACK, stroke_width=2,
                           stroke_fill=WHITE)
                    taken.append(box)
                    break


def _dashed(d, pts, fill, width, pattern):
    on, off = pattern
    period = on + off
    dist = 0.0
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        seg = math.hypot(x1 - x0, y1 - y0)
        if seg == 0:
            continue
        t = 0.0
        while t < seg:
            phase = (dist + t) % period
            if phase < on:
                step = min(on - phase, seg - t)
                a = t / seg
                b = (t + step) / seg
                d.line([(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a), (x0 + (x1 - x0) * b, y0 + (y1 - y0) * b)],
                       fill=fill, width=width)
            else:
                step = min(period - phase, seg - t)
            t += step
        dist += seg
