#!/usr/bin/env python3
"""Build a Trail Slate map pack (.tpk) for an area and zoom range.

Examples:
  .venv/bin/python make_pack.py --bbox 105.33,21.03,105.42,21.10 --zooms 12-15 -o samples/bavi.tpk
  .venv/bin/python make_pack.py --gpx mytrip.gpx --buffer-km 2 --zooms 11-15 -o trip.tpk
  .venv/bin/python make_pack.py --bbox ... --zooms 10-16 --dry-run      # tile counts and size estimate only
"""
import argparse
import math
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))

from trailslate import palette, tpk  # noqa: E402
from trailslate.sources import SOURCE_NAMES, SourceError, make_source  # noqa: E402
from trailslate.tiles import tiles_for_bbox  # noqa: E402
from trailslate.trails import read_any  # noqa: E402

DEFAULT_BUDGET = 1_650_000  # bytes of LittleFS space for map packs (1728 KB partition since 2026-12-06); trails need a little too

# Rough compressed bytes per tile by source, for --dry-run estimates. Measured on Ba Vi (2026-11-25):
# osm-render 7 to 9.5 KB per tile with contours (2.5 KB without); opentopomap 9 to 14 KB.
EST_BYTES = {"osm-render": 8000, "opentopomap": 12000, "custom": 12000}


def parse_zooms(s):
    if "-" in s:
        a, b = s.split("-")
        return list(range(int(a), int(b) + 1))
    return sorted({int(v) for v in s.split(",")})


def bbox_from_gpx(paths, buffer_km):
    boxes = [read_any(p).bbox() for p in paths]
    boxes = [b for b in boxes if b]
    if not boxes:
        raise SystemExit("no coordinates found in the trail files")
    w = min(b[0] for b in boxes)
    s = min(b[1] for b in boxes)
    e = max(b[2] for b in boxes)
    n = max(b[3] for b in boxes)
    dlat = buffer_km / 110.57
    dlon = buffer_km / (111.32 * math.cos(math.radians((s + n) / 2)))
    return (w - dlon, s - dlat, e + dlon, n + dlat)


def suggest_ranges(per_zoom_bytes, budget):
    """Contiguous zoom ranges that fit, widest first. per_zoom_bytes: {z: bytes} (measured or estimated)."""
    zs = sorted(per_zoom_bytes)
    fits = []
    for i in range(len(zs)):
        tot = 0
        for j in range(i, len(zs)):
            tot += per_zoom_bytes[zs[j]]
            if tot <= budget:
                fits.append((zs[i], zs[j], tot))
    fits.sort(key=lambda r: (-(r[1] - r[0]), -r[1]))
    return fits[:5]


