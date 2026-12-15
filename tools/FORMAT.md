# TPK1 map pack format (byte exact)

Status: FROZEN 2026-11-25, format version 1, compression id 1 (RLU). If this file ever changes, a dated
change note goes right here at the top. No changes so far.

This is the contract between the Mac converter (`tools/`) and the device firmware (`firmware/`). It expands the
map pack contract with the compression scheme. The Python reference implementation is
`tools/trailslate/tpk.py` (`rlu_decode`, `TpkReader`); the sample pack is `tools/samples/bavi.tpk`.

## 1. Pixels

- Tiles are Web Mercator XYZ (slippy map) tiles, 256 x 256 px, standard OSM numbering (y = 0 at the north edge).
- 4 gray levels, 2 bits per pixel: `0` = black, `1` = dark gray, `2` = light gray, `3` = white.
- Raw tile = 16384 bytes: row-major, top row first, 64 bytes per row, 4 pixels per byte, MSB first.
  Pixel at column `c` of a row lives in byte `c >> 2`, bits `7 - 2*(c & 3)` and `6 - 2*(c & 3)`:
  `value = (byte >> (6 - 2*(c & 3))) & 3`. So byte `0x1B` = `00 01 10 11` = black, dark, light, white.

## 2. File layout (little-endian everywhere)

### Header, 32 bytes

| Offset | Type | Field | Value |
|---|---|---|---|
| 0 | char[4] | magic | `TPK1` |
| 4 | uint16 | version | 1 |
| 6 | uint8 | tile_size_log2 | 8 |
| 7 | uint8 | bpp | 2 |
| 8 | uint8 | compression | 0 = none, 1 = RLU (section 3). Packs from the converter use 1. |
| 9 | uint8 | min_zoom | lowest z present |
| 10 | uint8 | max_zoom | highest z present |
| 11 | uint8 | reserved | 0 |
| 12 | uint32 | tile_count | number of index entries |
| 16 | int32 | min_lat_e7 | WGS84 degrees x 1e7 |
| 20 | int32 | min_lon_e7 | |
| 24 | int32 | max_lat_e7 | |
| 28 | int32 | max_lon_e7 | |

The fields fill exactly 32 bytes; there is no padding. The bbox is the area the user asked for (tiles cover at
least that, usually a bit more). Not every zoom between min and max is guaranteed to be present; check the index.

### Index, tile_count x 16 bytes, starting at offset 32

| Offset in entry | Type | Field |
|---|---|---|
| 0 | uint32 | z |
| 4 | uint32 | x |
| 8 | uint32 | y |
| 12 | uint32 | offset (from file start) to the tile record |

Sorted ascending by (z, x, y) as a tuple, so binary search on (z, x, y) works. Several entries MAY share the same
offset (identical tiles, e.g. blank areas, are stored once). Treat records as read-only.

### Tile record, at `offset`

| Type | Field |
|---|---|
| uint32 | payload_length (bytes) |
| uint8[payload_length] | payload, compressed with the header's scheme |

With compression 0 the payload is the 16384 raw bytes. Tile records follow the index; their order is unspecified.

## 3. Compression id 1: RLU (Run, Literal, Up)

A byte-oriented scheme over the 16384 raw bytes of one tile. Each tile is independent. Decoding emits output bytes
strictly in order and only ever looks back exactly 64 bytes (one row), so the whole decoder state is **one 64-byte
row buffer**. There is no other window, no dictionary, no bit reader.

Read one op byte `b`, then:

| `b` | Op | Count `n` | Following bytes | Output |
|---|---|---|---|---|
| `0x00..0x7F` | LITERAL | `n = b + 1` (1..128) | `n` bytes | copy them |
| `0x80..0xBE` | RUN | `n = (b & 0x3F) + 3` (3..65) | 1 value byte `v` | `v` repeated `n` times |
| `0xBF` | RUN, long | `n` = next uint16 LE (1..65535) | uint16 `n`, then `v` | `v` repeated `n` times |
| `0xC0..0xFE` | UP | `n = (b & 0x3F) + 1` (1..63) | none | `n` bytes, each equal to the output byte 64 positions earlier |
| `0xFF` | UP, long | `n` = next uint16 LE (1..65535) | uint16 `n` | as UP |

Rules:

- UP means "same byte as directly above" (previous row, same byte column). Copies are byte by byte, so an UP longer
  than 64 repeats rows, exactly like an LZ77 copy with distance 64. UP never appears while fewer than 64 bytes have
  been output (the encoder guarantees it; a decoder may treat it as corrupt).
