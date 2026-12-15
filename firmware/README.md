# Solar Trail Map firmware (internal name: Trail Slate)

Offline e-ink trail map for the Waveshare ESP32-S3-Zero + Waveshare 7.5" e-Paper HAT V2 (800 x 480),
ATGM336H GPS, MMC5983MA compass (mag_0) or a Bosch BMM150 (Waveshare board, untested) and six buttons. The map pack
format is `../tools/FORMAT.md` (TPK1, RLU compression), produced by the converter in `../tools/`.

## Layout

| Path | What |
|---|---|
| `platformio.ini`, `partitions.csv` | ESP32-S3-Zero build (4 MB flash, 2 MB PSRAM): two 1152 KB OTA app slots + 1728 KB LittleFS for maps (sizes and reasoning in `partitions.csv`) |
| `include/pins.h` | Every pin, as wired in the guide |
| `include/config.h` | Every tunable (refresh policy, cache size, sleep timers, compass axes, ...) |
| `lib/mapcore/` | Hardware-independent core, shared by the device and the host build: Web Mercator math, viewport, TPK reader + RLU decoder, tile cache, streaming GPX parser, 2 bpp canvas + fonts, map/overlay drawing, menu/app logic, NMEA parser, compass math, refresh policy, dithering |
| `src/` | Device glue only: e-paper output (with the 4-gray mode), buttons, GPS, compass driver, LittleFS + NVS, battery, sleep, update over WiFi (`update_mode.*`, `update_page.h`, `ota_guard.*` rollback, `device_id.*` hotspot name/password) |
| `scripts/build_stamp.py` | Pre-build hook: keeps the build time on the Status screen and update page current |
| `host/` | Native build: unit tests, synthetic test data generator, PNG renderer |
| `data/` | What `pio run -t uploadfs` puts on the device: `data/maps/*.tpk`, `data/trails/*.gpx` |
| `../tools/slate_update.py` | Host helper for update over WiFi (info, ls, rm, put, firmware with MD5 + confirm) |

## Build and flash the device

```sh
cd firmware
pio run                      # builds s3zero (Fast B&W + Gray, menu switch), s3zero_mono (Fast B&W only) and s3zero_diag
pio run -e s3zero -t upload  # USB: bootloader, partition table, otadata (selects app0) and the app
pio run -e s3zero -t uploadfs   # USB: data/ into the LittleFS partition (maps + trails)
pio device monitor           # USB CDC log
```

**First flash of the OTA layout (2026-12-06) must be over USB, `upload` first, then `uploadfs`.** The
partition table changed (two app slots; LittleFS moved from 0x190000 to 0x250000), so the old map files are
gone until `uploadfs` runs. Do both before the case is sealed; after that, firmware and maps go over WiFi
(next section). `uploadfs` replaces the whole filesystem, so everything that should be on the device has to be
in `data/`. NVS (saved view, compass calibration, saved WiFi networks) is at the same place and survives both.
A USB `upload` always boots app0 again, even if a newer WiFi update sits in app1.

Before sealing, write down the hotspot name and device password (one 8-letter word since 1.3.2): Menu > Status
shows them (line "Update WiFi"), as does the USB log at every start. They are derived from the chip and do not
change any more (1.3.2 changed the password once, see its status).

If the USB serial log is needed while testing, build with `-DTS_LIGHT_SLEEP=0` (add to `build_flags`):
light sleep drops the native USB port.

## Put real maps on it

1. Make a pack with the converter (`../tools/README.md`), e.g. `../tools/samples/bavi.tpk`.
2. Copy packs to `data/maps/` (up to 8, names under 32 characters) and GPX 1.1 files to `data/trails/`
   (the converter turns KML/GeoJSON/TCX/FIT into clean GPX).
3. Keep the total under about 1.65 MB, then `pio run -e s3zero -t uploadfs` (USB), or upload the files one by
   one over WiFi (next section).

