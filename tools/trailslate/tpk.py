"""TPK1 map pack writer/reader and the RLU tile codec. Byte layout: see tools/FORMAT.md."""
import struct
from dataclasses import dataclass

import numpy as np

MAGIC = b"TPK1"
VERSION = 1
HEADER_FMT = "<4sHBBBBBBI4i"  # 32 bytes
HEADER_SIZE = struct.calcsize(HEADER_FMT)
INDEX_FMT = "<IIII"
INDEX_SIZE = 16
TILE_PX = 256
ROW_BYTES = TILE_PX // 4          # 64
RAW_SIZE = TILE_PX * ROW_BYTES    # 16384

COMP_NONE = 0
COMP_RLU = 1

assert HEADER_SIZE == 32


# ---------------------------------------------------------------- 2bpp packing

def pack_2bpp(pixels):
    """pixels: uint8 array (256, 256) with values 0..3. Returns 16384 bytes, MSB-first."""
    p = np.asarray(pixels, dtype=np.uint8)
    if p.shape != (TILE_PX, TILE_PX) or p.max(initial=0) > 3:
        raise ValueError("tile must be 256x256 with values 0..3")
    f = p.reshape(-1, 4)
    return (f[:, 0] << 6 | f[:, 1] << 4 | f[:, 2] << 2 | f[:, 3]).astype(np.uint8).tobytes()


def unpack_2bpp(raw):
    b = np.frombuffer(raw, dtype=np.uint8)
    if b.size != RAW_SIZE:
        raise ValueError("raw tile must be 16384 bytes")
    out = np.stack([(b >> 6) & 3, (b >> 4) & 3, (b >> 2) & 3, b & 3], axis=1)
    return out.reshape(TILE_PX, TILE_PX)


# ---------------------------------------------------------------- RLU codec

def _emit_len(out, op, n, short_max, short_bias):
    """Append an op byte with a 6-bit length field, using the 16-bit extension when needed."""
    if short_bias <= n <= short_max:
        out.append(op | (n - short_bias))
    else:
        out.append(op | 0x3F)
        out += struct.pack("<H", n)


def rlu_encode(raw):
    """Encode one 16384-byte tile. Greedy: prefer UP copies, then RUNs, else LITERAL."""
    data = bytes(raw)
    n = len(data)
    if n != RAW_SIZE:
        raise ValueError("raw tile must be 16384 bytes")
    out = bytearray()
    lit = bytearray()

    def flush():
        nonlocal lit
        while lit:
            chunk = lit[:128]
            lit = lit[128:]
            out.append(len(chunk) - 1)
            out.extend(chunk)

    i = 0
    W = ROW_BYTES
    while i < n:
        # run length at i
        r = 1
        v = data[i]
        while i + r < n and data[i + r] == v and r < 0xFFFF:
            r += 1
        # up-copy length at i
        u = 0
        if i >= W:
            while i + u < n and data[i + u] == data[i + u - W] and u < 0xFFFF:
                u += 1
        if u >= 2 and u >= r:
            flush()
            _emit_len(out, 0xC0, u, 63, 1)
            i += u
        elif r >= 3:
            flush()
            _emit_len(out, 0x80, r, 65, 3)
            out.append(v)
            i += r
        else:
            lit.append(v)
            i += 1
    flush()
    return bytes(out)


def rlu_decode(payload, out_size=RAW_SIZE):
    """Reference decoder. Mirrors the C sketch in FORMAT.md: only needs the last 64 output bytes."""
    out = bytearray()
    p = 0
    n = len(payload)
    while len(out) < out_size:
        if p >= n:
            raise ValueError("payload ended early")
        b = payload[p]
        p += 1
        kind = b >> 6
        f = b & 0x3F
        if b < 0x80:  # LITERAL
            cnt = b + 1
            if p + cnt > n:
                raise ValueError("literal past end")
            out += payload[p:p + cnt]
            p += cnt
            continue
        if f == 63:
            cnt = payload[p] | payload[p + 1] << 8
            p += 2
        else:
            cnt = f + (3 if kind == 2 else 1)
        if kind == 2:  # RUN
            v = payload[p]
            p += 1
            out += bytes([v]) * cnt
        else:  # UP
            if len(out) < ROW_BYTES:
                raise ValueError("UP op in first row")
            for _ in range(cnt):
                out.append(out[-ROW_BYTES])
        if len(out) > out_size:
            raise ValueError("op overruns tile")
    if p != n:
        raise ValueError(f"trailing bytes in payload ({n - p})")
    return bytes(out)


def encode_tile(pixels, compression=COMP_RLU):
    raw = pack_2bpp(pixels)
    if compression == COMP_NONE:
        return raw
    if compression == COMP_RLU:
        return rlu_encode(raw)
    raise ValueError(f"unknown compression {compression}")


