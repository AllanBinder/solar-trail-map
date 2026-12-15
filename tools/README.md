# Trail Slate tools (Mac side)

Converts maps and trail files into what the Trail Slate v1 reads from LittleFS:

- `/maps/<name>.tpk`: map packs (format: [FORMAT.md](FORMAT.md), frozen)
- `/trails/*.gpx`: clean GPX 1.1

Basemap sources and their licences: [SOURCES.md](SOURCES.md).

## Setup

```sh
cd tools
python3.13 -m venv .venv            # any Python 3.10 to 3.13; 3.15 had no working ensurepip here
.venv/bin/pip install -r requirements.txt
.venv/bin/python -m pytest          # 24 tests, no network
```

Downloads are cached in `tools/cache/` (gitignored), so re-running a pack with a different style or zoom range
reuses data. `--offline` forbids network access entirely.

## make_pack.py: build a map pack

```sh
# by bounding box (min_lon,min_lat,max_lon,max_lat)
.venv/bin/python make_pack.py --bbox 105.33,21.03,105.42,21.10 --zooms 12-15 -o out/bavi.tpk

# around one or more trail files (any format convert_trails reads), 2 km buffer
.venv/bin/python make_pack.py --gpx trip.kmz --buffer-km 2 --zooms 12-16 -o out/trip.tpk

# just count tiles and estimate size, no downloads
.venv/bin/python make_pack.py --bbox ... --zooms 10-16 --dry-run
```

It prints the size per zoom against the 1.65 MB budget (`--budget` to change; the slate's LittleFS partition
shrank to 1728 KB on 2026-12-06 to make room for two OTA firmware slots) and suggests zoom ranges that fit,
extrapolating two zooms past the deepest one built. It also writes `<name>.txt` next to the pack with the
attribution line (OSM data must be credited; see FORMAT.md section 5). `--preview-dir DIR` saves before/after
PNGs of the centre tile at each zoom.

Useful options: `--source osm-render|opentopomap|custom` (default `osm-render`), `--no-contours`,
`--font /path/to.ttf` (labels need glyphs for the local script; Arial on macOS covers Vietnamese),
`--preset` to override the palette reduction (`topo`, `tone`, `tone-dither`, `naive`, `native`),
`--max-tiles` (default 3000), `--compression 0` (raw, for debugging the firmware).

Rough sizing (Ba Vi, steep and partly dense villages): 7 to 9.5 KB per tile with contours, about 2.5 KB without.
A 10 x 8 km area needs about 2 MB for z12-16 (over the 1.65 MB budget); z12-15 is 0.8 MB. Each extra zoom costs about 3 to 4 times the one
before, so for a bigger area drop the top zoom first.

### Sources

- `osm-render` (default): draws tiles locally from OSM data (one Overpass API query per pack) plus contours from
  AWS Terrain Tiles. Style made for 4 grays: white paper, light gray forest, dark gray water and contours (index
  contours 2 px, interval chosen from the terrain so lines stay at least about 8 px apart), black dashed paths and
  tracks, cased white roads (major roads light gray), peaks with elevation, place names with white halos.
  Overpass refuses areas over 5000 km2 from this tool.
- `opentopomap`: raster tiles from the OpenTopoMap volunteer server, reduced with the `topo` colour classifier.
  Capped at z16, 300 downloads per run, 1 request per second. Personal use only.
- `custom --url 'https://host/{z}/{x}/{y}.png' [--api-key K]`: your own tile server, or a keyed provider whose
  terms you have checked allow offline storage.
- No Google source, by design (their terms forbid offline storage). The OSM standard tile server is not offered
  either (policy forbids prefetch, and it blocks this kind of client).

Adding a source: subclass `TileSource` in `trailslate/sources/` (return a 256 x 256 PIL image from
`get_tile(z, x, y)`, optional `prepare(bbox, zooms)`), register it in `trailslate/sources/__init__.py`.
Network sources must cache, rate limit and use the generic `USER_AGENT` in `sources/base.py` (no personal details).

## Region packs (2026-12-10): a whole province plus hiking detail

The firmware zooms through every zoom present in a pack and hatches missing tiles, so one pack can hold a light
overview of a big area and detail only where people walk. Three steps (all cached, so `--offline` reruns work):

```sh
.venv/bin/python regions/make_boundary.py 1903516 regions/hanoi_boundary.geojson     # OSM boundary relation
.venv/bin/python make_pack.py --bbox 105.2889,20.5645,106.0201,21.3855 --zooms 9-12 \
    --profile overview --detail low -o regions/build/hanoi_overview.tpk
.venv/bin/python merge_packs.py regions/hanoi.json      # -> ../firmware/data/maps/hanoi.tpk
```