`data/` currently holds the Hanoi province pack (`maps/hanoi.tpk`, 1,436,804 bytes, 2026-12-10: whole province
at z9-12, Ham Lon detail at z13-16) and the Ham Lon trail (`trails/hamlon.gpx`, 147,095
bytes): about 1.58 MB, `buildfs` checked (392 of 432 blocks). The previous Ham Lon pack is `../tools/samples/hamlon.tpk`. `make -C host data` adds the synthetic Sa Pa
demo instead.

## Host renderer and tests (no hardware, no PlatformIO)

```sh
cd firmware/host
make test        # unit tests (projection, RLU, pack reader, cache, GPX, NMEA, compass, refresh policy, app flow)
make demo        # synthesize build/fsroot (sapa_demo.tpk + .gpx) and render the scene set to build/out/
./build/render --root build/fsroot --out build/out --mono            # same, by hand
./build/render --root DIR --out OUT --keys "A A R +B D A"           # custom key sequence -> OUT/custom.png
./build/render --root DIR --out OUT --gps 21.06,105.37 --heading 200 --pack bavi.tpk
./build/render --root DIR --out OUT --center 21.3065,105.7975 --zoom 14 --name view --mono   # one map view
# --gray (Gray mode), --detail high (Fast B&W "Map detail: High"), --nolayer (no map layer)
```

`--root` is a folder laid out like the device filesystem (`maps/`, `trails/`). Keys: `U D L R A B`, `+` prefix
for a long press (sent as Short then Long, as the device does). Every frame is written as a 2-bit PNG (exactly the
device framebuffer: gray in Gray mode, already black and white in Fast B&W) and with `--mono` also as `_mono.png`,
the 1-bit image the panel gets (Fast B&W: `packTo1bpp` of the frame; Gray mode partials: `mapTo1bpp`). The renderer also prints the refresh the policy would choose for
each key (Fast B&W by default, `--gray` for Gray mode).

To render the converter's sample: make a folder with `maps/bavi.tpk` and `trails/bavi_trails.gpx` from
`../tools/samples/` and point `--root` at it (the tests also decode that pack if it exists).

## Controls

Since 1.3.0 a press acts **when the button goes down**, not when it is released. LEFT and B (the power pair)
wait 90 ms first: if the other one goes down in that time it is the LEFT + B chord and nothing pans or zooms.

| Button | Press | Still held after 0.7 s |
|---|---|---|
| D-pad | pan half a screen | pan another half (a full screen in all) |
| A | zoom in (next zoom present in the pack) | take the zoom back, centre on GPS (powers the GPS and waits up to 3 min for a fix) |
| B | zoom out | take the zoom back, open the menu: map pack, trails on/off, GPS tracking, calibrate compass, status, display (Fast B&W / Gray), map detail (Low / High), update over WiFi |

So a long A or B shows the zoom for a moment, then the GPS view or the menu at the zoom from before.
In the menu: UP/DOWN move, A (or RIGHT) selects, B (or LEFT) closes; holding does nothing more. "Display" switches
between Fast B&W and Gray, "Map detail" between Low and High (Fast B&W only); both are remembered (NVS). Hold
LEFT + B for 2 s: off / on.
Hold UP + DOWN for 2 s while the slate starts (or to wake it from "off"): recovery update mode (below).

## Update over WiFi

WiFi is off except in update mode. Update mode replaces map packs, trail files and the firmware without USB,
and is built so that a bad firmware cannot brick a sealed slate.

### Getting in

- **Menu > Update over WiFi** (long B, UP twice to "Update over WiFi", A).
- **Recovery:** hold **UP + DOWN** together for 2 s while the slate starts: cold power-on, after a watchdog
  reset, when waking it from sleep, or from "off" (instead of LEFT + B). Entered from "off" or from idle sleep
  and nobody logs in within 3 minutes (say, a squeeze in a bag), it goes back to off or to sleep (with the
  held buttons left out of the wake mask) instead of restarting; once someone has logged in, leaving update
  mode restarts into the map as usual. A recovery from cold power-on or a reset always restarts. This runs before any map, trail, GPS
  or compass code, so it works even when the map code of the installed firmware is broken. If a firmware
  crash-loops or hangs, keep UP + DOWN held: it is caught on the next restart.
