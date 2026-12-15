#!/usr/bin/env python3
"""Merge map packs into one region pack (2026-12-10), from a JSON recipe.

One pack can carry a light overview of a big area at low zooms and full detail at high zooms only where it is
needed (hiking areas): the firmware zooms through every zoom present in the pack and draws missing tiles as a
faint hatch, so a sparse pack works as is. Tiles are copied byte for byte (no re-rendering); a later layer
replaces an earlier one's tile at the same (z, x, y).

Recipe (paths relative to the recipe file):
  {
    "out": "out/hanoi.tpk",
    "bbox": [min_lon, min_lat, max_lon, max_lat],        optional, else the boundary's or the layers' union
    "boundary": "hanoi_boundary.geojson",                 optional, used by layers with "clip": true
    "budget": 1450000,                                    optional, bytes
    "sidecar": "build/hanoi.txt",                         optional, attribution file (default: next to out)
    "layers": [
      {"name": "province", "pack": "build/overview.tpk", "zooms": "9-12", "clip": true, "clip_buffer_km": 1.5},
      {"name": "Ham Lon", "pack": "../samples/hamlon.tpk", "zooms": "13-15"},
      {"name": "Ham Lon trails z16", "pack": "../samples/hamlon.tpk", "zooms": "16",
       "near_gpx": ["../samples/hamlon.gpx"], "near_m": 150}
    ]
  }

Usage:
  .venv/bin/python merge_packs.py regions/hanoi.json
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from trailslate import tpk  # noqa: E402
from trailslate.select import load_polygons, rings_bbox, tiles_near_trails, tiles_touching_polygons  # noqa: E402


def parse_zooms(s):
    s = str(s)
    if "-" in s:
        a, b = s.split("-")
        return list(range(int(a), int(b) + 1))
    return sorted({int(v) for v in s.split(",")})


def main(argv=None):
    argv = argv if argv is not None else sys.argv[1:]
    if len(argv) != 1:
        raise SystemExit(__doc__)
    rp = Path(argv[0]).resolve()
    base = rp.parent
    r = json.loads(rp.read_text())
    rings = load_polygons(base / r["boundary"]) if r.get("boundary") else None

    tiles, origin, comp, attributions = {}, {}, None, []
    union = None
    for L in r["layers"]:
        src = tpk.TpkReader(base / L["pack"])
        if comp is None:
            comp = src.header.compression
        elif src.header.compression != comp:
            raise SystemExit(f"{L['pack']}: compression {src.header.compression} differs from {comp}")
        side = (base / L["pack"]).with_suffix(".txt")
        if side.exists():
            first = side.read_text().splitlines()[0]
            if first not in attributions:
                attributions.append(first)
        zooms = parse_zooms(L["zooms"]) if "zooms" in L else src.zooms()
        keep = {}
        for z in zooms:
            allow = None
            if L.get("clip"):
                if rings is None:
                    raise SystemExit("layer has clip but the recipe has no boundary")
                allow = tiles_touching_polygons(rings, z, L.get("clip_buffer_km", 0.0))
            if L.get("near_gpx"):
                near = tiles_near_trails([base / g for g in L["near_gpx"]], z, L.get("near_m", 200))
                allow = near if allow is None else allow & near
            if L.get("bbox_only"):
                from trailslate.tiles import tiles_for_bbox
                bb = set(tiles_for_bbox(tuple(L["bbox_only"]), z))
                allow = bb if allow is None else allow & bb
            keep[z] = allow
        n = 0
        for k in src.keys():
            z, x, y = k
            if z not in keep or (keep[z] is not None and (x, y) not in keep[z]):
                continue
            tiles[k] = bytes(src.payload(*k))
            origin[k] = L.get("name", L["pack"])
            n += 1
        b = src.header.bbox
        union = b if union is None else (min(union[0], b[0]), min(union[1], b[1]), max(union[2], b[2]),
                                         max(union[3], b[3]))
        print(f"layer {L.get('name', L['pack'])}: {n} tiles from {L['pack']} zooms {zooms[0]}-{zooms[-1]}")

    bbox = tuple(r["bbox"]) if r.get("bbox") else (rings_bbox(rings) if rings else union)
    out = (base / r["out"]).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    st = tpk.write_tpk(out, tiles, bbox, compression=comp)
    attribution = " / ".join(attributions) or "(c) OpenStreetMap contributors (ODbL)"
    # Sidecar with the attribution line. Not next to the pack when that is firmware/data/maps (uploadfs would
    # copy it onto the slate): give "sidecar" in the recipe.
    side_out = (base / r["sidecar"]) if r.get("sidecar") else out.with_suffix(".txt")
    side_out.write_text(
        f"{attribution}\nmerged from {rp.name}: bbox={bbox[0]:.5f},{bbox[1]:.5f},{bbox[2]:.5f},{bbox[3]:.5f} "
        f"tiles={st['tiles']}\n")

    print(f"\nwrote {out}  {st['size']:,} bytes, {st['tiles']} tiles ({st['shared']} deduplicated)")
    print(f"{'zoom':>4} {'tiles':>6} {'KB':>8}  by layer")
    for z in sorted(st["per_zoom"]):
        c, b = st["per_zoom"][z]
        by = {}
        for k, o in origin.items():
            if k[0] == z:
                by[o] = by.get(o, 0) + 1
        print(f"{z:>4} {c:>6} {b / 1000:>8.1f}  " + ", ".join(f"{o} {v}" for o, v in by.items()))
    if r.get("budget"):
        pct = st["size"] / r["budget"]
        print(f"budget: {st['size']:,} of {r['budget']:,} bytes ({pct:.0%})" + ("  OVER BUDGET" if pct > 1 else ""))
        if pct > 1:
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
