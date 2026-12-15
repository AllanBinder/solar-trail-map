#!/usr/bin/env python3
"""Convert trail files (KML, KMZ, GeoJSON, TCX, FIT, messy GPX) into clean GPX 1.1 for the Trail Slate.

Examples:
  .venv/bin/python convert_trails.py route.kmz -o ../firmware/data/trails/route.gpx
  .venv/bin/python convert_trails.py ride.fit --simplify 5 --no-time -o ride.gpx
  .venv/bin/python convert_trails.py a.gpx b.kml c.geojson --merge -o all.gpx
  .venv/bin/python convert_trails.py *.kml --out-dir out/          # one GPX per input
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from trailslate.trails import TrailSet, dedupe_consecutive, read_any, simplify, to_gpx  # noqa: E402


def convert(ts, a):
    dedupe_consecutive(ts)
    before = ts.point_count()
    if a.simplify:
        simplify(ts, a.simplify)
    if a.no_waypoints:
        ts.waypoints = []
    return before, to_gpx(ts, keep_time=not a.no_time, keep_ele=not a.no_ele, precision=a.precision)


def report(label, in_bytes, before, ts, gpx):
    out_b = len(gpx.encode())
    print(f"{label}: {len(ts.tracks)} trk, {len(ts.routes)} rte, {len(ts.waypoints)} wpt; "
          f"points {before} -> {ts.point_count()}; {in_bytes:,} -> {out_b:,} bytes")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", "--out", help="output .gpx (single input, or with --merge)")
    ap.add_argument("--out-dir", help="write <input stem>.gpx per input here")
    ap.add_argument("--merge", action="store_true", help="merge all inputs into one GPX")
    ap.add_argument("--name", help="metadata name for the output")
    ap.add_argument("--simplify", type=float, default=0.0, metavar="METRES",
                    help="Douglas-Peucker tolerance in metres (e.g. 3 to 10); 0 = off")
    ap.add_argument("--no-time", action="store_true", help="drop timestamps (smaller files)")
    ap.add_argument("--no-ele", action="store_true", help="drop elevations")
    ap.add_argument("--no-waypoints", action="store_true")
    ap.add_argument("--precision", type=int, default=6, help="coordinate decimals (6 = about 0.1 m)")
    a = ap.parse_args(argv)

    if len(a.inputs) > 1 and not (a.merge or a.out_dir):
        ap.error("several inputs need --merge (with -o) or --out-dir")
    if not (a.out or a.out_dir):
        ap.error("give -o/--out or --out-dir")

    if a.merge or (a.out and len(a.inputs) == 1):
        ts = TrailSet()
        in_bytes = 0
        for p in a.inputs:
            part = read_any(p)
            in_bytes += Path(p).stat().st_size
            ts.extend(part)
            ts.name = ts.name or part.name
        if a.name:
            ts.name = a.name
        before, gpx = convert(ts, a)
        Path(a.out).parent.mkdir(parents=True, exist_ok=True)
        Path(a.out).write_text(gpx, encoding="utf-8")
        report(a.out, in_bytes, before, ts, gpx)
        return 0
    od = Path(a.out_dir)
    od.mkdir(parents=True, exist_ok=True)
    total = 0
    for p in a.inputs:
        ts = read_any(p)
        if a.name:
            ts.name = a.name
        before, gpx = convert(ts, a)
        out = od / (Path(p).stem + ".gpx")
        out.write_text(gpx, encoding="utf-8")
        total += len(gpx.encode())
        report(str(out), Path(p).stat().st_size, before, ts, gpx)
    print(f"total {total:,} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
