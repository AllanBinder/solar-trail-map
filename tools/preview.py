#!/usr/bin/env python3
"""Render a map pack (plus optional trail files) to an 800x480 PNG, roughly as the device will show it.

Examples:
  .venv/bin/python preview.py samples/bavi.tpk -o previews/bavi_z14.png --zoom 14
  .venv/bin/python preview.py samples/bavi.tpk --gpx samples/bavi_trails.gpx --center 21.06,105.36 --zoom 15 -o out.png
"""
import argparse
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))

from trailslate import palette, tpk  # noqa: E402
from trailslate.tiles import TILE, lonlat_to_pixel, meters_per_pixel, pixel_to_lonlat  # noqa: E402
from trailslate.trails import read_any  # noqa: E402

W, H = 800, 480
FONT_PATHS = ["/System/Library/Fonts/Supplemental/Arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]


def _font(size):
    for p in FONT_PATHS:
        if Path(p).exists():
            return ImageFont.truetype(p, size)
    return ImageFont.load_default(size=size)


def missing_tile():
    """Plain white with a faint diagonal hatch, as the firmware draws tiles outside the pack."""
    q = np.full((TILE, TILE), 3, np.uint8)
    yy, xx = np.mgrid[0:TILE, 0:TILE]
    q[(xx + yy) % 16 == 0] = 2
    return q


def render_map(reader, lat, lon, z, width=W, height=H):
    """Returns (levels array height x width, top-left global pixel)."""
    cx, cy = lonlat_to_pixel(lon, lat, z)
    gx0, gy0 = int(round(cx - width / 2)), int(round(cy - height / 2))
    out = np.full((height, width), 3, np.uint8)
    miss = missing_tile()
    n = 1 << z
    for ty in range(gy0 // TILE, (gy0 + height - 1) // TILE + 1):
        for tx in range(gx0 // TILE, (gx0 + width - 1) // TILE + 1):
            t = reader.tile(z, tx % n, ty) if 0 <= ty < n else None
            t = miss if t is None else t
            ox, oy = tx * TILE - gx0, ty * TILE - gy0
            sx0, sy0 = max(0, -ox), max(0, -oy)
            sx1, sy1 = min(TILE, width - ox), min(TILE, height - oy)
            out[oy + sy0:oy + sy1, ox + sx0:ox + sx1] = t[sy0:sy1, sx0:sx1]
    return out, (gx0, gy0)


def nice_scale(m):
    for v in (5000, 2000, 1000, 500, 200, 100, 50, 20, 10):
        if v <= m:
            return v
    return 10


def draw_overlays(img, trailsets, z, origin, lat, attribution=""):
    d = ImageDraw.Draw(img)
    gx0, gy0 = origin

    def proj(p):
        x, y = lonlat_to_pixel(p.lon, p.lat, z)
        return x - gx0, y - gy0

    lines = []
    for ts in trailsets:
        for t in ts.tracks:
            lines += [[proj(p) for p in s] for s in t.segments]
        for r in ts.routes:
            lines.append([proj(p) for p in r.points])
    for pts in lines:  # white halo first, then black line: readable on any gray
        if len(pts) >= 2:
            d.line(pts, fill=255, width=7, joint="curve")
    for pts in lines:
        if len(pts) >= 2:
            d.line(pts, fill=0, width=3, joint="curve")
    f = _font(13)
    for ts in trailsets:
        for w in ts.waypoints:
            x, y = proj(w)
            if -20 < x < W + 20 and -20 < y < H + 20:
                d.ellipse((x - 5, y - 5, x + 5, y + 5), fill=255, outline=0, width=3)
                d.text((x + 8, y - 8), w.name, font=f, fill=0, stroke_width=2, stroke_fill=255)
    # scale bar, bottom left
    mpp = meters_per_pixel(lat, z)
    m = nice_scale(mpp * 160)
    px = m / mpp
    x0, y0 = 12, H - 16
    d.rectangle((x0 - 4, y0 - 20, x0 + px + 4, y0 + 6), fill=255)
    d.line((x0, y0, x0 + px, y0), fill=0, width=3)
    d.line((x0, y0 - 6, x0, y0 + 3), fill=0, width=2)
    d.line((x0 + px, y0 - 6, x0 + px, y0 + 3), fill=0, width=2)
    d.text((x0, y0 - 19), f"{m / 1000:g} km" if m >= 1000 else f"{m} m", font=_font(12), fill=0)
    # status strip, top
    d.rectangle((0, 0, W, 18), fill=255)
    d.line((0, 18, W, 18), fill=0)
    d.text((6, 2), f"z{z}  {lat:.5f}, {pixel_to_lonlat(gx0 + W / 2, gy0 + H / 2, z)[0]:.5f}", font=_font(12), fill=0)
    if attribution:
        tb = d.textbbox((0, 0), attribution, font=_font(10))
        d.rectangle((W - tb[2] - 8, H - 15, W, H), fill=255)
        d.text((W - tb[2] - 4, H - 14), attribution, font=_font(10), fill=0)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pack")
    ap.add_argument("--gpx", nargs="*", default=[], help="trail files to overlay (any supported format)")
    ap.add_argument("--center", help="lat,lon (default: pack bbox centre)")
    ap.add_argument("--zoom", type=int, help="zoom (default: middle zoom of the pack)")
    ap.add_argument("-o", "--out", required=True)
    ap.add_argument("--no-overlay", action="store_true", help="basemap only (no scale bar or status strip)")
    a = ap.parse_args(argv)

    r = tpk.TpkReader(a.pack)
    zs = r.zooms()
    z = a.zoom if a.zoom is not None else zs[len(zs) // 2]
    if z not in zs:
        print(f"note: zoom {z} not in pack (has {zs}); the view will be hatched")
    if a.center:
        lat, lon = (float(v) for v in a.center.split(","))
    else:
        b = r.header.bbox
        lat, lon = (b[1] + b[3]) / 2, (b[0] + b[2]) / 2
    q, origin = render_map(r, lat, lon, z)
    img = palette.levels_to_image(q)
    if not a.no_overlay:
        sidecar = Path(a.pack).with_suffix(".txt")
        attr = sidecar.read_text().splitlines()[0].split(".")[0] if sidecar.exists() else ""
        draw_overlays(img, [read_any(p) for p in a.gpx], z, origin, lat, attr)
        # snap antialiased overlay text to the 4 panel levels
        img = palette.levels_to_image(palette.reduce_image(img.convert("RGB"), "native"))
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    img.save(a.out)
    print(f"wrote {a.out} ({W}x{H}, z{z}, centre {lat:.5f},{lon:.5f})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