def read_waypoints(paths):
    """[(lon, lat, name)] of the <wpt> elements in GPX files."""
    import xml.etree.ElementTree as ET
    out = []
    for p in paths:
        for el in ET.parse(p).getroot().iter():
            if el.tag.split("}")[-1] != "wpt":
                continue
            name = next((c.text or "" for c in el if c.tag.split("}")[-1] == "name"), "")
            out.append((float(el.get("lon")), float(el.get("lat")), name.strip()))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--bbox", help="min_lon,min_lat,max_lon,max_lat (WGS84)")
    g.add_argument("--gpx", nargs="+", help="trail file(s) (any format convert_trails reads) to buffer around")
    ap.add_argument("--buffer-km", type=float, default=2.0, help="buffer around --gpx tracks (default 2 km)")
    ap.add_argument("--zooms", default="12-15", help="zoom range, e.g. 12-15 or 11,13,15 (default 12-15)")
    ap.add_argument("--source", default="osm-render", choices=SOURCE_NAMES)
    ap.add_argument("--url", help="XYZ URL template for --source custom")
    ap.add_argument("--api-key", help="API key for a custom source that needs {key} (or env TRAILSLATE_API_KEY)")
    ap.add_argument("--preset", choices=list(palette.PRESETS), help="palette preset (default depends on source)")
    ap.add_argument("--no-contours", action="store_true", help="osm-render: skip DEM contours")
    ap.add_argument("--font", help="osm-render: TTF for labels (needs Vietnamese glyphs for Vietnam)")
    ap.add_argument("--detail", choices=["normal", "low"], default="normal",
                    help="osm-render: low = unclassified roads from z14, residential z15, service z16, buildings z16 "
                         "(for the slate's Fast B&W screen)")
    ap.add_argument("--profile", choices=["full", "overview"], default="full",
                    help="osm-render: overview = bigger roads, rivers, water, forest, towns and peaks only, for a "
                         "whole province at low zooms; any area size (fetched as several Overpass queries)")
    ap.add_argument("--skip-labels-gpx", nargs="+", metavar="GPX",
                    help="osm-render: leave out place/peak labels that these GPX files have as waypoints "
                         "(same name within 400 m; the slate draws its own waypoint labels)")
    ap.add_argument("-o", "--out", help="output .tpk path")
    ap.add_argument("--budget", type=int, default=DEFAULT_BUDGET, help="flash budget in bytes (default 1650000)")
    ap.add_argument("--max-tiles", type=int, default=3000, help="refuse to build more tiles than this")
    ap.add_argument("--offline", action="store_true", help="use cached data only, no network")
    ap.add_argument("--dry-run", action="store_true", help="print tile counts and estimates, fetch nothing")
    ap.add_argument("--preview-dir", help="save before/after PNGs of the centre tile at each zoom here")
    ap.add_argument("--compression", type=int, default=tpk.COMP_RLU, choices=[0, 1])
    a = ap.parse_args(argv)

    zooms = parse_zooms(a.zooms)
    if a.bbox:
        bbox = tuple(float(v) for v in a.bbox.split(","))
        if len(bbox) != 4 or bbox[0] >= bbox[2] or bbox[1] >= bbox[3]:
            raise SystemExit("--bbox must be min_lon,min_lat,max_lon,max_lat")
    else:
        bbox = bbox_from_gpx(a.gpx, a.buffer_km)
    print(f"area: {bbox[0]:.5f},{bbox[1]:.5f},{bbox[2]:.5f},{bbox[3]:.5f}  zooms {zooms[0]}-{zooms[-1]}  "
          f"source {a.source}")

    plan = {z: tiles_for_bbox(bbox, z) for z in zooms}
    total = sum(len(v) for v in plan.values())
    est = {z: len(plan[z]) * EST_BYTES.get(a.source, 8000) for z in zooms}
    print(f"{'zoom':>4} {'tiles':>6} {'est KB':>8}")
    for z in zooms:
        print(f"{z:>4} {len(plan[z]):>6} {est[z] / 1000:>8.0f}")
    print(f"total {total} tiles, estimate {sum(est.values()) / 1e6:.2f} MB vs budget {a.budget / 1e6:.2f} MB")
    if a.dry_run:
        _print_suggestions(est, a.budget, estimated=True)
        return 0
    if total > a.max_tiles:
        raise SystemExit(f"{total} tiles exceeds --max-tiles {a.max_tiles}; shrink the area or zoom range")
    if not a.out:
        raise SystemExit("-o/--out is required unless --dry-run")

    try:
        src, default_preset = make_source(a.source, offline=a.offline, url=a.url, api_key=a.api_key, font=a.font,
                                          contours=not a.no_contours, detail=a.detail,
                                          skip_labels=read_waypoints(a.skip_labels_gpx or []), profile=a.profile)
        preset = a.preset or default_preset
        if hasattr(src, "check_request"):
            src.check_request(bbox, zooms, total)
        src.prepare(bbox, zooms)
        tiles = {}
        done = 0
        for z in zooms:
            centre = plan[z][len(plan[z]) // 2]
            for x, y in plan[z]:
                img = src.get_tile(z, x, y)
                q = palette.reduce_image(img, preset)
                tiles[(z, x, y)] = tpk.encode_tile(q, a.compression)
                if a.preview_dir and (x, y) == centre:
                    pd = Path(a.preview_dir)
                    pd.mkdir(parents=True, exist_ok=True)
                    stem = f"{Path(a.out).stem}_z{z}_{x}_{y}"
                    img.convert("RGB").save(pd / f"{stem}_before.png")
                    palette.levels_to_image(q).save(pd / f"{stem}_after.png")
                done += 1
                if done % 50 == 0:
                    print(f"  {done}/{total} tiles", flush=True)
    except SourceError as e:
        raise SystemExit(f"source error: {e}")

    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    st = tpk.write_tpk(out, tiles, bbox, compression=a.compression)
    out.with_suffix(".txt").write_text(
        f"{src.attribution}\nsource={a.source} preset={preset} zooms={zooms[0]}-{zooms[-1]} "
        f"bbox={bbox[0]:.5f},{bbox[1]:.5f},{bbox[2]:.5f},{bbox[3]:.5f} tiles={st['tiles']}\n")
    print(f"\nwrote {out}  {st['size']:,} bytes ({st['size'] / 1e6:.2f} MB), {st['tiles']} tiles, "
          f"{st['shared']} deduplicated, ratio {st['size'] / st['raw_size']:.1%} of raw")
    print(f"{'zoom':>4} {'tiles':>6} {'KB':>8} {'B/tile':>7} {'cum KB':>8}")
    cum = 0
    for z in sorted(st["per_zoom"]):
        c, b = st["per_zoom"][z]
        cum += b
        print(f"{z:>4} {c:>6} {b / 1000:>8.1f} {b // c:>7} {cum / 1000:>8.1f}")
    pct = st["size"] / a.budget
    print(f"budget: {st['size'] / 1e6:.2f} of {a.budget / 1e6:.2f} MB ({pct:.0%})" +
          ("  OVER BUDGET" if pct > 1 else ""))
    measured = {z: b for z, (c, b) in st["per_zoom"].items()}
    # extrapolate two more zooms at about 4x tiles each, at the last zoom's bytes per tile
    zl = max(measured)
    c_last, b_last = st["per_zoom"][zl]
    for k in (1, 2):
        nz = zl + k
        measured[nz] = len(tiles_for_bbox(bbox, nz)) * (b_last / c_last) * 0.85
    _print_suggestions(measured, a.budget, estimated=False, extrapolated_from=zl)
    return 0


def _print_suggestions(per_zoom, budget, estimated, extrapolated_from=None):
    fits = suggest_ranges(per_zoom, budget)
    note = " (estimates)" if estimated else (f" (z>{extrapolated_from} extrapolated)" if extrapolated_from else "")
    print(f"zoom ranges that fit in {budget / 1e6:.2f} MB{note}:")
    for z0, z1, tot in fits:
        print(f"  {z0}-{z1}: {tot / 1e6:.2f} MB")
    if not fits:
        print("  none; shrink the area")


if __name__ == "__main__":
    sys.exit(main())