def decode_payload(payload, compression):
    if compression == COMP_NONE:
        if len(payload) != RAW_SIZE:
            raise ValueError("uncompressed payload must be 16384 bytes")
        return bytes(payload)
    if compression == COMP_RLU:
        return rlu_decode(payload)
    raise ValueError(f"unknown compression {compression}")


# ---------------------------------------------------------------- pack file

def _e7(v):
    return int(round(v * 1e7))


def write_tpk(path, tiles, bbox, compression=COMP_RLU, dedupe=True):
    """tiles: dict {(z, x, y): pixels(256x256 uint8 0..3) or pre-encoded bytes}.
    bbox: (min_lon, min_lat, max_lon, max_lat). Returns stats dict."""
    keys = sorted(tiles)
    if not keys:
        raise ValueError("no tiles")
    zs = [k[0] for k in keys]
    payloads = []
    for k in keys:
        t = tiles[k]
        payloads.append(t if isinstance(t, (bytes, bytearray)) else encode_tile(t, compression))
    data_start = HEADER_SIZE + INDEX_SIZE * len(keys)
    offsets = []
    blob = bytearray()
    seen = {}
    shared = 0
    for pl in payloads:
        pl = bytes(pl)
        if dedupe and pl in seen:
            offsets.append(seen[pl])
            shared += 1
            continue
        off = data_start + len(blob)
        blob += struct.pack("<I", len(pl)) + pl
        seen[pl] = off
        offsets.append(off)
    min_lon, min_lat, max_lon, max_lat = bbox
    header = struct.pack(HEADER_FMT, MAGIC, VERSION, 8, 2, compression, min(zs), max(zs), 0, len(keys),
                         _e7(min_lat), _e7(min_lon), _e7(max_lat), _e7(max_lon))
    index = b"".join(struct.pack(INDEX_FMT, z, x, y, off) for (z, x, y), off in zip(keys, offsets))
    with open(path, "wb") as fh:
        fh.write(header)
        fh.write(index)
        fh.write(blob)
    size = len(header) + len(index) + len(blob)
    per_zoom = {}
    for (z, _, _), pl in zip(keys, payloads):
        c, b = per_zoom.get(z, (0, 0))
        per_zoom[z] = (c + 1, b + len(pl) + 4 + INDEX_SIZE)
    return {"size": size, "tiles": len(keys), "shared": shared, "per_zoom": per_zoom,
            "raw_size": RAW_SIZE * len(keys)}


@dataclass
class TpkHeader:
    version: int
    tile_size_log2: int
    bpp: int
    compression: int
    min_zoom: int
    max_zoom: int
    tile_count: int
    bbox: tuple  # (min_lon, min_lat, max_lon, max_lat)


class TpkReader:
    def __init__(self, path):
        with open(path, "rb") as fh:
            self.data = fh.read()
        (magic, ver, tsl, bpp, comp, minz, maxz, _res, count,
         la0, lo0, la1, lo1) = struct.unpack_from(HEADER_FMT, self.data, 0)
        if magic != MAGIC:
            raise ValueError("not a TPK1 file")
        if ver != VERSION or tsl != 8 or bpp != 2:
            raise ValueError(f"unsupported TPK variant v{ver} tsl{tsl} bpp{bpp}")
        self.header = TpkHeader(ver, tsl, bpp, comp, minz, maxz, count,
                                (lo0 / 1e7, la0 / 1e7, lo1 / 1e7, la1 / 1e7))
        self.index = [struct.unpack_from(INDEX_FMT, self.data, HEADER_SIZE + i * INDEX_SIZE) for i in range(count)]
        self._keys = [e[:3] for e in self.index]
        if self._keys != sorted(self._keys):
            raise ValueError("index not sorted by (z, x, y)")

    def keys(self):
        return list(self._keys)

    def find(self, z, x, y):
        """Binary search, same as the firmware."""
        lo, hi = 0, len(self._keys) - 1
        key = (z, x, y)
        while lo <= hi:
            mid = (lo + hi) // 2
            k = self._keys[mid]
            if k == key:
                return self.index[mid][3]
            if k < key:
                lo = mid + 1
            else:
                hi = mid - 1
        return None

    def payload(self, z, x, y):
        off = self.find(z, x, y)
        if off is None:
            return None
        (ln,) = struct.unpack_from("<I", self.data, off)
        return self.data[off + 4: off + 4 + ln]

    def tile(self, z, x, y):
        """Decoded tile as (256, 256) uint8 array of 0..3, or None if missing."""
        pl = self.payload(z, x, y)
        if pl is None:
            return None
        return unpack_2bpp(decode_payload(pl, self.header.compression))

    def zooms(self):
        return sorted({k[0] for k in self._keys})
