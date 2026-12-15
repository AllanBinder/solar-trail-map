"""Trail file conversion: KML, KMZ, GeoJSON, TCX, FIT and messy GPX into clean GPX 1.1."""
import io
import json
import math
import re
import zipfile
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from xml.etree import ElementTree as ET
from xml.sax.saxutils import escape


@dataclass
class Pt:
    lat: float
    lon: float
    ele: float = None
    time: datetime = None


@dataclass
class Waypoint(Pt):
    name: str = ""
    desc: str = ""


@dataclass
class Track:
    name: str = ""
    segments: list = field(default_factory=list)  # list of list of Pt


@dataclass
class Route:
    name: str = ""
    points: list = field(default_factory=list)


@dataclass
class TrailSet:
    name: str = ""
    waypoints: list = field(default_factory=list)
    routes: list = field(default_factory=list)
    tracks: list = field(default_factory=list)

    def point_count(self):
        return (len(self.waypoints) + sum(len(r.points) for r in self.routes)
                + sum(len(s) for t in self.tracks for s in t.segments))

    def all_points(self):
        for w in self.waypoints:
            yield w
        for r in self.routes:
            yield from r.points
        for t in self.tracks:
            for s in t.segments:
                yield from s

    def bbox(self):
        pts = list(self.all_points())
        if not pts:
            return None
        return (min(p.lon for p in pts), min(p.lat for p in pts), max(p.lon for p in pts), max(p.lat for p in pts))

    def extend(self, other):
        self.waypoints += other.waypoints
        self.routes += other.routes
        self.tracks += other.tracks


# ---------------------------------------------------------------- helpers

def _local(tag):
    return tag.rsplit("}", 1)[-1] if isinstance(tag, str) else ""


def _children(el, name):
    return [c for c in el if _local(c.tag) == name]


def _child(el, name):
    for c in el:
        if _local(c.tag) == name:
            return c
    return None


def _text(el, name, default=""):
    c = _child(el, name)
    return (c.text or "").strip() if c is not None and c.text else default


def _iter(el, name):
    return (e for e in el.iter() if _local(e.tag) == name)


def _float(s):
    try:
        v = float(str(s).strip().replace(",", "."))
        return v if math.isfinite(v) else None
    except (TypeError, ValueError):
        return None


def _time(s):
    if not s:
        return None
    s = s.strip()
    try:
        if s.endswith("Z"):
            s = s[:-1] + "+00:00"
        t = datetime.fromisoformat(s)
        if t.tzinfo is None:
            t = t.replace(tzinfo=timezone.utc)
        return t.astimezone(timezone.utc)
    except ValueError:
        return None


def _valid(lat, lon):
    return lat is not None and lon is not None and -90 <= lat <= 90 and -180 <= lon <= 180 and not (
        lat == 0 and lon == 0)


_BAD_AMP = re.compile(rb"&(?!(?:[a-zA-Z]+|#\d+|#x[0-9a-fA-F]+);)")
_CTRL = re.compile(rb"[\x00-\x08\x0b\x0c\x0e-\x1f]")


def parse_xml(data):
    """Parse XML, repairing common breakage: BOM, leading junk, control chars, bare ampersands, trailing junk."""
    try:
        return ET.fromstring(data)
    except ET.ParseError:
        pass
    d = data.lstrip(b"\xef\xbb\xbf").lstrip()
    i = d.find(b"<")
    d = d[i:] if i > 0 else d
    d = _CTRL.sub(b"", d)
    d = _BAD_AMP.sub(b"&amp;", d)
    m = re.search(rb"</(?:\w+:)?(gpx|kml|TrainingCenterDatabase)\s*>", d)
    if m:
        d = d[:m.end()]
    return ET.fromstring(d)


# ---------------------------------------------------------------- readers

def read_gpx(data):
    root = parse_xml(data)
    ts = TrailSet(name=_text(_child(root, "metadata"), "name") if _child(root, "metadata") is not None
                  else _text(root, "name"))

    def pt(el, cls=Pt):
        lat, lon = _float(el.get("lat")), _float(el.get("lon"))
        if not _valid(lat, lon):
            return None
        p = cls(lat, lon, _float(_text(el, "ele")) if _child(el, "ele") is not None else None, _time(_text(el, "time")))
        return p

    for w in _children(root, "wpt"):
        p = pt(w, Waypoint)
        if p:
            p.name = _text(w, "name")
            p.desc = _text(w, "desc") or _text(w, "cmt")
            ts.waypoints.append(p)
    for r in _children(root, "rte"):
        pts = [p for p in (pt(e) for e in _children(r, "rtept")) if p]
        if pts:
            ts.routes.append(Route(_text(r, "name"), pts))
    for t in _children(root, "trk"):
        segs = []
        for s in _children(t, "trkseg"):
            pts = [p for p in (pt(e) for e in _children(s, "trkpt")) if p]
            if pts:
                segs.append(pts)
        if not segs:  # some broken exporters put trkpt directly under trk
            pts = [p for p in (pt(e) for e in _children(t, "trkpt")) if p]
            if pts:
                segs.append(pts)
        if segs:
            ts.tracks.append(Track(_text(t, "name"), segs))
    return ts


