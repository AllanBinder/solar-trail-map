"""Pack writer round trips and RLU codec checks (FORMAT.md is the contract)."""
import struct
from pathlib import Path

import numpy as np
import pytest

from trailslate import tpk

SAMPLE = Path(__file__).resolve().parents[1] / "samples" / "bavi.tpk"


def rows_decoder(payload):
    """Python port of the C sketch in FORMAT.md (64-byte row buffer, emits rows). Must agree with rlu_decode."""
    it = iter(payload)
    row = bytearray(64)
    out = bytearray()
    pos = 0
    while pos < 16384:
        b = next(it)
        if b < 0x80:
            n, kind = b + 1, 0
        else:
            kind = b >> 6
            if b & 0x3F == 0x3F:
                n = next(it) | next(it) << 8
            else:
                n = (b & 0x3F) + (3 if kind == 2 else 1)
            if kind == 2:
                v = next(it)
            elif pos < 64:
                raise ValueError("UP in first row")
        if n == 0 or pos + n > 16384:
            raise ValueError("overrun")
        for _ in range(n):
            if kind == 0:
                row[pos & 63] = next(it)
            elif kind == 2:
                row[pos & 63] = v
            pos += 1
            if pos & 63 == 0:
                out += row
    assert next(it, None) is None, "trailing bytes"
    return bytes(out)


def tile_variants():
    rng = np.random.default_rng(1)
    yield "white", np.full((256, 256), 3, np.uint8)
    yield "black", np.zeros((256, 256), np.uint8)
    yield "noise", rng.integers(0, 4, (256, 256), dtype=np.uint8)
    t = np.full((256, 256), 3, np.uint8)
    t[:, 100:103] = 0          # vertical line: UP copies
    t[50:53, :] = 1            # horizontal line: runs
    t[120:200, 30:90] = 2      # block
    t[::7, ::5] = 0            # sparse dots: literals
    yield "map-like", t
    g = np.tile(np.arange(256, dtype=np.uint8) % 4, (256, 1))
    yield "gradient", g
    c = (np.indices((256, 256)).sum(0) % 2 * 3).astype(np.uint8)
    yield "checker", c


@pytest.mark.parametrize("name,pix", list(tile_variants()))
def test_codec_roundtrip(name, pix):
    raw = tpk.pack_2bpp(pix)
    enc = tpk.rlu_encode(raw)
    assert tpk.rlu_decode(enc) == raw
    assert rows_decoder(enc) == raw
    assert np.array_equal(tpk.unpack_2bpp(raw), pix)
    assert len(enc) <= 16384 + 128


def test_pixel_packing_msb_first():
    pix = np.full((256, 256), 3, np.uint8)
    pix[0, :4] = [0, 1, 2, 3]
    raw = tpk.pack_2bpp(pix)
    assert raw[0] == 0x1B and raw[1] == 0xFF


def test_worked_example_bytes():
    raw = bytearray(b"\xff" * 16384)
    raw[64] = raw[128] = 0x1B
    assert tpk.rlu_encode(bytes(raw)) == bytes.fromhex("BDFF001BFF7F00BF403FFF")
    assert tpk.rlu_encode(b"\xff" * 16384) == bytes.fromhex("BF0040FF")
    assert tpk.rlu_decode(bytes.fromhex("BDFF001BFF7F00BF403FFF")) == bytes(raw)


def test_decoder_rejects_corrupt():
    with pytest.raises(ValueError):
        tpk.rlu_decode(bytes.fromhex("BF0040FF00"))   # trailing byte
    with pytest.raises(ValueError):
        tpk.rlu_decode(bytes.fromhex("BF0140FF"))     # 16385 bytes: overrun
    with pytest.raises(ValueError):
        tpk.rlu_decode(bytes.fromhex("C5"))           # UP in first row
    with pytest.raises(ValueError):
        tpk.rlu_decode(bytes.fromhex("BDFF"))         # ends early


@pytest.mark.parametrize("comp", [tpk.COMP_RLU, tpk.COMP_NONE])
def test_pack_roundtrip(tmp_path, comp):
    variants = dict(tile_variants())
    tiles = {}
    names = list(variants)
    keys = [(12, 3247, 1802), (13, 6494, 3604), (13, 6493, 3604), (13, 6493, 3605), (14, 12987, 7210),
            (14, 12987, 7211), (12, 3246, 1802)]
    for i, k in enumerate(keys):
        tiles[k] = variants[names[i % len(names)]]
    bbox = (105.33, 21.03, 105.42, 21.10)
    p = tmp_path / "t.tpk"
    st = tpk.write_tpk(p, tiles, bbox, compression=comp)
    assert p.stat().st_size == st["size"]
    data = p.read_bytes()
    # header, byte exact
    assert data[:4] == b"TPK1"
    ver, tsl, bpp, c, zmin, zmax, res, count = struct.unpack_from("<HBBBBBBI", data, 4)
    assert (ver, tsl, bpp, c, zmin, zmax, res, count) == (1, 8, 2, comp, 12, 14, 0, len(keys))
    la0, lo0, la1, lo1 = struct.unpack_from("<4i", data, 16)
    assert (la0, lo0, la1, lo1) == (210300000, 1053300000, 211000000, 1054200000)
    # index sorted by (z, x, y), offsets point at length-prefixed payloads
    idx = [struct.unpack_from("<4I", data, 32 + 16 * i) for i in range(count)]
    assert [e[:3] for e in idx] == sorted(keys)
    r = tpk.TpkReader(p)
    for k, pix in tiles.items():
        assert np.array_equal(r.tile(*k), pix), k
    assert r.tile(12, 0, 0) is None
    assert r.zooms() == [12, 13, 14]


def test_dedupe_shares_offsets(tmp_path):
    white = np.full((256, 256), 3, np.uint8)
    tiles = {(10, x, 5): white for x in range(5)}
    st = tpk.write_tpk(tmp_path / "w.tpk", tiles, (0, 0, 1, 1))
    assert st["shared"] == 4
    assert st["size"] == 32 + 5 * 16 + 4 + 4
    r = tpk.TpkReader(tmp_path / "w.tpk")
    assert len({e[3] for e in r.index}) == 1
    assert np.array_equal(r.tile(10, 3, 5), white)


@pytest.mark.skipif(not SAMPLE.exists(), reason="sample pack not built")
def test_sample_pack_decodes():
    r = tpk.TpkReader(SAMPLE)
    assert r.header.compression == tpk.COMP_RLU
    assert len(r.keys()) == r.header.tile_count > 0
    for k in r.keys():
        pl = r.payload(*k)
        assert rows_decoder(pl) == tpk.rlu_decode(pl)
        t = r.tile(*k)
        assert t.shape == (256, 256) and t.max() <= 3
