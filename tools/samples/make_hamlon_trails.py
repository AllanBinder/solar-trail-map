#!/usr/bin/env python3
"""Rebuild samples/hamlon_paths.geojson from cached Overpass data (Ham Lon lake and mountain, Soc Son, Hanoi).

Inputs, all under tools/cache/overpass/ (no network access here):
- the pack's own Overpass file (written by make_pack.py for the hamlon bbox at z12-16)
- hamlon_routes.json: `relation(id:19452736,19452863,19455987); out geom tags;` (the OSM hiking routes)
- hamlon_pois.json: extra named points (lookout tower, trailheads, guideposts, waterfalls) in the pack bbox

Output: one track per OSM hiking route relation (all member ways as segments; in 2026-12 these three relations
are stubs of one short way each), plus every footpath, footway, steps and named track in the pack bbox that is
not already part of a route, plus unnamed natural-surface tracks on the forested hill (HILL), plus waypoints for named peaks,
lakes, viewpoints, camp sites, the lookout tower and any OSM trailheads. convert_trails.py then turns it into
samples/hamlon.gpx. Nothing is invented: every line and point is an OSM object. Data (c) OpenStreetMap
contributors, ODbL.
"""
import json
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
CACHE = HERE.parent / "cache" / "overpass"
PACK_DATA = CACHE / "83d3b862d70d9265.json"
ROUTES = CACHE / "hamlon_routes.json"
POIS = CACHE / "hamlon_pois.json"
BOX = (105.770, 21.285, 105.825, 21.328)  # same as the pack bbox
FOOT = ("path", "footway", "steps", "bridleway")
# Unnamed tracks are kept only on the forested hill (where they are the hiking tracks, e.g. the first leg from
# the lake towards the summit), and only with a natural surface; paved or concrete farm roads are left out.
HILL = (105.775, 21.295, 105.810, 21.325)
NATURAL = (None, "ground", "unpaved", "dirt", "gravel")
MAX_NAME = 23  # firmware keeps 23 ASCII characters of a waypoint name


def inside(lon, lat):
    return BOX[0] <= lon <= BOX[2] and BOX[1] <= lat <= BOX[3]


def mostly_inside(g):
    return sum(inside(p["lon"], p["lat"]) for p in g) >= len(g) / 2


def length_m(g):
    s = 0.0
    for a, b in zip(g, g[1:]):
        dx = (b["lon"] - a["lon"]) * 111320 * math.cos(math.radians(a["lat"]))
        dy = (b["lat"] - a["lat"]) * 110570
        s += math.hypot(dx, dy)
    return s


def short(name):
    return name if len(name) <= MAX_NAME else name[:MAX_NAME].rstrip()


def point(name, lon, lat, ele=None, desc=""):
    c = [round(lon, 7), round(lat, 7)]
    if ele is not None:
        c.append(ele)
    props = {"name": short(name)}
    if desc:
        props["desc"] = desc
    return {"type": "Feature", "properties": props, "geometry": {"type": "Point", "coordinates": c}}


def ele_of(t):
    try:
        return float(t["ele"])
    except (KeyError, ValueError):
        return None