def _kml_coords(s):
    pts = []
    for tok in (s or "").split():
        parts = tok.split(",")
        if len(parts) >= 2:
            lon, lat = _float(parts[0]), _float(parts[1])
            ele = _float(parts[2]) if len(parts) > 2 else None
            if _valid(lat, lon):
                pts.append(Pt(lat, lon, ele))
    return pts


def read_kml(data):
    root = parse_xml(data)
    ts = TrailSet()
    doc = next(_iter(root, "Document"), None)
    if doc is not None:
        ts.name = _text(doc, "name")
    for pm in _iter(root, "Placemark"):
        name = _text(pm, "name")
        desc = _text(pm, "description")
        segs = []
        for geom in pm.iter():
            tag = _local(geom.tag)
            if tag == "Point":
                pts = _kml_coords(_text(geom, "coordinates"))
                if pts:
                    p = pts[0]
                    ts.waypoints.append(Waypoint(p.lat, p.lon, p.ele, None, name, desc))
            elif tag == "LineString":
                pts = _kml_coords(_text(geom, "coordinates"))
                if len(pts) >= 2:
                    segs.append(pts)
            elif tag == "LinearRing":
                pts = _kml_coords(_text(geom, "coordinates"))
                if len(pts) >= 2:
                    segs.append(pts)
            elif tag == "Track":  # gx:Track
                whens = [_time(e.text) for e in geom if _local(e.tag) == "when"]
                coords = [e.text for e in geom if _local(e.tag) == "coord"]
                pts = []
                for i, c in enumerate(coords):
                    parts = (c or "").split()
                    if len(parts) >= 2:
                        lon, lat = _float(parts[0]), _float(parts[1])
                        if _valid(lat, lon):
                            pts.append(Pt(lat, lon, _float(parts[2]) if len(parts) > 2 else None,
                                          whens[i] if i < len(whens) else None))
                if len(pts) >= 2:
                    segs.append(pts)
        if segs:
            ts.tracks.append(Track(name, segs))
    return ts


def read_kmz(data):
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        names = [n for n in z.namelist() if n.lower().endswith(".kml")]
        if not names:
            raise ValueError("KMZ contains no .kml file")
        names.sort(key=lambda n: (n.lower() != "doc.kml", n))
        ts = TrailSet()
        for n in names:
            ts.extend(read_kml(z.read(n)))
            if not ts.name:
                ts.name = read_kml(z.read(n)).name
        return ts


def read_geojson(data):
    obj = json.loads(data)
    ts = TrailSet(name=obj.get("name", "") if isinstance(obj, dict) else "")

    def mk(c):
        if len(c) >= 2 and _valid(_float(c[1]), _float(c[0])):
            return Pt(float(c[1]), float(c[0]), _float(c[2]) if len(c) > 2 else None)
        return None

    def line(cs):
        return [p for p in (mk(c) for c in cs) if p]

    def geom(g, props):
        if not g:
            return
        name = str(props.get("name") or props.get("title") or props.get("Name") or "")
        desc = str(props.get("description") or props.get("desc") or "")
        t = g.get("type")
        c = g.get("coordinates")
        if t == "Point":
            p = mk(c)
            if p:
                ts.waypoints.append(Waypoint(p.lat, p.lon, p.ele, None, name, desc))
        elif t == "MultiPoint":
            for cc in c:
                p = mk(cc)
                if p:
                    ts.waypoints.append(Waypoint(p.lat, p.lon, p.ele, None, name, desc))
        elif t == "LineString":
            seg = line(c)
            if len(seg) >= 2:
                times = props.get("coordTimes") or props.get("times")
                if isinstance(times, list) and len(times) == len(seg):
                    for p, tm in zip(seg, times):
                        p.time = _time(tm)
                ts.tracks.append(Track(name, [seg]))
        elif t == "MultiLineString":
            segs = [s for s in (line(l) for l in c) if len(s) >= 2]
            if segs:
                ts.tracks.append(Track(name, segs))
        elif t == "Polygon":
            segs = [s for s in (line(l) for l in c[:1]) if len(s) >= 2]
            if segs:
                ts.tracks.append(Track(name, segs))
        elif t == "MultiPolygon":
            segs = [s for s in (line(poly[0]) for poly in c if poly) if len(s) >= 2]
            if segs:
                ts.tracks.append(Track(name, segs))
        elif t == "GeometryCollection":
            for gg in g.get("geometries", []):
                geom(gg, props)

    def walk(o):
        if not isinstance(o, dict):
            return
        t = o.get("type")
        if t == "FeatureCollection":
            for f in o.get("features", []):
                walk(f)
        elif t == "Feature":
            geom(o.get("geometry"), o.get("properties") or {})
        else:
            geom(o, {})

    walk(obj)
    return ts


