"""Trail converter tests: every input format to clean GPX 1.1, simplification, writer round trip."""
import io
import json
import struct
import zipfile
from datetime import datetime, timezone
from xml.etree import ElementTree as ET

import pytest

from trailslate import trails
from trailslate.trails import Pt, douglas_peucker, read_any, to_gpx

GPX_NS = "{http://www.topografix.com/GPX/1/1}"


def write(tmp_path, name, data):
    p = tmp_path / name
    p.write_bytes(data if isinstance(data, bytes) else data.encode())
    return p


def check_clean_gpx(text):
    root = ET.fromstring(text)
    assert root.tag == GPX_NS + "gpx" and root.get("version") == "1.1"
    order = [c.tag.replace(GPX_NS, "") for c in root]
    rank = {"metadata": 0, "wpt": 1, "rte": 2, "trk": 3}
    assert all(t in rank for t in order), order
    assert [rank[t] for t in order] == sorted(rank[t] for t in order)  # schema order
    assert "extensions" not in text
    return root


MESSY_GPX = ("﻿  <?xml version='1.0'?>\n"
             '<gpx version="1.0" creator="Some App & Co" xmlns="http://www.topografix.com/GPX/1/0" '
             'xmlns:gpxtpx="http://www.garmin.com/xmlschemas/TrackPointExtension/v1">'
             "<name>Morning hike</name>"
             '<wpt lat="21.06" lon="105.36"><ele>1226</ele><name>Tan Vien & temple</name></wpt>'
             '<wpt lat="0" lon="0"><name>null island junk</name></wpt>'
             "<trk><trkseg>"
             '<trkpt lat="21.0600" lon="105.3600"><ele>1200</ele><time>2026-11-01T01:00:00Z</time>'
             "<extensions><gpxtpx:TrackPointExtension><gpxtpx:hr>120</gpxtpx:hr></gpxtpx:TrackPointExtension>"
             "</extensions></trkpt>"
             '<trkpt lat="21.0600" lon="105.3600"/>'
             '<trkpt lat="21.0610" lon="105.3610"><ele>1210</ele></trkpt>'
             '<trkpt lat="bad" lon="105.3620"/>'
             '<trkpt lat="21.0620" lon="105.3620"/>'
             "</trkseg></trk>"
             '<rte><name>R</name><rtept lat="21.05" lon="105.35"/><rtept lat="21.04" lon="105.34"/></rte>'
             "</gpx>\n\x00garbage after the end")


def test_messy_gpx(tmp_path):
    ts = read_any(write(tmp_path, "messy.gpx", MESSY_GPX))
    assert ts.name == "Morning hike"
    assert [w.name for w in ts.waypoints] == ["Tan Vien & temple"]
    assert ts.waypoints[0].ele == 1226
    assert len(ts.tracks) == 1 and ts.tracks[0].name == "Morning hike"
    assert len(ts.tracks[0].segments[0]) == 4  # bad lat dropped
    assert ts.tracks[0].segments[0][0].time == datetime(2026, 11, 1, 1, tzinfo=timezone.utc)
    trails.dedupe_consecutive(ts)
    assert len(ts.tracks[0].segments[0]) == 3
    root = check_clean_gpx(to_gpx(ts))
    assert root.find(f"{GPX_NS}wpt/{GPX_NS}name").text == "Tan Vien & temple"
    assert len(root.findall(f".//{GPX_NS}trkpt")) == 3
    assert len(root.findall(f".//{GPX_NS}rtept")) == 2


KML = """<?xml version="1.0" encoding="UTF-8"?>
<kml xmlns="http://www.opengis.net/kml/2.2" xmlns:gx="http://www.google.com/kml/ext/2.2">
<Document><name>Ba Vi day</name>
 <Folder><name>f</name>
  <Placemark><name>Summit</name><description>top</description><Point><coordinates>105.3673,21.0580,1296</coordinates></Point></Placemark>
  <Placemark><name>Up</name><LineString><coordinates>
    105.36,21.06,1200 105.361,21.061,1210
    105.362,21.062,1220
  </coordinates></LineString></Placemark>
  <Placemark><name>Multi</name><MultiGeometry>
    <LineString><coordinates>105.30,21.00 105.31,21.01</coordinates></LineString>
    <LineString><coordinates>105.32,21.02 105.33,21.03</coordinates></LineString>
  </MultiGeometry></Placemark>
  <Placemark><name>Recorded</name><gx:Track>
    <when>2026-11-01T01:00:00Z</when><when>2026-11-01T01:01:00Z</when>
    <gx:coord>105.36 21.06 1200</gx:coord><gx:coord>105.37 21.07 1250</gx:coord>
  </gx:Track></Placemark>
 </Folder>
</Document></kml>"""


