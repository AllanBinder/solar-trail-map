"""Tile selection for region packs (2026-12-10): which tiles of a zoom touch a polygon (with a buffer) or lie near
the points of trail files. Used by merge_packs.py to cut layers down to the area that matters.

Polygons are rasterised with Pillow (no GIS libraries): at S pixels per tile, filled, with an outline as wide as
the buffer, and a tile is kept if any of its S x S pixels is set.
"""
import json
import math

from PIL import Image, ImageDraw

from .tiles import TILE, lonlat_to_pixel, meters_per_pixel
from .trails import read_any

S = 16  # raster pixels per tile


def load_polygons(path):
    """Outer rings [(lon, lat), ...] of every Polygon / MultiPolygon in a GeoJSON file (holes ignored)."""
    obj = json.loads(open(path, encoding="utf-8").read())
    feats = obj["features"] if obj.get("type") == "FeatureCollection" else [obj]
    rings = []
    for f in feats:
        g = f.get("geometry", f)
        if g["type"] == "Polygon":
            rings.append([tuple(c[:2]) for c in g["coordinates"][0]])
        elif g["type"] == "MultiPolygon":
            rings += [[tuple(c[:2]) for c in poly[0]] for poly in g["coordinates"]]
    if not rings:
        raise ValueError(f"no polygon in {path}")
    return rings


def rings_bbox(rings):
    pts = [p for r in rings for p in r]
    return (min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts))


def tiles_touching_polygons(rings, z, buffer_km=0.0):
    """Set of (x, y) at zoom z whose tile touches the polygons grown by buffer_km."""
    pts = [lonlat_to_pixel(lon, lat, z) for r in rings for lon, lat in r]
    lat_mid = sum(lat for r in rings for _, lat in r) / sum(len(r) for r in rings)
    buf_px = buffer_km * 1000 / meters_per_pixel(lat_mid, z) * S / TILE  # in raster pixels
    pad = int(math.ceil(buf_px)) + S
    tx0 = int((min(p[0] for p in pts) / TILE * S - pad) // S)
    ty0 = int((min(p[1] for p in pts) / TILE * S - pad) // S)
    tx1 = int((max(p[0] for p in pts) / TILE * S + pad) // S)
    ty1 = int((max(p[1] for p in pts) / TILE * S + pad) // S)
    img = Image.new("1", ((tx1 - tx0 + 1) * S, (ty1 - ty0 + 1) * S), 0)
    d = ImageDraw.Draw(img)
    w = max(1, int(round(2 * buf_px)))
    for r in rings:
        rp = [(lon_px / TILE * S - tx0 * S, lat_px / TILE * S - ty0 * S)
              for lon_px, lat_px in (lonlat_to_pixel(lon, lat, z) for lon, lat in r)]
        d.polygon(rp, fill=1)
        d.line(rp + rp[:1], fill=1, width=w, joint="curve")
    out = set()
    for ty in range(ty1 - ty0 + 1):
        for tx in range(tx1 - tx0 + 1):
            if img.crop((tx * S, ty * S, (tx + 1) * S, (ty + 1) * S)).getbbox():
                out.add((tx0 + tx, ty0 + ty))
    return out


def tiles_near_trails(paths, z, near_m):
    """Set of (x, y) at zoom z within about near_m of any track, route or waypoint point of the trail files."""
    out = set()
    for p in paths:
        ts = read_any(p)
        for pt in ts.all_points():
            px, py = lonlat_to_pixel(pt.lon, pt.lat, z)
            r = near_m / meters_per_pixel(pt.lat, z)
            for tx in range(int((px - r) // TILE), int((px + r) // TILE) + 1):
                for ty in range(int((py - r) // TILE), int((py + r) // TILE) + 1):
                    out.add((tx, ty))
    return out
