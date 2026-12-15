#!/usr/bin/env python3
"""Write an OSM administrative boundary relation as a GeoJSON MultiPolygon (outer rings), for merge_packs.py.

  .venv/bin/python regions/make_boundary.py 1903516 regions/hanoi_boundary.geojson     # Thanh pho Ha Noi

One Overpass query (`relation(ID); out geom;`), cached in tools/cache/overpass/ like the pack data. Coordinates
are rounded to 5 decimals (about 1 m). Data (c) OpenStreetMap contributors, ODbL.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from trailslate.sources.osmrender import _fetch_query, _join_rings  # noqa: E402


def main(argv=None):
    argv = argv if argv is not None else sys.argv[1:]
    offline = "--offline" in argv
    argv = [a for a in argv if a != "--offline"]
    if len(argv) != 2:
        raise SystemExit(__doc__)
    rel_id, out = int(argv[0]), Path(argv[1])
    data = _fetch_query(f"[out:json][timeout:90];relation({rel_id});out geom;", f"boundary relation {rel_id}",
                        offline=offline)
    rel = next(e for e in data["elements"] if e["type"] == "relation")
    outer = [[(p["lon"], p["lat"]) for p in m["geometry"]] for m in rel["members"]
             if m["type"] == "way" and m.get("role") == "outer" and "geometry" in m]
    rings = _join_rings(outer)
    polys = [[[[round(lon, 5), round(lat, 5)] for lon, lat in r]] for r in rings]
    t = rel.get("tags", {})
    fc = {"type": "FeatureCollection",
          "features": [{"type": "Feature",
                        "properties": {"name": t.get("name", ""), "name:en": t.get("name:en", ""),
                                       "osm_relation": rel_id, "source": "(c) OpenStreetMap contributors, ODbL"},
                        "geometry": {"type": "MultiPolygon", "coordinates": polys}}]}
    out.write_text(json.dumps(fc))
    print(f"wrote {out}: {len(rings)} outer ring(s), {sum(len(r) for r in rings)} points, "
          f"from {len(outer)} ways ({t.get('name', '')})")


if __name__ == "__main__":
    main()