def read_tcx(data):
    root = parse_xml(data)
    ts = TrailSet()

    def tps(track_el):
        pts = []
        for tp in _children(track_el, "Trackpoint"):
            pos = _child(tp, "Position")
            if pos is None:
                continue
            lat, lon = _float(_text(pos, "LatitudeDegrees")), _float(_text(pos, "LongitudeDegrees"))
            if _valid(lat, lon):
                pts.append(Pt(lat, lon, _float(_text(tp, "AltitudeMeters")), _time(_text(tp, "Time"))))
        return pts

    for act in _iter(root, "Activity"):
        segs = [s for s in (tps(t) for lap in _children(act, "Lap") for t in _children(lap, "Track")) if s]
        if segs:
            ts.tracks.append(Track(_text(act, "Id") or act.get("Sport", "Activity"), segs))
    for course in _iter(root, "Course"):
        name = _text(course, "Name")
        segs = [s for s in (tps(t) for t in _children(course, "Track")) if s]
        if segs:
            ts.tracks.append(Track(name, segs))
        for cp in _children(course, "CoursePoint"):
            pos = _child(cp, "Position")
            if pos is None:
                continue
            lat, lon = _float(_text(pos, "LatitudeDegrees")), _float(_text(pos, "LongitudeDegrees"))
            if _valid(lat, lon):
                ts.waypoints.append(Waypoint(lat, lon, _float(_text(cp, "AltitudeMeters")), None,
                                             _text(cp, "Name"), _text(cp, "Notes")))
    return ts


def read_fit(data):
    try:
        from fitparse import FitFile
    except ImportError as e:
        raise RuntimeError("FIT support needs the fitparse package (pip install -r requirements.txt)") from e
    ff = FitFile(io.BytesIO(data))
    ts = TrailSet()
    k = 180.0 / 2 ** 31
    seg = []
    for msg in ff.get_messages(["record", "course_point", "course", "event"]):
        v = msg.get_values()
        if msg.name == "record":
            la, lo = v.get("position_lat"), v.get("position_long")
            if la is None or lo is None:
                continue
            lat, lon = la * k, lo * k
            if not _valid(lat, lon):
                continue
            ele = v.get("enhanced_altitude", v.get("altitude"))
            t = v.get("timestamp")
            if isinstance(t, datetime) and t.tzinfo is None:
                t = t.replace(tzinfo=timezone.utc)
            seg.append(Pt(lat, lon, float(ele) if ele is not None else None, t if isinstance(t, datetime) else None))
        elif msg.name == "course_point":
            la, lo = v.get("position_lat"), v.get("position_long")
            if la is not None and lo is not None and _valid(la * k, lo * k):
                ts.waypoints.append(Waypoint(la * k, lo * k, None, None, str(v.get("name") or v.get("type") or "")))
        elif msg.name == "course" and v.get("name"):
            ts.name = str(v["name"])
        elif msg.name == "event" and v.get("event") == "timer" and v.get("event_type") in ("stop_all", "stop"):
            if len(seg) >= 2:
                ts.tracks.append(Track(ts.name or "FIT track", [seg]))
            seg = []
    if len(seg) >= 2:
        ts.tracks.append(Track(ts.name or "FIT track", [seg]))
    # merge multiple FIT stop/start pieces into one track with several segments
    if len(ts.tracks) > 1:
        ts.tracks = [Track(ts.tracks[0].name, [s for t in ts.tracks for s in t.segments])]
    return ts


READERS = {".gpx": read_gpx, ".kml": read_kml, ".kmz": read_kmz, ".geojson": read_geojson, ".json": read_geojson,
           ".tcx": read_tcx, ".fit": read_fit}


