"""Region packs (2026-12-10): tile selection and merge_packs.py."""
import json

import numpy as np

import merge_packs
from trailslate import tpk
from trailslate.select import tiles_touching_polygons
from trailslate.tiles import lonlat_to_tile


def test_polygon_selection_with_buffer():
    sq = [[(105.80, 21.00), (105.85, 21.00), (105.85, 21.05), (105.80, 21.05), (105.80, 21.00)]]
    z = 14
    inside = lonlat_to_tile(105.825, 21.025, z)
    far = lonlat_to_tile(106.00, 21.025, z)
    near = lonlat_to_tile(105.857, 21.025, z)  # about 0.7 km east of the edge
    t0 = tiles_touching_polygons(sq, z, 0.0)
    t1 = tiles_touching_polygons(sq, z, 1.5)
    assert inside in t0 and far not in t0 and far not in t1
    assert near in t1 and t0 <= t1


def test_merge_later_layer_wins_and_zoom_filter(tmp_path):
    a = np.full((256, 256), 3, np.uint8)
    b = np.zeros((256, 256), np.uint8)
    bb = (105.0, 21.0, 105.1, 21.1)
    tpk.write_tpk(tmp_path / "a.tpk", {(12, 1, 1): a, (13, 2, 2): a}, bb)
    tpk.write_tpk(tmp_path / "b.tpk", {(12, 1, 1): b, (14, 4, 4): b}, bb)
    (tmp_path / "r.json").write_text(json.dumps({
        "out": "m.tpk", "layers": [{"pack": "a.tpk"}, {"pack": "b.tpk", "zooms": "12"}]}))
    assert merge_packs.main([str(tmp_path / "r.json")]) == 0
    r = tpk.TpkReader(tmp_path / "m.tpk")
    assert r.keys() == [(12, 1, 1), (13, 2, 2)]
    assert (r.tile(12, 1, 1) == 0).all() and (r.tile(13, 2, 2) == 3).all()
