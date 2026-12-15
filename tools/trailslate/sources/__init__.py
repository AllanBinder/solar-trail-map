"""Tile source registry. Add a source: write a TileSource subclass or factory and register it here."""
import os

from .base import SourceError, TileSource


def make_source(name, offline=False, url=None, api_key=None, font=None, contours=True, detail="normal",
                skip_labels=None, profile="full"):
    if name == "osm-render":
        from .osmrender import OSMRenderSource
        return OSMRenderSource(offline=offline, font=font, contours=contours, detail=detail,
                               skip_labels=skip_labels, profile=profile), "native"
    if name == "opentopomap":
        from .xyz import opentopomap
        return opentopomap(offline=offline), "topo"
    if name == "custom":
        from .xyz import custom
        if not url:
            raise SourceError("--source custom needs --url 'https://.../{z}/{x}/{y}.png'")
        key = api_key or os.environ.get("TRAILSLATE_API_KEY")
        return custom(url, api_key=key, offline=offline), "topo"
    raise SourceError(f"unknown source {name!r}; choose from: {', '.join(SOURCE_NAMES)}")


SOURCE_NAMES = ["osm-render", "opentopomap", "custom"]
__all__ = ["make_source", "SOURCE_NAMES", "SourceError", "TileSource"]