- `--profile overview` (osm-render): bigger roads only (motorway/trunk z9, primary z10, secondary z11, tertiary
  z12), thin lines, rivers, canals, water, forest, towns and peaks; forest patches and ponds smaller than about
  20 x 20 px and 6 x 6 px left out; fixed contour table. Any area size: the Overpass query is split into chunks of at
  most 2500 km2 (Hanoi: 4 queries). Data stops at the area's z-max tile edge.
- `merge_packs.py RECIPE.json`: copies tiles byte for byte from several packs; per layer a zoom range, `clip` to
  the recipe's boundary (+ `clip_buffer_km`), `bbox_only`, or `near_gpx` + `near_m`. Later layers win. Prints the
  size per zoom and layer against `budget`. Recipe format in the script's docstring; the Hanoi one is
  `regions/hanoi.json` (province z9-12 + Ham Lon z13-16 from `samples/hamlon.tpk`, 1,436,804 bytes).
- Measured (Hanoi, overview style): z9 3.9 KB/tile, z10 5.8, z11 7.4, z12 7.4 (city and hill tiles 9 to 12 KB).
  Province-wide z12 is 71 tiles (522 KB) after clipping; a province-wide z13 would be about 280 tiles, roughly 2 MB,
  so z13+ only fits for small areas.

## convert_trails.py: trail files to GPX 1.1

Reads GPX (1.0, 1.1, broken: BOM, junk, bare ampersands, extensions, 0,0 points), KML (Point, LineString,
MultiGeometry, gx:Track), KMZ, GeoJSON (all geometry types; Polygons become a track of the outer ring), TCX
(activities and courses with course points) and FIT (records and course points). Unknown extensions are sniffed.
Writes plain GPX 1.1 in schema order (wpt, rte, trk), names everywhere, no extensions.

```sh
.venv/bin/python convert_trails.py route.kmz -o ../firmware/data/trails/route.gpx
.venv/bin/python convert_trails.py ride.fit --simplify 5 --no-time -o ride.gpx      # Douglas-Peucker 5 m
.venv/bin/python convert_trails.py a.gpx b.kml c.geojson --merge --name "Trip" -o trip.gpx
.venv/bin/python convert_trails.py exports/*.tcx --out-dir out/
```

It reports tracks/routes/waypoints, point counts before and after simplification, and bytes in and out.
`--simplify 3` to `5` is a good default for hiking tracks (invisible at z16, often halves the file);
`--no-time` and `--no-ele` shrink files further; `--precision 5` (about 1 m) also helps.

## slate_update.py: update a slate over WiFi

Standard library only. Talks to a slate in update mode (Menu > Update over WiFi, or hold UP + DOWN while it
starts); the procedure and the raw curl commands are in `../firmware/README.md` "Update over WiFi".

```sh
export SLATE_HOST=192.168.4.1 SLATE_PASSWORD=lanterns         # both shown on the slate's screen (one 8-letter word since 1.3.2)
python3 slate_update.py info                                  # firmware, storage, files
python3 slate_update.py rm /maps/hamlon.tpk
python3 slate_update.py put out/hamlon.tpk                    # .tpk -> /maps, .gpx -> /trails
python3 slate_update.py firmware ../firmware/.pio/build/s3zero/firmware.bin   # MD5, wait, you hold UP + DOWN, keep, restart
python3 slate_update.py wifi --ssid Home --password-wifi secret   # add a network (up to 5); --forget Home, --clear
```

If a new firmware changes the device password (1.3.1 to 1.3.2 does, once), `firmware` sees the trial answer 401,
says so and asks for the new word from the slate's screen (or pass `--new-password WORD`), then holds on to the
trial and keeps it as usual.

```sh
```

## preview.py: see a pack without hardware

```sh
.venv/bin/python preview.py samples/bavi.tpk --gpx samples/bavi_trails.gpx --zoom 15 \
    --center 21.062,105.362 -o previews/check.png
```

Renders 800 x 480 at the 4 panel grays: tiles from the pack (missing tiles white with a faint hatch, as the
firmware does), trails in black 3 px with a white halo, waypoints, scale bar, a status strip and the attribution.
This approximates the firmware's screen; the firmware's host harness is the authority on its actual layout.

## Samples (for the firmware host renderer)

| File | What |
|---|---|
| `samples/bavi.tpk` | Ba Vi National Park, Hanoi. bbox 105.33,21.03,105.42,21.10, z12-15, 105 tiles, 801,956 bytes, RLU |
| `samples/bavi.txt` | its attribution sidecar |
| `samples/bavi_trails.gpx` | summit footpaths (6 tracks) and 4 named peaks from OSM, simplified 2 m, 4.6 KB |
| `samples/bavi_paths.geojson` | the same data before conversion (input example for convert_trails) |
| `samples/make_sample_trails.py` | rebuilds the GeoJSON from the cached Overpass data |

