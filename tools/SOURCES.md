# Basemap sources for Trail Slate packs

Short version: use the built-in renderer (`--source osm-render`), which is the default. Details below.

Third-party terms change. The notes below are my reading as of 2026-11-25. Re-check a provider's current terms
before the guide recommends it by name.

## What an offline device needs from a source

A Trail Slate pack is a set of tiles downloaded ahead of time and stored on the device indefinitely. That is
"prefetching", "bulk download" and "offline caching" in provider language, which is exactly what most free tile
services forbid. The guide is public and open source, so whatever it recommends will be used by many people, not
just one person testing one park.

## Options

| Source | Licence and offline terms | Cost / key | Look on 4-gray e-ink | Status in tools |
|---|---|---|---|---|
| **Google Maps** (road, terrain, satellite) | Maps Platform terms forbid caching or storing content outside the service, offline use, and prefetching. Not allowed. | Billing account + key | Colour styling squashes badly; satellite is mush at 4 grays | **Not implemented, on purpose** |
| **OSM standard tiles** (tile.openstreetmap.org) | Tile usage policy forbids bulk and offline prefetch tools. During development (2026-11-25) the server already answered this tool's requests with an "Access blocked" image after a few dozen tiles. | Free, no key | Carto colours collapse to similar grays (roads vanish into the background) | **Removed** |
| **osm-render** (this repo): OSM vector data via Overpass API + AWS Terrain Tiles DEM, drawn locally | Data is ODbL (attribution "(c) OpenStreetMap contributors" required, which the sidecar carries). One Overpass query per pack, well inside Overpass fair use. Terrain Tiles are an AWS Open Data set, free to download. No tile server involved, so no tile policy applies. | Free, no key | Best: style designed for 4 grays (white paper, light gray forest, dark gray water and contours, black paths and cased roads, haloed labels) | **Default, implemented** |
| **OpenTopoMap** | Style CC-BY-SA, data ODbL. Free volunteer server; asks for no mass downloads. A small personal area is tolerated; a public guide pointing many users at it is a load problem. | Free, no key | Good content (contours, peaks, hillshade). Needs our colour classifier (`topo` preset) to avoid hillshade blotches; busy tiles compress worse | Implemented, capped (z16, 300 downloads per run, 1 request/s) |
| **Keyed commercial tiles** (Thunderforest Outdoors, MapTiler, Stadia, Mapbox) | Free tiers exist, but offline storage and bulk download are generally limited to paid plans or need permission. Each user would need their own key and must check the terms. | Free tier to paid | Outdoors styles convert reasonably with the `topo` preset | Possible via `--source custom --url ... --api-key`; not recommended in the guide by name |
| **Satellite** (Esri World Imagery, Sentinel-2 cloudless) | Esri: offline use needs a licence. Sentinel-2 cloudless 2016 is CC-BY, later years non-commercial. | Varies | Poor: 10 m imagery is a gray texture at 4 levels, and it does not compress (15 KB+ per tile) | Not implemented |
| **Local OSM extract** (Geofabrik .osm.pbf + local render) | ODbL; downloading a country extract from Geofabrik is the intended way to get bulk data. No API at all. | Free | Same as osm-render | Not yet. Natural next step if the guide gets popular (needs `pyosmium` or `osmium-tool`) |

## Measured on the sample (Ba Vi, 105.33 to 105.42 E, 21.03 to 21.10 N)

| Source | z12-14 pack | Bytes per tile (z14) | Notes |
|---|---|---|---|
| osm-render | 0.29 MB (33 tiles) | 8.5 KB | z12-15 = 0.80 MB, z12-16 = 2.03 MB |
| opentopomap (`topo` preset) | 0.36 MB (33 tiles) | 9.1 KB | z12/z13 tiles 13 to 14 KB |

Previews: `previews/bavi_trails_z14.png` (osm-render) vs `previews/opentopomap_trails_z14.png`, and the palette
experiments in `previews/palette_opentopomap_*.png`.

Contour lines cost most of the bytes in steep terrain: osm-render z15 tiles are about 2.5 KB without contours and
about 7 KB with them. `--no-contours` is there for flat areas or very large packs.

## Recommendation

Ship the guide with `osm-render` as the only recommended source: it is free, needs no key, respects every policy
involved (one Overpass query per pack, open DEM data, no tile server), and looks the best on the 4-gray panel
because the style is drawn for it rather than squashed from colour. Keep OpenTopoMap as an opt-in for personal use
with its built-in caps, and note that Google imagery cannot be used for an offline device under
Google's terms. If many people start building packs, add the Geofabrik extract path so even Overpass is not leaned on.