- Automatically after a firmware update, on trial (see below).

The screen then shows the hotspot name, the password, the address and a status line ("waiting", "receiving
firmware 43%", "done, restarting"). Update mode ends with **B**, with Restart on the page, or after 10 minutes
without any request; WiFi then goes off and the slate restarts (so new packs and trails are loaded). It never
sleeps while in update mode.

### Networks and login

- **Own hotspot (always on):** network `trail-slate-XXXX`, WPA2, password = the device password, page at
  `http://192.168.4.1`. Since 1.3.2 the device password is **one plain lowercase 8-letter English word** (e.g.
  `lanterns`), picked from a list of 1517 words built into the firmware (`lib/mapcore/src/device_words.cpp`) by a
  SHA-256 over a label, the factory MAC and the chip's eFuse unique ID. Name and password are unique to the chip
  and stable across updates; they are on the screen, on Menu > Status and in the USB log. (1.3.1 and older used
  `xxxx-xxxx-xxxx`; the change is a one-time one.) A word is easy to type but guessable: about 1 in 1500, so
  anyone in range during update mode could find it by trying. Update mode only runs when started on the slate and
  ends after 10 minutes without requests.
- **Join networks (optional, so a laptop can stay on its normal WiFi):** up to **5** saved networks (say the
  phone hotspot, home and work). Add one on the page ("WiFi networks") or with `curl ... -d ssid=... -d pass=...
  /api/wifi`. Saving a name that is already saved replaces its password (it keeps its place in the list); saving
  a sixth forgets the oldest (the reply names it). Each has a Forget button on the page (`forget=NAME`); "Forget
  all" (`clear=1`) forgets every one. When update mode starts, the slate scans (about 2 s) and joins the saved
  network with the strongest signal; if that fails it tries the next one it saw; if the scan saw none of them
  (a hidden network, say) it tries them in saved order. All of that ends within 15 s (each try gets an even share
  of the time left, at least 5 s, so with nothing in range not all five may be tried). Joined, it shows the
  network and its IP and answers at `http://trail-slate.local`; the hotspot stays on as well. Otherwise it says
  so and uses only the hotspot. Changes to the list are used from the next start. Passwords of saved networks
  never leave the slate: `/api/info` lists names only. A network saved by 1.3.1 becomes slot 1 on update.
- **Login for the page and every endpoint:** HTTP Basic auth, user `slate`, password = the device password.
  The browser asks once. Requests from another web page (an Origin header that is not the slate) are refused.

### Commands (curl or the helper)

```sh
H=192.168.4.1                  # or trail-slate.local, or the IP on the screen
P=lanterns                     # device password from the screen (one 8-letter word)
curl -u slate:$P http://$H/api/info            # JSON: version, build, slot, trial, storage, files, WiFi, battery
#   "wifi": {"hotspot", "joined" (name or ""), "ip", "saved": [names, oldest first], "savedMax": 5}
curl -u slate:$P http://$H/api/files           # "size<TAB>path" lines + free bytes
curl -u slate:$P -H "Expect:" -d path=/maps/hamlon.tpk http://$H/api/delete
curl -u slate:$P -H "Expect:" -H "X-Name: hamlon.tpk" --data-binary @data/maps/hamlon.tpk http://$H/api/upload
curl -u slate:$P -H "Expect:" -H "X-Name: hamlon.gpx" --data-binary @data/trails/hamlon.gpx http://$H/api/upload
curl -u slate:$P -H "Expect:" -H "X-MD5: $(md5 -q .pio/build/s3zero/firmware.bin)" \
     --data-binary @.pio/build/s3zero/firmware.bin http://$H/api/firmware
curl -u slate:$P -H "Expect:" -X POST http://$H/api/confirm   # keep a trial firmware (409 until UP + DOWN held)
curl -u slate:$P -H "Expect:" --data-urlencode ssid=MyNetwork --data-urlencode pass=secret http://$H/api/wifi
curl -u slate:$P -H "Expect:" --data-urlencode forget=MyNetwork http://$H/api/wifi   # forget one network
curl -u slate:$P -H "Expect:" -d clear=1 http://$H/api/wifi   # forget all saved networks
curl -u slate:$P -H "Expect:" -X POST http://$H/api/restart   # leave update mode
curl -u slate:$P -H "Expect:" -d really=yes http://$H/api/format   # emergency: erase all maps and trails
```

Every reply is one line starting `OK:` or `ERROR:` with a matching HTTP status (add `--fail-with-body` to make
curl exit non-zero on errors). Uploads send the file as the
raw body with its name in `X-Name` (`X-Replace: 1` and `X-MD5` are optional); the multipart form also works:
`curl -u slate:$P -H "Expect:" -F file=@hamlon.tpk "http://$H/api/upload?replace=1"`, `curl -u slate:$P -H
"Expect:" -F file=@firmware.bin "http://$H/api/firmware?md5=..."`. (The query string is ignored on raw-body
uploads; this web server only parses it for forms.) Keep `-H "Expect:"` on every upload: for bodies over 1 MiB
curl otherwise sends `Expect: 100-continue` and waits for an answer this server never sends. The helper (Python
`http.client`) never sends it.

The same with the helper (`../tools/slate_update.py`, standard library only):

```sh
export SLATE_HOST=192.168.4.1 SLATE_PASSWORD=lanterns
python3 ../tools/slate_update.py info               # also lists the saved networks and the joined one
python3 ../tools/slate_update.py rm /maps/hamlon.tpk
python3 ../tools/slate_update.py put data/maps/hamlon.tpk [--replace]
python3 ../tools/slate_update.py firmware .pio/build/s3zero/firmware.bin   # MD5, wait, UP + DOWN, confirm, restart
python3 ../tools/slate_update.py wifi --ssid MyNetwork --password-wifi secret   # add (or change the password)
python3 ../tools/slate_update.py wifi --forget MyNetwork
python3 ../tools/slate_update.py wifi --clear       # forget all
```

If the firmware being installed has a different device password (only 1.3.1 to 1.3.2), the trial answers 401 to
the old one. `firmware` then says the password changed, asks for the new word from the slate's screen (or takes
`--new-password WORD`) and carries on with UP + DOWN and confirm; it never confirms without logging in. On the
slate's own hotspot the WiFi password changes too: rejoin `trail-slate-XXXX` with the new word while the helper
waits (it waits up to 6 minutes; the trial lasts 10).