def read_any(path):
    p = Path(path)
    ext = p.suffix.lower()
    data = p.read_bytes()
    if ext not in READERS:
        # sniff
        head = data[:400].lstrip(b"\xef\xbb\xbf").lstrip()
        if data[:2] == b"PK":
            ext = ".kmz"
        elif b"<gpx" in head:
            ext = ".gpx"
        elif b"<kml" in head:
            ext = ".kml"
        elif b"TrainingCenterDatabase" in head:
            ext = ".tcx"
        elif head[:1] in (b"{", b"["):
            ext = ".geojson"
        elif data[8:12] == b".FIT":
            ext = ".fit"
        else:
            raise ValueError(f"cannot tell the format of {p.name}")
    ts = READERS[ext](data)
    if not ts.name:
        ts.name = p.stem
    for i, t in enumerate(ts.tracks):
        if not t.name:
            t.name = ts.name if len(ts.tracks) == 1 else f"{ts.name} {i + 1}"
    for i, r in enumerate(ts.routes):
        if not r.name:
            r.name = f"{ts.name} route {i + 1}"
    for i, w in enumerate(ts.waypoints):
        if not w.name:
            w.name = f"WPT{i + 1:03d}"
    return ts


# ---------------------------------------------------------------- simplification

def douglas_peucker(points, tol_m):
    """Simplify a list of Pt keeping endpoints; tolerance in metres (perpendicular distance)."""
    n = len(points)
    if n < 3 or tol_m <= 0:
        return list(points)
    lat0 = math.radians(sum(p.lat for p in points) / n)
    kx = 111320.0 * math.cos(lat0)
    ky = 110540.0
    xy = [(p.lon * kx, p.lat * ky) for p in points]
    keep = [False] * n
    keep[0] = keep[-1] = True
    stack = [(0, n - 1)]
    tol2 = tol_m * tol_m
    while stack:
        a, b = stack.pop()
        if b <= a + 1:
            continue
        ax, ay = xy[a]
        bx, by = xy[b]
        dx, dy = bx - ax, by - ay
        L2 = dx * dx + dy * dy
        best, bi = -1.0, -1
        for i in range(a + 1, b):
            px, py = xy[i]
            if L2 == 0:
                d2 = (px - ax) ** 2 + (py - ay) ** 2
            else:
                t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / L2))
                d2 = (px - ax - t * dx) ** 2 + (py - ay - t * dy) ** 2
            if d2 > best:
                best, bi = d2, i
        if best > tol2:
            keep[bi] = True
            stack.append((a, bi))
            stack.append((bi, b))
    return [p for p, k in zip(points, keep) if k]


def simplify(ts, tol_m):
    for t in ts.tracks:
        t.segments = [douglas_peucker(s, tol_m) for s in t.segments]
    for r in ts.routes:
        r.points = douglas_peucker(r.points, tol_m)
    return ts


def dedupe_consecutive(ts):
    def dd(pts):
        out = []
        for p in pts:
            if not out or (round(p.lat, 6), round(p.lon, 6)) != (round(out[-1].lat, 6), round(out[-1].lon, 6)):
                out.append(p)
        return out
    for t in ts.tracks:
        t.segments = [s for s in (dd(s) for s in t.segments) if len(s) >= 2]
    ts.tracks = [t for t in ts.tracks if t.segments]
    for r in ts.routes:
        r.points = dd(r.points)
    return ts


# ---------------------------------------------------------------- writer

def to_gpx(ts, keep_time=True, keep_ele=True, precision=6):
    f = f"{{:.{precision}f}}"
    out = io.StringIO()
    w = out.write
    w('<?xml version="1.0" encoding="UTF-8"?>\n')
    w('<gpx version="1.1" creator="trail-slate-tools" xmlns="http://www.topografix.com/GPX/1/1">\n')
    if ts.name:
        w(f"<metadata><name>{escape(ts.name)}</name></metadata>\n")

    def body(p, indent):
        s = ""
        if keep_ele and p.ele is not None:
            s += f"<ele>{p.ele:.1f}</ele>"
        if keep_time and p.time is not None:
            s += f"<time>{p.time.astimezone(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')}</time>"
        return s

    for p in ts.waypoints:
        w(f'<wpt lat="{f.format(p.lat)}" lon="{f.format(p.lon)}">{body(p, 1)}<name>{escape(p.name)}</name>')
        if p.desc:
            w(f"<desc>{escape(p.desc)}</desc>")
        w("</wpt>\n")
    for r in ts.routes:
        w(f"<rte><name>{escape(r.name)}</name>\n")
        for p in r.points:
            w(f'<rtept lat="{f.format(p.lat)}" lon="{f.format(p.lon)}">{body(p, 2)}</rtept>\n')
        w("</rte>\n")
    for t in ts.tracks:
        w(f"<trk><name>{escape(t.name)}</name>\n")
        for s in t.segments:
            w("<trkseg>\n")
            for p in s:
                w(f'<trkpt lat="{f.format(p.lat)}" lon="{f.format(p.lon)}">{body(p, 3)}</trkpt>\n')
            w("</trkseg>\n")
        w("</trk>\n")
    w("</gpx>\n")
    return out.getvalue()