def test_kml(tmp_path):
    ts = read_any(write(tmp_path, "a.kml", KML))
    assert ts.name == "Ba Vi day"
    assert [(w.name, w.ele) for w in ts.waypoints] == [("Summit", 1296)]
    names = {t.name: t for t in ts.tracks}
    assert set(names) == {"Up", "Multi", "Recorded"}
    assert len(names["Up"].segments[0]) == 3
    assert len(names["Multi"].segments) == 2
    rec = names["Recorded"].segments[0]
    assert rec[1].lat == 21.07 and rec[1].time.minute == 1
    check_clean_gpx(to_gpx(ts))


def test_kmz(tmp_path):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("doc.kml", KML)
        z.writestr("files/icon.png", b"\x89PNG")
    ts = read_any(write(tmp_path, "a.kmz", buf.getvalue()))
    assert len(ts.tracks) == 3 and len(ts.waypoints) == 1


def test_geojson(tmp_path):
    gj = {"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": {"name": "Camp"}, "geometry": {"type": "Point", "coordinates": [105.3, 21.0, 300]}},
        {"type": "Feature", "properties": {"title": "Loop", "coordTimes": ["2026-11-01T01:00:00Z", "2026-11-01T01:05:00Z"]},
         "geometry": {"type": "LineString", "coordinates": [[105.3, 21.0], [105.31, 21.01]]}},
        {"type": "Feature", "properties": {}, "geometry": {"type": "MultiLineString",
                                                           "coordinates": [[[105.3, 21.0], [105.4, 21.1]], [[105.5, 21.2], [105.6, 21.3]]]}},
        {"type": "Feature", "properties": {"name": "Area"}, "geometry": {"type": "Polygon",
                                                                        "coordinates": [[[105, 21], [105.1, 21], [105.1, 21.1], [105, 21]]]}},
        {"type": "Feature", "properties": {"name": "nothing"}, "geometry": None},
    ]}
    ts = read_any(write(tmp_path, "a.geojson", json.dumps(gj)))
    assert [w.name for w in ts.waypoints] == ["Camp"]
    assert ts.tracks[0].name == "Loop"
    assert ts.tracks[0].segments[0][1].time.minute == 5
    assert len(ts.tracks[1].segments) == 2
    assert len(ts.tracks) == 3
    check_clean_gpx(to_gpx(ts))


TCX = """<?xml version="1.0" encoding="UTF-8"?>
<TrainingCenterDatabase xmlns="http://www.garmin.com/xmlschemas/TrainingCenterDatabase/v2">
<Activities><Activity Sport="Hiking"><Id>2026-11-01T01:00:00Z</Id>
 <Lap StartTime="2026-11-01T01:00:00Z"><Track>
  <Trackpoint><Time>2026-11-01T01:00:00Z</Time><Position><LatitudeDegrees>21.06</LatitudeDegrees><LongitudeDegrees>105.36</LongitudeDegrees></Position><AltitudeMeters>1200.5</AltitudeMeters></Trackpoint>
  <Trackpoint><Time>2026-11-01T01:00:05Z</Time><HeartRateBpm><Value>100</Value></HeartRateBpm></Trackpoint>
  <Trackpoint><Time>2026-11-01T01:00:10Z</Time><Position><LatitudeDegrees>21.061</LatitudeDegrees><LongitudeDegrees>105.361</LongitudeDegrees></Position></Trackpoint>
 </Track></Lap>
</Activity></Activities>
<Courses><Course><Name>Summit course</Name><Track>
  <Trackpoint><Position><LatitudeDegrees>21.0</LatitudeDegrees><LongitudeDegrees>105.0</LongitudeDegrees></Position></Trackpoint>
  <Trackpoint><Position><LatitudeDegrees>21.1</LatitudeDegrees><LongitudeDegrees>105.1</LongitudeDegrees></Position></Trackpoint>
 </Track>
 <CoursePoint><Name>Water</Name><Position><LatitudeDegrees>21.05</LatitudeDegrees><LongitudeDegrees>105.05</LongitudeDegrees></Position><PointType>Water</PointType></CoursePoint>
</Course></Courses>
</TrainingCenterDatabase>"""


def test_tcx(tmp_path):
    ts = read_any(write(tmp_path, "a.tcx", TCX))
    assert len(ts.tracks) == 2
    act = ts.tracks[0].segments[0]
    assert len(act) == 2 and act[0].ele == 1200.5 and act[1].time.second == 10
    assert ts.tracks[1].name == "Summit course"
    assert [w.name for w in ts.waypoints] == ["Water"]
    check_clean_gpx(to_gpx(ts))