### Maps and trails

- Only `/maps/<name>.tpk` and `/trails/<name>.gpx`: letters, digits, `- _ .`, under 32 characters. At most 8
  packs and 16 trail files. A `.tpk` must start with `TPK1`.
- Uploads stream to `/.upload.part` and are renamed to their name only when complete and the file on flash
  has exactly the number of bytes received (a failed close is caught), so a broken upload never leaves a half
  file under a pack's name; leftovers are removed whenever update mode starts.
- Free space is checked before anything is written (file size + about 1 % + 12 KB) and again on every write.
  **A big pack and its replacement do not fit side by side** (1.27 MB each in a 1728 KB partition): delete the old one
  first (page button, `rm`, `/api/delete`), or upload with `X-Replace: 1` / `--replace` / the page's tick box.
  Replace deletes the old file of the same name only if the new one then fits, and only after the first bytes
  of the new one check out (TPK1 header: magic, version, tile format, zooms, index size against the declared
  length; or `<gpx` near the start of a trail). **If the upload fails after that point (connection lost,
  storage error), there is no file of that name on the slate any more**; the reply and the screen say so
  ("failed: no hamlon.tpk now") and the pack must be uploaded again. Without replace, the reply says how much
  space is needed and what to delete.
- Files show up in the app when update mode ends (it restarts).