Good test views: `--center 21.062,105.362` (summits) at z12 to z15. Peaks: Dinh Vua 1296 m at 21.0580,105.3673;
Dinh Tan Vien 1226 m at 21.0623,105.3607.

## Previews in this folder

- `previews/bavi_trails_z12.png` to `z16.png`: osm-render sample with the trail overlay (z16 from a 12-16 build
  that is not kept in samples).
- `previews/opentopomap_trails_z14.png`: same view from OpenTopoMap for comparison.
- Ham Lon pack (2026-12-08) rebuilt with `make_pack.py --bbox 105.77,21.285,105.825,21.328 --zooms 12-16
  --source osm-render --offline --detail low --skip-labels-gpx samples/hamlon.gpx -o samples/hamlon.tpk`
  (1,207,054 bytes). `--detail low`: unclassified roads from z14, residential z15, service roads and buildings
  z16. `--skip-labels-gpx`: baked peak/place labels with the same name as a GPX waypoint within 400 m are left
  out (the slate draws those itself). The old pack is in `../firmware/.backup-2026-12-08b/project-root/tools/`.
- `previews/labels/round3_z12/14/16.png` (Gray) and `_mono.png` (Fast B&W, detail Low): firmware 1.3.0 with that
  pack.
- `previews/labels/` (2026-12-08, firmware host renderer, Ham Lon pack): `before_z12/14/16.png` and `_mono.png`
  are firmware 1.1.0 (big overlapping waypoint labels, Bayer dither); `after_*.png` is 1.2.0 Gray mode and
  `after_*_mono.png` 1.2.0 Fast B&W (small labels without overlaps, map-aware 1-bit conversion). See
  `../firmware/README.md` "Status (2026-12-08)".
- `previews/palette_opentopomap_before.png` and `_naive`, `_tone`, `_tone-dither`, `_after_topo`: palette
  experiments. Brightness alone turns hillshade into blobs; the hue classifier (`topo`) gives clean forest,
  water and roads.
- `previews/pack/*_before.png` / `*_after.png`: centre tile per zoom, renderer output vs packed 4-level tile.

## Layout

```
make_pack.py  convert_trails.py  preview.py      CLIs
slate_update.py            WiFi update helper for the slate (no dependencies)
trailslate/tpk.py          TPK1 writer/reader, RLU codec (reference decoder)
trailslate/palette.py      4-gray reduction presets and the topo colour classifier
trailslate/tiles.py        Web Mercator math
trailslate/trails.py       readers, Douglas-Peucker, GPX 1.1 writer
trailslate/sources/        base.py (cache, rate limit, User-Agent), osmrender.py, xyz.py
tests/                     pytest: pack round trips, C-sketch decoder port, every trail format (FIT built in-test)
```

## Status (2026-11-25)

**Works**
- TPK1 writer and reader, RLU compression (frozen in FORMAT.md, worked example verified by tests), identical tile
  dedupe, binary-search reader identical to the firmware's lookup.
- osm-render source end to end (Overpass + DEM contours + labels), OpenTopoMap and custom XYZ sources with cache,
  rate limit, per-run caps and the generic User-Agent.
- Palette presets with saved before/after previews; budget report and zoom suggestions; dry run.
- Trail conversion for GPX/KML/KMZ/GeoJSON/TCX/FIT, simplification, size report.
- 800 x 480 preview with trail overlay. 24 tests pass (`.venv/bin/python -m pytest`).

**Untested or rough**
- Real exports from Garmin Connect, Strava, Komoot, AllTrails, Google My Maps and Gaia: the parsers are tested on
  hand-made files (FIT encoded in the test), not on a corpus of real files. Feed it a few real ones.
- The 4 gray levels are approximated as 0/85/170/255. How the UC8179 panel actually renders dark vs light gray
  (and whether 4-gray mode is reliable at all) is unknown until hardware; if the firmware falls back to 1-bit,
  light gray forest may need to become a dither or white. A `tone-dither` preset exists but Bayer dither costs
  2 to 3 times the bytes.
- osm-render only tested on Ba Vi. Large areas (one Overpass query near the 5000 km2 cap), coastlines (not drawn),
  very dense cities and areas with no DEM coverage are untested.
- OSM data quirks show as is: Ba Vi's forest includes two 0.05 degree square "wood" multipolygons from an old
  import, so the forest has straight edges at z13 and below. That is the data, not a rendering bug.
- Labels use system fonts (Arial on macOS, DejaVu on Linux); other machines may render slightly different packs.
- Phase 2 WiFi upload page and LittleFS image building are firmware-side; nothing here writes into `firmware/`.
