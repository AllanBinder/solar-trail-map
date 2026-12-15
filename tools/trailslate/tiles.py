"""Web Mercator (slippy map) tile math."""
import math

TILE = 256


def lonlat_to_pixel(lon, lat, z):
    """Global pixel coordinates (float) at zoom z for WGS84 lon/lat."""
    lat = max(min(lat, 85.05112878), -85.05112878)
    n = TILE * (1 << z)
    x = (lon + 180.0) / 360.0 * n
    s = math.sin(math.radians(lat))
    y = (0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)) * n
    return x, y


def pixel_to_lonlat(x, y, z):
    n = TILE * (1 << z)
    lon = x / n * 360.0 - 180.0
    lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * y / n))))
    return lon, lat


def lonlat_to_tile(lon, lat, z):
    x, y = lonlat_to_pixel(lon, lat, z)
    m = (1 << z) - 1
    return min(max(int(x // TILE), 0), m), min(max(int(y // TILE), 0), m)


def tile_bounds(z, x, y):
    """(min_lon, min_lat, max_lon, max_lat) of a tile."""
    lon0, lat1 = pixel_to_lonlat(x * TILE, y * TILE, z)
    lon1, lat0 = pixel_to_lonlat((x + 1) * TILE, (y + 1) * TILE, z)
    return lon0, lat0, lon1, lat1


def tiles_for_bbox(bbox, z):
    """All (x, y) tiles at zoom z covering bbox = (min_lon, min_lat, max_lon, max_lat)."""
    min_lon, min_lat, max_lon, max_lat = bbox
    x0, y0 = lonlat_to_tile(min_lon, max_lat, z)
    x1, y1 = lonlat_to_tile(max_lon, min_lat, z)
    return [(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)]


def meters_per_pixel(lat, z):
    return 156543.03392 * math.cos(math.radians(lat)) / (1 << z)