def main():
    feats, stats = [], {"routes": [], "ways": 0, "km": 0.0, "by_type": {}}
    in_route = set()

    # 1. Hiking route relations, one track each.
    for r in json.loads(ROUTES.read_text())["elements"]:
        if r["type"] != "relation":
            continue
        segs, km = [], 0.0
        for m in r["members"]:
            if m["type"] == "way" and m.get("geometry"):
                g = m["geometry"]
                in_route.add(m["ref"])
                segs.append([[p["lon"], p["lat"]] for p in g])
                km += length_m(g) / 1000
        if segs:
            name = r["tags"].get("name") or f"OSM route {r['id']}"
            feats.append({"type": "Feature", "properties": {"name": name},
                          "geometry": {"type": "MultiLineString", "coordinates": segs}})
            stats["routes"].append((name, len(segs), round(km, 2)))

    # 2. Footpaths and named tracks not already in a route.
    seen_nodes = set()
    pack = json.loads(PACK_DATA.read_text())["elements"]
    for e in pack:
        t = e.get("tags", {})
        hw = t.get("highway")
        if e["type"] != "way" or "geometry" not in e or e["id"] in in_route:
            continue
        g = e["geometry"]
        hill_track = (hw == "track" and t.get("surface") in NATURAL and t.get("tracktype") not in ("grade1", "grade2")
                      and sum(HILL[0] <= p["lon"] <= HILL[2] and HILL[1] <= p["lat"] <= HILL[3] for p in g) >= len(g) / 2)
        if not (hw in FOOT or (hw == "track" and t.get("name")) or hill_track):
            continue
        if not mostly_inside(g):
            continue
        feats.append({"type": "Feature", "properties": {"name": t.get("name") or f"OSM {hw} {e['id']}"},
                      "geometry": {"type": "LineString", "coordinates": [[p["lon"], p["lat"]] for p in g]}})
        stats["ways"] += 1
        stats["km"] += length_m(g) / 1000
        stats["by_type"][hw] = stats["by_type"].get(hw, 0) + 1

    # 3. Waypoints.
    wpts = []
    for e in pack:
        t = e.get("tags", {})
        if e["type"] == "node" and inside(e["lon"], e["lat"]):
            name = t.get("name")
            if t.get("natural") == "peak" and name:
                wpts.append(point(name, e["lon"], e["lat"], ele_of(t), "peak"))
            elif t.get("tourism") == "viewpoint" and name:
                wpts.append(point(name, e["lon"], e["lat"], ele_of(t), "viewpoint"))
            elif t.get("tourism") == "camp_site":
                wpts.append(point(name or "Camp site", e["lon"], e["lat"], ele_of(t), "camp site"))
            elif t.get("natural") == "spring" or t.get("amenity") in ("drinking_water", "shelter"):
                wpts.append(point(name or t.get("natural") or t.get("amenity"), e["lon"], e["lat"], ele_of(t)))
        elif e["type"] == "way" and t.get("name") and t.get("natural") == "water" and e.get("geometry"):
            g = e["geometry"]
            lon = sum(p["lon"] for p in g) / len(g)
            lat = sum(p["lat"] for p in g) / len(g)
            if inside(lon, lat):
                wpts.append(point(t["name"], lon, lat, None, "lake"))
    if POIS.exists():
        for e in json.loads(POIS.read_text())["elements"]:
            t = e.get("tags", {})
            lon, lat = (e["lon"], e["lat"]) if "lon" in e else (e["center"]["lon"], e["center"]["lat"])
            if not inside(lon, lat):
                continue
            kind = (t.get("highway") == "trailhead" and "trailhead") or t.get("man_made") or t.get("waterway") \
                or t.get("information") or t.get("tourism") or ""
            name = t.get("name") or (kind.capitalize() if kind == "trailhead" else None)
            if name:
                wpts.append(point(name, lon, lat, ele_of(t), kind))
    # Drop duplicates (same name within 50 m).
    uniq = []
    for w in wpts:
        lon, lat = w["geometry"]["coordinates"][:2]
        if not any(u["properties"]["name"] == w["properties"]["name"]
                   and abs(u["geometry"]["coordinates"][0] - lon) < 5e-4
                   and abs(u["geometry"]["coordinates"][1] - lat) < 5e-4 for u in uniq):
            uniq.append(w)
    feats = uniq + feats

    out = {"type": "FeatureCollection", "name": "Ham Lon, Soc Son (OSM, ODbL)", "features": feats}
    (HERE / "hamlon_paths.geojson").write_text(json.dumps(out, ensure_ascii=False, indent=0))
    print(f"wrote hamlon_paths.geojson: {len(uniq)} waypoints, {len(stats['routes'])} routes, "
          f"{stats['ways']} other ways ({stats['km']:.1f} km) {stats['by_type']}")
    for r in stats["routes"]:
        print(f"  route {r[0]}: {r[1]} ways, {r[2]} km")
    for w in uniq:
        print(f"  wpt {w['properties']['name']} ({w['properties'].get('desc', '')})")


if __name__ == "__main__":
    main()
