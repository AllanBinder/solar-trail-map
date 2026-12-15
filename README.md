# Solar Trail Map

An offline e-ink trail map you build yourself: a 7.5 inch e-paper screen, an
ESP32-S3, GPS, a compass and eight small solar panels in a clear acrylic case.
Maps and trails are stored on the device, so it needs no phone and no signal.

![The map on a trail area](tools/previews/hamlon_trails_z14.png)

**Build guide: [muonsortes.com/trail-map](https://muonsortes.com/trail-map)**
(sign up there if the full guide is not up yet)

## Install without a toolchain

Download `solar-trail-map-merged.bin` from
[Releases](https://github.com/AllanBinder/solar-trail-map/releases) and write it
at offset 0, or use the install button in the build guide (Chrome or Edge):

```sh
esptool.py --chip esp32s3 write_flash 0x0 solar-trail-map-merged.bin
```

This erases the board. The image comes with a sample map of Hanoi province and
the Ham Lon trails north of the city. Flash `wiring-check-merged.bin` first if
you want to check your wiring: it prints what it finds over USB at 115200 baud.

## Build from source

```sh
cd firmware
pio run -e s3zero -t upload     # the firmware
pio run -e s3zero -t uploadfs   # the maps and trails in data/
```

Every pin is in [`firmware/include/pins.h`](firmware/include/pins.h). Change
that one file if you wired yours differently.

## Put your own area on it

```sh
cd tools
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python make_pack.py --gpx my-hike.gpx --buffer-km 2 --zooms 12-15 -o out/my-hike.tpk
```

Then send the pack over WiFi from the map's own web page. Details:
[tools/README.md](tools/README.md) and [firmware/README.md](firmware/README.md).

## What is in here

| Folder | What |
|---|---|
| `firmware/` | PlatformIO project for the Waveshare ESP32-S3-Zero, with host tests |
| `tools/` | Python tools: map packs from OpenStreetMap, trail file converter, WiFi update helper |
| `hardware/` | Laser cut files for the acrylic case, the printed USB-C holder, and the scripts that make them |

## State of this version (1.3.3)

Works on the first unit: map, buttons, display, battery level, solar charging,
compass detection, and updates over WiFi with rollback.

Battery on the first unit: around 20 hours of on time, and about 12 hours in the
sun to charge. After a flat battery, plug USB-C power in to restart it.

Not proven yet:

- GPS and compass have had one short test. It found 6 satellites and the arrow
  showed the right position and heading, but it has not been used on a trail.
- The compass has not been measured against a real one. It is only right when
  held flat.
- The BMM150 compass is supported in code but has never been tested on hardware.

Do not rely on it as your only map.

## License

Source: [Apache 2.0](LICENSE). Case files: [CERN-OHL-P v2](hardware/LICENSE).
Map data: (c) OpenStreetMap contributors, ODbL. Compiled images include GxEPD2
and are GPL-3.0 as a whole. See [NOTICE](NOTICE) and [THIRD_PARTY.md](THIRD_PARTY.md).