### Firmware updates and rollback

1. Build: `pio run -e s3zero` (bump `TS_FW_VERSION` in `include/config.h`; the helper refuses to keep a
   firmware whose version and build time did not change, unless `--same-build`). Upload `firmware.bin` (page,
   helper or curl). The slate refuses an image that is not an ESP32-S3 app with a SHA-256 digest, that lacks
   the Trail Slate update marker (so the diag build or another project can never be flashed by mistake: it
   could not be updated again), whose MD5 does not match (if given), or that is bigger than the 1152 KB slot.
   It is written to the inactive slot; the running firmware is untouched until the image has been verified.
2. The slate restarts into the new firmware **on trial**: it goes straight to update mode (screen "New
   firmware on trial"), the same early path the recovery buttons use.
3. **Keep it** within 10 minutes, in two steps: first **let go of all buttons, then hold UP + DOWN together for
   2 s on the slate** (the trial screen asks for it; a hold that started before the trial screen, or a stuck
   button, does not count; `/api/info` then says `"armed": true`), then "Keep this firmware" on the page
   (disabled until armed), `slate_update.py confirm`, or `POST /api/confirm` (409 until armed). The helper's
   `firmware` command waits for the slate, tells you to hold UP + DOWN, waits for `armed` and only then
   confirms; any failure, timeout or Ctrl-C leaves the firmware unconfirmed, so it rolls back.
4. Anything else rolls back to the previous firmware: B on the trial screen, Restart, 10 minutes without
   keeping it, a crash, a hang (30 s loop watchdog), a brownout or power loss before it is kept.

Why this criterion: on a sealed slate the only ways back into update mode are WiFi (with the password), the
buttons (menu or recovery chord) and the screen that shows the password. A firmware is only kept after a trial
boot through the same early path the recovery chord uses has shown WiFi + login working (the confirm
request), the buttons working through the normal button code (UP + DOWN, the recovery pair, held on the trial
screen) and, in practice, the screen (it tells you to do it). What it does not prove: the button wake from
sleep or from "off" (ext1 and `power::resumeOrStayOff`), which only a real sleep cycle exercises, so check the
recovery chord from "off" after any change to `src/power.cpp`, before relying on that firmware. Whether its map
code works is then visible on the screen. A second firmware upload is refused while one is on trial.

How it works on this build (checked in the installed Arduino core 2.0.17 / ESP-IDF 4.4): the framework is
built with `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`; `Update.end()` calls `esp_ota_set_boot_partition()`, which
verifies the image and marks the new slot `ESP_OTA_IMG_NEW`; the bootloader boots it once as
`PENDING_VERIFY`, and on any later boot turns a still-pending slot into `ABORTED` and boots the previous one.
The core would mark a new firmware valid at startup; `src/ota_guard.cpp` overrides the weak
`verifyRollbackLater()` hook (C linkage, returns true) so that only `/api/confirm` calls
`esp_ota_mark_app_valid_cancel_rollback()`. Details in `src/ota_guard.h`.

Rollback test builds: `pio run -e s3zero_rollback_test` (crashes when booting on trial) and
`-e s3zero_rollback_test_hang` (hangs until the watchdog fires). Upload either one over WiFi: the slate must
come back on the previous firmware. Both behave normally if flashed over USB.

### Limits

- The partition table (slot and filesystem sizes) can only change over USB. Firmware that outgrows 1152 KB
  cannot be installed on a sealed slate (1.3.2 build 1,030,736 bytes, 148,912 bytes free in the slot).
- The web server handles one request at a time; a browser that keeps an idle connection open can make the
  page wait a few seconds.
- A connection that stalls in the middle of an upload ends that upload after 5 s without data (raw body) or,
  for a multipart form, can block until the 30 s loop watchdog restarts the slate. Either way nothing
  half-written is kept and the current firmware still boots.
- Storage problems never block a firmware upload: WiFi and the server start before LittleFS is mounted. If
  the mount fails, or the previous mount attempt crashed (an RTC flag survives the reset; the attempt is then
  skipped once, also in normal mode, which then shows "No map packs"), file operations answer with an error,
  `/api/info` shows `"mounted": false` / `"skippedAfterCrash": true`, and Format works without a mount.
- E-paper: GxEPD2 waits up to 10 s per busy phase if the panel's BUSY line never answers. In update mode those
  waits feed the watchdog, and a redraw that takes over 15 s switches drawing off for the rest of update mode
  (`/api/info` `"display": "not answering"`), so WiFi stays usable with a dead panel. In normal map mode a
  dead panel can still make the loop watchdog restart the slate; hold UP + DOWN to get into update mode.
- The loop watchdog is armed first thing in `setup()`, so a firmware on trial that hangs anywhere during start
  also resets and rolls back. Holding LEFT + B for a long time cannot turn the slate on or loop it: after 10 s
  of both held, "off" sleeps with a 20 s timer and samples them once per wake (a few ms awake); once they come
  unstuck, a LEFT + B press can go unseen for up to 20 s.
- A button pressed while the slate draws "Asleep" cancels that sleep (it stays awake and counts it as input),
  so no button is ever left unable to wake it.
- Plain HTTP: the login crosses the joined network unencrypted (the hotspot itself is WPA2).

## How it works (short)

- **Display.** The app draws into a 2 bpp framebuffer (96 KB, PSRAM) in the pack's own pixel format. Two modes
  since 1.2.0, chosen in Menu > Display and saved in NVS (default Fast B&W).
  **Fast B&W:** every change is a fast partial refresh (OTP waveform picked with the forced temperature register,
  0xE5 = 0x6E; only the changed rows while the panel is awake) of a black/white frame; a fast full refresh
  (0xE5 = 0x5A) clears ghosting after 14 s without input once there were 4 partials (1.3.0).
  The panel stays powered for 15 s after a fast frame (no light sleep meanwhile), then goes to deep sleep. **Gray** (the 1.1.0 code, unchanged): full
  refreshes in **native 4-gray** (GxEPD2 has no gray mode for `GxEPD2_750_T7`, so `src/epd_display.cpp`
  subclasses it and sends Waveshare's own 4-gray sequence for this panel, two bit planes); pans and small overlay
  changes are GxEPD2's **1-bit partial refreshes**; after 4 s without input the screen settles back to 4-gray;
  every 6th partial and every zoom or screen change is a full refresh; the panel sleeps after every update and
  the old frame is re-sent before each partial. **1-bit conversion** (`mapTo1bpp`, both modes; it replaced the
  Bayer dither): dark gray (contours, streams, water, buildings) goes solid black where thin or at an area edge,
  with horizontal hatching every 3rd row inside water; light gray (forest, scree) becomes a sparse 2-in-16 dot
  screen; the "no map" hatch becomes dotted. `s3zero_mono` has Fast B&W only.
- **Maps.** The TPK index (16 bytes per tile) is loaded into RAM up to 128 KB, else binary searched on flash.
  Tiles stream through the RLU decoder (64-byte state) into a 40-tile LRU cache (640 KB PSRAM). Missing tiles
  are white with a faint hatch. Panning stops half a screen beyond the pack's bbox.
- **Trails.** GPX is parsed while streaming (no DOM), points are stored projected (8 bytes each, max 60000),
  names are folded to ASCII for the fonts (Vietnamese marks are stripped: "Ta Van", not "T? V?n").
- **Overlays.** Trails 3 px black with a 2 px white halo, waypoints + labels (no overlaps), position arrow (GPS course
  when moving, else compass) or dot, hollow when the fix is over 30 s old, north arrow + heading readout,
  scale bar, status strip (battery, GPS sats/fix age, tracking, pack, zoom, messages).
- **GPS.** Powered through `PIN_GPS_EN` only while centring or tracking. GGA + RMC parsed (any talker), and
  `$PCAS03` asks the module for just those two sentences.
- **Compass.** One-shot SET/RESET measurements, no continuous mode. Hard-iron (min/max centre) + diagonal
  soft-iron scale from the calibration screen, stored in NVS. Heading is only valid held flat (no accelerometer).
- **BMM150 alternative (added 2026-12-07, UNTESTED on hardware: no BMM150 and no slate were connected).** At start
  `Compass::begin()` probes the MMC5983MA as before (0x30, product ID 0x30); if it does not answer, it tries a
  Bosch BMM150 at 0x13, 0x10, 0x11, 0x12 (sets the power bit in 0x4B, waits 3 ms, expects chip ID 0x32 at 0x40).
  The Waveshare "BMM150 3-axis Magnetometer Sensor" board defaults to 0x13 (its wiki, as quoted by search
  results: the wiki itself blocked automated fetches). Forced-mode one-shots at the regular preset (nXY 9, nZ 15,
  about 10 ms), trim registers and the float temperature compensation from Bosch's BMM150_SensorAPI v2.0.0
  (`lib/mapcore/src/bmm150_math.*`, host tested), converted to MMC counts (163.84 per uT) so calibration and the
  status screen work unchanged. Suspended (about 1 uA) before deep sleep and power off. The status screen line
  and the serial "trail slate up" line name the chip ("Compass (BMM150 0x13): ..."). Axis mapping has its own
  `TS_BMM150_SWAP_XY` / `TS_BMM150_SIGN_X` / `TS_BMM150_SIGN_Y` in `config.h`, identity until confirmed. The
  `s3zero_diag` scan also prints "BMM150 chip id 0x.., expect 0x32" for anything at 0x10..0x13. Calibration in
  NVS is not tagged with the chip: recalibrate after swapping boards. Bench checklist:
  1. Detection: `s3zero_diag` shows the address and chip ID 0x32; the product firmware's serial line and Status
     screen say BMM150 and the address.
  2. Field magnitude: sqrt(x^2 + y^2 + z^2) of the readings (counts / 163.84) should be about 25 to 65 uT away
     from metal (around 45 uT in northern Vietnam). Far off means a unit, trim or packing error.
  3. Axis signs and mapping: turn flat through N, E, S, W and set the `TS_BMM150_*` values until the heading
     follows; check Z flips sign when the slate is turned face down.
  4. Calibration: Menu > Calibrate compass completes (ranges reach the 2500 count threshold) and offsets look sane.
  5. Heading against a real compass (or phone) at several headings, held flat, after calibration.
  6. Sleep current: deep sleep and Off current with the BMM150 fitted, compared with no compass board (expect
     only about 1 uA more for the chip, plus whatever the board's regulator and LED draw).
- **Power.** Light sleep between inputs when the GPS is off (buttons wake it), deep sleep after 5 minutes idle
  without tracking (any button wakes, the chip reboots and restores the view from NVS; the e-paper keeps showing
  the map with "Asleep" in the strip). Soft power switch (2026-12-02): hold Left + B for 2 s to turn off (strip says "Off"), hold both for 2 s to turn on; while off, any other press goes straight back to sleep without touching the display. A 30 s loop watchdog resets a hung loop. Tunables: `TS_POWER_*` and `TS_WATCHDOG_S` in `include/config.h`. View is saved to NVS 20 s after it stops changing and before deep sleep. WiFi is never on outside update mode (and update mode never sleeps).
