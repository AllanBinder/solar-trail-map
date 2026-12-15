"""--detail low and --skip-labels-gpx of the osm-render source (2026-12-08)."""
from trailslate.sources.osmrender import OSMRenderSource, fold_name


def test_fold_name():
    assert fold_name("Đỉnh Ngạo Thiên") == "dinhngaothien"
    assert fold_name("Núi Hàm Lợn") == "nuihamlon"
    assert fold_name("") == ""


def test_skip_labels_same_name_nearby_only():
    src = OSMRenderSource(offline=True, skip_labels=[(105.78889, 21.30568, "Đỉnh Ngạo Thiên")])
    assert src._is_waypoint(105.78890, 21.30570, "Đỉnh Ngạo Thiên", {})
    assert src._is_waypoint(105.78890, 21.30570, "", {"name": "Dinh Ngao Thien"})
    assert not src._is_waypoint(105.78890, 21.30570, "Núi A Hưn", {})       # other name
    assert not src._is_waypoint(105.80000, 21.30570, "Đỉnh Ngạo Thiên", {})  # 1.1 km away


def test_low_detail_road_zooms():
    normal, low = OSMRenderSource(offline=True), OSMRenderSource(offline=True, detail="low")
    assert normal._road_min_zoom("residential") == 13 and low._road_min_zoom("residential") == 15
    assert low._road_min_zoom("service") == 16
    assert low._road_min_zoom("path") == normal._road_min_zoom("path")
    assert low._road_min_zoom("primary") == normal._road_min_zoom("primary")
