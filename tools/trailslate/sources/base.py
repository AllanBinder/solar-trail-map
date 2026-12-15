"""Tile source plugin interface.

A source returns a 256x256 RGB (or L) PIL image for an XYZ tile. Sources that hit the network must
cache to disk, rate limit, and identify with a generic User-Agent (no personal details).
"""
import os
import time
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parents[2]
CACHE_ROOT = Path(os.environ.get("TRAILSLATE_CACHE", TOOLS_DIR / "cache"))

# Generic, project-level identification. Never put a personal name or email here.
USER_AGENT = "trail-slate-tools/0.1 (open source offline e-ink map converter)"


class SourceError(RuntimeError):
    pass


class TileSource:
    name = "base"
    attribution = ""
    min_zoom = 0
    max_zoom = 18
    # Upper bound on tiles a single run may download (cache hits do not count). Protects shared servers.
    max_downloads_per_run = None

    def get_tile(self, z, x, y):
        raise NotImplementedError

    def prepare(self, bbox, zooms):
        """Optional hook called once before tiles are requested (e.g. fetch vector data)."""

    def close(self):
        pass


class RateLimiter:
    def __init__(self, min_interval_s):
        self.min_interval = min_interval_s
        self._last = 0.0

    def wait(self):
        dt = time.monotonic() - self._last
        if dt < self.min_interval:
            time.sleep(self.min_interval - dt)
        self._last = time.monotonic()
