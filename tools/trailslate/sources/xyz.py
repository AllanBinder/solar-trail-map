"""Raster XYZ tile sources (OpenStreetMap, OpenTopoMap, any URL template)."""
import io
import random

import requests
from PIL import Image

from .base import CACHE_ROOT, USER_AGENT, RateLimiter, SourceError, TileSource


class XYZSource(TileSource):
    """Generic raster XYZ source with disk cache and rate limiting.

    url: template with {z} {x} {y} and optional {s} (subdomain) and {key}.
    """

    def __init__(self, name, url, attribution="", subdomains=None, min_zoom=0, max_zoom=18,
                 min_interval_s=1.0, max_downloads_per_run=None, api_key=None, prefetch_max_zoom=None,
                 offline=False):
        self.name = name
        self.url = url
        self.attribution = attribution
        self.subdomains = subdomains or []
        self.min_zoom = min_zoom
        self.max_zoom = max_zoom
        self.max_downloads_per_run = max_downloads_per_run
        self.prefetch_max_zoom = prefetch_max_zoom
        self.api_key = api_key
        self.offline = offline  # cache only, never touch the network
        self.limiter = RateLimiter(min_interval_s)
        self.downloads = 0
        self.cache_hits = 0
        self.session = requests.Session()
        self.session.headers["User-Agent"] = USER_AGENT
        if "{key}" in url and not api_key:
            raise SourceError(f"source {name} needs an API key (--api-key or env var)")

    def cache_path(self, z, x, y):
        return CACHE_ROOT / self.name / str(z) / str(x) / f"{y}.png"

    def check_request(self, bbox, zooms, n_tiles):
        if self.prefetch_max_zoom is not None and max(zooms) > self.prefetch_max_zoom:
            raise SourceError(
                f"{self.name}: zoom {max(zooms)} exceeds {self.prefetch_max_zoom}, the highest zoom this "
                f"provider's usage policy tolerates for offline prefetch. Use a lower max zoom or another source.")

    def get_tile(self, z, x, y):
        p = self.cache_path(z, x, y)
        if p.exists():
            self.cache_hits += 1
            return Image.open(p).convert("RGB")
        if self.offline:
            raise SourceError(f"{self.name}: tile {z}/{x}/{y} not in cache and --offline is set")
        if self.max_downloads_per_run is not None and self.downloads >= self.max_downloads_per_run:
            raise SourceError(
                f"{self.name}: download cap of {self.max_downloads_per_run} tiles per run reached. This cap "
                f"protects a free community server; shrink the area or zoom range, or run again later "
                f"(cached tiles are reused).")
        url = self.url.format(z=z, x=x, y=y, s=random.choice(self.subdomains) if self.subdomains else "",
                              key=self.api_key or "")
        self.limiter.wait()
        r = self.session.get(url, timeout=30)
        if r.status_code != 200:
            raise SourceError(f"{self.name}: HTTP {r.status_code} for {z}/{x}/{y}")
        img = Image.open(io.BytesIO(r.content)).convert("RGB")
        p.parent.mkdir(parents=True, exist_ok=True)
        img.save(p)
        self.downloads += 1
        return img


# Note: tile.openstreetmap.org is deliberately NOT offered. Its usage policy forbids offline prefetch tools and
# the server already answers this kind of client with an "Access blocked" image (seen 2026-11-25). See SOURCES.md.


def opentopomap(**kw):
    # https://opentopomap.org/about : free, CC-BY-SA, no mass downloads. Same caps as OSM.
    return XYZSource(
        "opentopomap", "https://{s}.tile.opentopomap.org/{z}/{x}/{y}.png", subdomains=["a", "b", "c"],
        attribution="Map data (c) OpenStreetMap contributors, SRTM. Style (c) OpenTopoMap (CC-BY-SA)",
        max_zoom=17, prefetch_max_zoom=16, min_interval_s=1.0, max_downloads_per_run=300, **kw)


def custom(url, name="custom", api_key=None, **kw):
    """Any XYZ template, e.g. your own tile server or a keyed provider whose terms allow offline use."""
    return XYZSource(name, url, api_key=api_key, min_interval_s=kw.pop("min_interval_s", 0.2), **kw)
