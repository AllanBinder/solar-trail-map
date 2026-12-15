#!/usr/bin/env python3
"""Rebuild samples/bavi_paths.geojson from the cached Overpass data (run make_pack for Ba Vi first).

Takes the OSM footpaths and steps around the Ba Vi summits (Tan Vien, Vua, Ngoc Hoa) plus the named peaks, and
writes them as GeoJSON. convert_trails.py then turns that into samples/bavi_trails.gpx. Data (c) OpenStreetMap
contributors, ODbL.
"""
import glob
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
BOX = (105.345, 21.045, 105.385, 21.075)  # summit area


def inside(lon, lat):
    return BOX[0] <= lon <= BOX[2] and BOX[1] <= lat <= BOX[3]


def main():
    files = sorted(glob.glob(str(HERE.parent / "cache" / "overpass" / "*.json")))
    feats = []
    seen = set()
    for f in files:
        for e in json.load(open(f))["elements"]:
            if e["id"] in seen:
                continue
            t = e.get("tags", {})
            if e["type"] == "way" and t.get("highway") in ("path", "footway", "steps") and "geometry" in e:
                g = [[p["lon"], p["lat"]] for p in e["geometry"]]
                if sum(inside(*c) for c in g) >= len(g) / 2:
                    seen.add(e["id"])
                    feats.append({"type": "Feature", "properties": {"name": t.get("name") or f"OSM path {e['id']}"},
                                  "geometry": {"type": "LineString", "coordinates": g}})
            elif e["type"] == "node" and t.get("natural") == "peak" and t.get("name") and inside(e["lon"], e["lat"]):
                seen.add(e["id"])
                c = [e["lon"], e["lat"]]
                if t.get("ele"):
                    try:
                        c.append(float(t["ele"]))
                    except ValueError:
                        pass
                feats.append({"type": "Feature", "properties": {"name": t["name"]},
                              "geometry": {"type": "Point", "coordinates": c}})
    out = {"type": "FeatureCollection", "name": "Ba Vi summit paths (OSM, ODbL)", "features": feats}
    (HERE / "bavi_paths.geojson").write_text(json.dumps(out, ensure_ascii=False, indent=0))
    print(f"wrote bavi_paths.geojson with {len(feats)} features")


if __name__ == "__main__":
    main()