- Ops may span row boundaries freely.
- The payload decodes to exactly 16384 bytes and is consumed exactly. An op that would run past 16384 bytes means a
  corrupt tile: render it as missing.
- Worst case size is 16384 + 128 bytes (all literals); typical map tiles compress to 10 to 35 percent.

### Streaming decoder with a 64-byte buffer (C sketch)

Keep `row[64]`. When writing output position `pos`, `row[pos & 63]` still holds the byte from position `pos - 64`,
which is exactly what UP needs. So UP leaves the byte as is, RUN and LITERAL overwrite it, and every 64 bytes the
finished row is handed to the caller (blit into the framebuffer at screen offset, clip, etc.).

```c
// Returns 0 on success, -1 on corrupt payload. next_byte() reads the payload (buffered file read is fine).
// emit_row(rowIndex 0..255, const uint8_t row[64]) receives each finished row of 2bpp packed pixels.
int rlu_decode_tile(int (*next_byte)(void *ctx), void *ctx,
                    void (*emit_row)(int row_index, const uint8_t *row, void *user), void *user) {
  uint8_t row[64];
  uint32_t pos = 0;
  while (pos < 16384) {
    int b = next_byte(ctx); if (b < 0) return -1;
    uint32_t n; int kind; uint8_t v = 0;
    if (b < 0x80) { n = b + 1; kind = 0; }                       // LITERAL
    else {
      kind = (b >> 6);                                            // 2 = RUN, 3 = UP
      if ((b & 0x3F) == 0x3F) {                                   // long form
        int lo = next_byte(ctx), hi = next_byte(ctx); if (lo < 0 || hi < 0) return -1;
        n = (uint32_t)lo | ((uint32_t)hi << 8);
      } else n = (b & 0x3F) + (kind == 2 ? 3 : 1);
      if (kind == 2) { int t = next_byte(ctx); if (t < 0) return -1; v = (uint8_t)t; }
      else if (pos < 64) return -1;
    }
    if (n == 0 || pos + n > 16384) return -1;
    while (n--) {
      uint8_t *cell = &row[pos & 63];
      if (kind == 0) { int t = next_byte(ctx); if (t < 0) return -1; *cell = (uint8_t)t; }
      else if (kind == 2) *cell = v;
      /* kind == 3 (UP): *cell already holds the byte from the row above */
      pos++;
      if ((pos & 63) == 0) emit_row((int)(pos >> 6) - 1, row, user);
    }
  }
  return 0;
}
```

## 4. Worked example

A tile that is all white (`0xFF`) except that rows 1 and 2 begin with byte `0x1B` (pixels black, dark, light, white
in columns 0..3). Raw bytes: positions 0..63 are `FF`; position 64 is `1B`; 65..127 are `FF`; 128 is `1B`;
129..16383 are `FF`.

The converter's encoder produces this 11-byte payload:

```
BD FF  00 1B  FF 7F 00  BF 40 3F FF
```

| Bytes | Op | Meaning | Output position after |
|---|---|---|---|
| `BD FF` | RUN | `0xBD & 0x3F` = 61, n = 64, value `FF`: row 0 white | 64 |
| `00 1B` | LITERAL | n = 1, byte `1B` | 65 |
| `FF 7F 00` | UP long | n = 0x007F = 127: copies bytes 1..127 into 65..191. Positions 65..127 copy row 0 (`FF`), position 128 copies position 64 (`1B`), 129..191 copy `FF` | 192 |
| `BF 40 3F FF` | RUN long | n = 0x3F40 = 16192, value `FF` | 16384, done |

The tile record in the file is then `0B 00 00 00` (payload_length 11) followed by those 11 bytes.
A completely white tile encodes as `BF 00 40 FF` (RUN long, n = 0x4000 = 16384).

## 5. Pack sidecar (optional, informational)

`make_pack` also writes `<name>.txt` next to the pack with the source, attribution line and zooms. OSM-derived
maps must show the attribution "(c) OpenStreetMap contributors" somewhere a user can find it (status screen or menu
is enough). The firmware may hard-code that line or read the first line of the sidecar; it is not part of TPK1.

## 6. Trail files

Not part of TPK. `convert_trails` writes plain GPX 1.1 (UTF-8, no extensions, `trk/trkseg/trkpt`, `rte/rtept`,
`wpt` with `name`; `ele` and `time` kept when present).
