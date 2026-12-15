# Third party components

Map data, bundled in `firmware/data/`, `tools/samples/` and `tools/regions/`:

- Map and trail data: (c) [OpenStreetMap contributors](https://www.openstreetmap.org/copyright),
  available under the [Open Database License](https://opendatacommons.org/licenses/odbl/).
  Keep this credit with any map pack you share. The firmware shows it on Menu > Status.
- Contour lines: [AWS Terrain Tiles](https://registry.opendata.aws/terrain-tiles/)
  (see its [attribution list](https://github.com/tilezen/joerd/blob/master/docs/attribution.md)).

Fonts, bundled in `firmware/lib/mapcore/src/fonts/`:

- `FreeSans*`: from the Adafruit GFX Library, generated from GNU FreeFont.
- `LabelBold12.h`: generated from DejaVu Sans Bold (Bitstream Vera license).

`firmware/lib/mapcore/src/bmm150_math.*` follows the compensation formulas in
Bosch's BMM150_SensorAPI (BSD-3-Clause).

Pulled in at build time by PlatformIO (see `firmware/platformio.ini`):
[GxEPD2](https://github.com/ZinggJM/GxEPD2) (GPL-3.0), Adafruit GFX (BSD) and
Adafruit BusIO (MIT), and the Arduino core for ESP32 (LGPL-2.1). The source in
this repository is Apache 2.0, but because GxEPD2 is GPL-3.0 a compiled firmware
image is GPL-3.0 as a whole. If you redistribute a build, keep this notice and
GxEPD2's license with it. The exact source for each released image is the tag
of the same version.