# ---- minimal FIT encoder (fitparse can only read)

_CRC = [0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
        0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400]


def fit_crc(data, crc=0):
    for b in data:
        t = _CRC[crc & 0xF]
        crc = ((crc >> 4) & 0x0FFF) ^ t ^ _CRC[b & 0xF]
        t = _CRC[crc & 0xF]
        crc = ((crc >> 4) & 0x0FFF) ^ t ^ _CRC[(b >> 4) & 0xF]
    return crc


def make_fit(points):
    """points: list of (lat, lon, ele_m, unix_time)."""
    body = bytearray()
    # file_id definition (local 0, global 0): type(enum)
    body += bytes([0x40, 0, 0]) + struct.pack("<H", 0) + bytes([1, 0, 1, 0x00])
    body += bytes([0x00, 4])  # file_id data: type = activity
    # record definition (local 1, global 20): lat, lon (sint32), altitude (uint16, scale 5 offset 500), timestamp
    body += bytes([0x41, 0, 0]) + struct.pack("<H", 20) + bytes([4, 0, 4, 0x85, 1, 4, 0x85, 2, 2, 0x84, 253, 4, 0x86])
    k = 2 ** 31 / 180.0
    for lat, lon, ele, t in points:
        body += bytes([0x01]) + struct.pack("<iiHI", round(lat * k), round(lon * k), round((ele + 500) * 5),
                                            t - 631065600)
    hdr = struct.pack("<BBHI4s", 14, 0x10, 2093, len(body), b".FIT")
    hdr += struct.pack("<H", fit_crc(hdr))
    data = hdr + body
    return data + struct.pack("<H", fit_crc(data))


def test_fit(tmp_path):
    t0 = int(datetime(2026, 11, 1, 1, tzinfo=timezone.utc).timestamp())
    pts = [(21.06 + i * 0.001, 105.36 + i * 0.001, 1200 + i, t0 + i * 10) for i in range(5)]
    ts = read_any(write(tmp_path, "ride.fit", make_fit(pts)))
    assert len(ts.tracks) == 1
    seg = ts.tracks[0].segments[0]
    assert len(seg) == 5
    assert abs(seg[2].lat - 21.062) < 1e-6 and abs(seg[2].lon - 105.362) < 1e-6
    assert abs(seg[4].ele - 1204) < 0.3
    assert seg[0].time == datetime(2026, 11, 1, 1, tzinfo=timezone.utc)
    check_clean_gpx(to_gpx(ts))


def test_sniff_unknown_extension(tmp_path):
    ts = read_any(write(tmp_path, "export.xml", KML))
    assert len(ts.tracks) == 3


def test_douglas_peucker():
    line = [Pt(21.0 + i * 0.0001, 105.0 + (0.000005 if i % 2 else 0)) for i in range(101)]  # +-0.5 m zigzag
    assert len(douglas_peucker(line, 2.0)) == 2
    corner = [Pt(21.0, 105.0), Pt(21.001, 105.0), Pt(21.002, 105.0), Pt(21.002, 105.001), Pt(21.002, 105.002)]
    out = douglas_peucker(corner, 1.0)
    assert [(p.lat, p.lon) for p in out] == [(21.0, 105.0), (21.002, 105.0), (21.002, 105.002)]
    assert douglas_peucker(corner, 0) == corner


def test_writer_roundtrip_and_options(tmp_path):
    ts = read_any(write(tmp_path, "messy.gpx", MESSY_GPX))
    full = to_gpx(ts)
    back = read_any(write(tmp_path, "back.gpx", full))
    assert back.point_count() == ts.point_count()
    assert back.tracks[0].segments[0][0].time == ts.tracks[0].segments[0][0].time
    slim = to_gpx(ts, keep_time=False, keep_ele=False, precision=5)
    assert "<time>" not in slim and "<ele>" not in slim and len(slim) < len(full)


def test_cli_convert(tmp_path):
    import convert_trails
    src = write(tmp_path, "a.kml", KML)
    out = tmp_path / "out.gpx"
    assert convert_trails.main([str(src), "--simplify", "5", "-o", str(out)]) == 0
    check_clean_gpx(out.read_text())


def test_suggest_ranges():
    import make_pack
    fits = make_pack.suggest_ranges({12: 100, 13: 300, 14: 900, 15: 3000}, 1500)
    assert fits[0] == (12, 14, 1300)
    assert all(t <= 1500 for _, _, t in fits)
