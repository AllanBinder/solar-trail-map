#!/usr/bin/env python3
"""Trail slate acrylic case, draft 2 (welded six-plate stack), laser SVG generator.

Run: python3 gen_case.py  ->  trail_slate_3mm.svg (P1 to P5) and trail_slate_2mm.svg (P6).
mm units. Red hairline = cut. Blue hairline = score (vector engrave, low power; the laser at
work cannot raster). Green hairline = optional cut (USB-C socket notches, unmeasured part).
Notes: docs/solar-ereader-design-2026-09-28.md (2026-11-26 entries); 3D check:
docs/trail-slate/trail-slate-welded-stack-3d.html.

Frame: x right, y up, origin at the plate centre, FRONT view. P6 is drawn in BACK view
(mirrored) so its text reads correctly when scored on the outside face.

Stack, front to back: P1 front 3 mm (screwed on, buttons) / P2, P3, P4 wall plates 3 mm /
P5 floor 3 mm / P6 back 2 mm with the solar panels recessed flush. P2 to P6 are solvent-welded.
"""
import math, os

W, H, R = 188.0, 159.0, 4.0
WALL = 8.0
X0, X1, Y0, Y1 = -W / 2 + WALL, W / 2 - WALL, -H / 2 + WALL, H / 2 - WALL   # cavity
DTOP = H / 2 - 8.3            # display top edge (glass 170.2 x 111.2)
DBOT = DTOP - 111.2           # display bottom edge = top of the button cavity
BYC = (Y0 + DBOT) / 2         # button row centre line

# fasteners: M3 x 10 (or 12) button head from the front, M3 nut trapped in P3
SCREWS = [(-88.5, 75.5), (0, 75.5), (88.5, 75.5), (-88.5, -75.5), (-50, -75.5), (50, -75.5), (88.5, -75.5)]
HOLE_D = 3.2
NUT_AF = 5.45                 # drawn; M3 nut is 5.5 across flats, kerf opens the pocket slightly

# buttons: 12 mm hole, 13.5 mm face, nut 15.5 mm across corners
BTN_D = 12.0
BUTTONS = [(-76, BYC - 7, "LEFT"), (-64.5, BYC + 7, "UP"), (-53, BYC - 7, "DOWN"), (-41.5, BYC + 7, "RIGHT"),
           (64.5, BYC - 7, "B"), (76, BYC + 7, "A")]

# manager: port edge on the bottom inner wall, board 65.15 x 56.21
XR = 35.0
MX0, MY1 = XR - 65.15, Y0 + 56.21
HAT_WIN = (17.4, 31.5, 84.6, 64.0)            # floor window under the driver HAT (header left on)

# solar panels 45 x 57 x 2 (nominal, unmeasured): 4 x 2 grid, 1 mm gaps, in one window of P6
PX = 91.75
PTOP = H / 2 - 2.25
PBOT = PTOP - 115.5
PANEL_C = [((i - 1.5) * 46.0, PTOP - 0.25 - 28.5 - j * 58.0) for j in range(2) for i in range(4)]
SLOT_W, SLOT_L = 6.0, 53.0                    # floor slot under each panel's solder strip (wires + blobs)

# sealed USB-C sockets in the right wall, P3 + P4 (size from the listing: about 19 wide x 5.3 thick)
SOCKETS = [(-27.0, "POWER IN"), (3.0, "POWER OUT")]
SOCKET_W = 19.5


def arc(cx, cy, a0, a1, n=8):
    return [(cx + R * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + R * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def outline():
    return (arc(W / 2 - R, H / 2 - R, 0, 90) + arc(-W / 2 + R, H / 2 - R, 90, 180)
            + arc(-W / 2 + R, -H / 2 + R, 180, 270) + arc(W / 2 - R, -H / 2 + R, 270, 360))


def rect(x0, y0, x1, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


def circle(cx, cy, d, n=48):
    return [(cx + d / 2 * math.cos(2 * math.pi * i / n), cy + d / 2 * math.sin(2 * math.pi * i / n)) for i in range(n)]


def hexagon(cx, cy, af):
    r = af / math.sqrt(3)     # vertices on the x axis, flats top and bottom
    return [(cx + r * math.cos(math.radians(60 * i)), cy + r * math.sin(math.radians(60 * i))) for i in range(6)]


# single-stroke capitals on a 4 x 6 grid (scored as lines)
GLYPHS = {
    "A": [[(0, 0), (2, 6), (4, 0)], [(0.8, 2.4), (3.2, 2.4)]],
    "B": [[(0, 0), (0, 6), (2.8, 6), (3.6, 5.2), (3.6, 3.8), (2.8, 3), (0, 3)], [(2.8, 3), (4, 2.2), (4, 0.8), (3.2, 0), (0, 0)]],
    "D": [[(0, 0), (0, 6), (2.4, 6), (4, 4.4), (4, 1.6), (2.4, 0), (0, 0)]],
    "E": [[(4, 0), (0, 0), (0, 6), (4, 6)], [(0, 3), (3, 3)]],
    "I": [[(2, 0), (2, 6)], [(1, 0), (3, 0)], [(1, 6), (3, 6)]],
    "L": [[(0, 6), (0, 0), (4, 0)]],
    "N": [[(0, 0), (0, 6), (4, 0), (4, 6)]],
    "O": [[(1, 0), (0, 1), (0, 5), (1, 6), (3, 6), (4, 5), (4, 1), (3, 0), (1, 0)]],
    "P": [[(0, 0), (0, 6), (3, 6), (4, 5), (4, 4), (3, 3), (0, 3)]],
    "R": [[(0, 0), (0, 6), (3, 6), (4, 5), (4, 4), (3, 3), (0, 3)], [(2, 3), (4, 0)]],
    "S": [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 4), (1, 3), (3, 3), (4, 2), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "T": [[(0, 6), (4, 6)], [(2, 6), (2, 0)]],
    "U": [[(0, 6), (0, 1), (1, 0), (3, 0), (4, 1), (4, 6)]],
    "W": [[(0, 6), (1, 0), (2, 4), (3, 0), (4, 6)]],
    "/": [[(0, 0), (4, 6)]],
    "_": [[(0, -0.6), (4, -0.6)]],
    " ": [],
}
ADV = 5.4


def text(s, cx, cy, h, rot=0.0):
    """Stroke text centred on (cx, cy), cap height h, rotated rot degrees counter-clockwise."""
    k = h / 6.0
    width = (len(s) * ADV - (ADV - 4)) * k
    c, sn = math.cos(math.radians(rot)), math.sin(math.radians(rot))
    out = []
    for i, ch in enumerate(s):
        for stroke in GLYPHS[ch]:
            pts = []
            for gx, gy in stroke:
                lx, ly = (i * ADV + gx) * k - width / 2, gy * k - h / 2
                pts.append((cx + lx * c - ly * sn, cy + lx * sn + ly * c))
            out.append(pts)
    return out


def arrow(cx, cy, direction, s=4.0):
    a = {"UP": 90, "LEFT": 180, "DOWN": 270, "RIGHT": 0}[direction]
    pts = [(cx + s / 2 * math.cos(math.radians(a + t)), cy + s / 2 * math.sin(math.radians(a + t))) for t in (0, 130, 230)]
    return [pts + [pts[0]]]


def plate(name, cuts, scores=(), optional=(), mirror=False):
    return dict(name=name, cuts=[outline()] + list(cuts), scores=list(scores), optional=list(optional), mirror=mirror)


cavity = rect(X0, Y0, X1, Y1)
screw_holes = [circle(x, y, HOLE_D) for x, y in SCREWS]

# P1 front: button holes, screw holes, labels
p1_scores = []
for x, y, lab in BUTTONS:
    ly = BYC + 3.5 if y < BYC else BYC - 3.5        # labels sit in the gaps of the zigzag
    p1_scores += arrow(x, ly, lab) if lab in ("UP", "DOWN", "LEFT", "RIGHT") else text(lab, x, ly, 4.0)
for y, lab in SOCKETS:
    p1_scores += text(lab, W / 2 - WALL / 2, y, 3.0, rot=90)
P1 = plate("P1 front 3mm", [circle(x, y, BTN_D) for x, y, _ in BUTTONS] + screw_holes, p1_scores)

# P2 wall plate, display layer: two small tabs under the glass's bottom corners
tab = 3.0
p2_open = [(X0, Y0), (X1, Y0), (X1, DBOT - 0.3 - tab), (X1 - tab, DBOT - 0.3 - tab), (X1 - tab, DBOT - 0.3), (X1, DBOT - 0.3),
           (X1, Y1), (X0, Y1), (X0, DBOT - 0.3), (X0 + tab, DBOT - 0.3), (X0 + tab, DBOT - 0.3 - tab), (X0, DBOT - 0.3 - tab)]
P2 = plate("P2 wall 3mm (display layer)", [p2_open] + screw_holes)

# P3 wall plate with the trapped nuts; P4 wall plate. Socket notches in both (optional layer).
notches = []
for y, _ in SOCKETS:
    notches += [[(X1, y - SOCKET_W / 2), (W / 2, y - SOCKET_W / 2)], [(X1, y + SOCKET_W / 2), (W / 2, y + SOCKET_W / 2)]]
P3 = plate("P3 wall 3mm (nut pockets)", [cavity] + [hexagon(x, y, NUT_AF) for x, y in SCREWS], optional=notches)
P4 = plate("P4 wall 3mm", [cavity] + screw_holes, optional=notches)

# P5 floor: open across the button cavity and under the manager and the HAT; a slot under each panel
def slot_y(cy):
    return max(cy - SLOT_L / 2, PBOT + 2), min(cy + SLOT_L / 2, Y1 - 0.5)

hw = SLOT_W / 2
r2a, r2b = slot_y(PANEL_C[4][1])                    # lower row slot span
r1a, r1b = slot_y(PANEL_C[0][1])                    # upper row slot span
mwx0, mwx1, mwy = MX0 - 1.0, XR + 1.0, MY1 + 1.5
bezel = [(X0, Y0), (X1, Y0), (X1, DBOT), (mwx1, DBOT), (mwx1, mwy),
         (23 + hw, mwy), (23 + hw, r2b), (23 - hw, r2b), (23 - hw, mwy),
         (-23 + hw, mwy), (-23 + hw, r2b), (-23 - hw, r2b), (-23 - hw, mwy),
         (mwx0, mwy), (mwx0, DBOT), (X0, DBOT)]
hx0, hy0, hx1, hy1 = HAT_WIN
hatwin = [(hx0, hy0), (23 - hw, hy0), (23 - hw, r1a), (23 + hw, r1a), (23 + hw, hy0),
          (69 - hw, hy0), (69 - hw, r1a), (69 + hw, r1a), (69 + hw, hy0), (hx1, hy0), (hx1, hy1),
          (69 + hw, hy1), (69 + hw, r1b), (69 - hw, r1b), (69 - hw, hy1),
          (23 + hw, hy1), (23 + hw, r1b), (23 - hw, r1b), (23 - hw, hy1), (hx0, hy1)]
slots = [rect(x - hw, r1a, x + hw, r1b) for x in (-69, -23)] + [rect(x - hw, r2a, x + hw, r2b) for x in (-69, 69)]
P5 = plate("P5 floor 3mm", [bezel, hatwin] + slots)

# P6 back, 2 mm, drawn in back view: panel window, maker's mark on the solid bezel area
P6 = plate("P6 back 2mm (back view)", [rect(-PX, PBOT, PX, PTOP)],
           scores=text("ALLAN BINDER / _STITION", 57.0, -67.0, 2.5), mirror=True)

STYLE = {"cut": 'fill="none" stroke="#ff0000" stroke-width="0.1"',
         "score": 'fill="none" stroke="#0000ff" stroke-width="0.1"',
         "optional": 'fill="none" stroke="#00aa00" stroke-width="0.1"'}
MARGIN, GAP = 3.0, 4.0


def render(plates, cols, path):
    rows = (len(plates) + cols - 1) // cols
    SW, SH = 2 * MARGIN + cols * W + (cols - 1) * GAP, 2 * MARGIN + rows * H + (rows - 1) * GAP
    out = []
    for n, p in enumerate(plates):
        ox = MARGIN + (n % cols) * (W + GAP) + W / 2
        oy = MARGIN + (n // cols) * (H + GAP) + H / 2
        out.append(f'<g id="{p["name"].split()[0]}"><title>{p["name"]}</title>')

        def d(pts, close, geom):
            sx = -1 if (p["mirror"] and geom) else 1   # text is authored in the view it is read in
            return "M" + " L".join(f"{ox + sx * x:.3f},{oy - y:.3f}" for x, y in pts) + (" Z" if close else "")
        for pts in p["cuts"]:
            out.append(f'<path {STYLE["cut"]} d="{d(pts, True, True)}"/>')
        for pts in p["optional"]:
            out.append(f'<path {STYLE["optional"]} d="{d(pts, False, True)}"/>')
        for pts in p["scores"]:
            out.append(f'<path {STYLE["score"]} d="{d(pts, False, False)}"/>')
        out.append("</g>")
    svg = (f'<?xml version="1.0" encoding="UTF-8"?>\n<svg xmlns="http://www.w3.org/2000/svg" width="{SW:.2f}mm" '
           f'height="{SH:.2f}mm" viewBox="0 0 {SW:.3f} {SH:.3f}">\n' + "\n".join(out) + "\n</svg>\n")
    open(os.path.join(os.path.dirname(os.path.abspath(__file__)), path), "w").write(svg)
    print(path, f"{SW:.0f} x {SH:.0f} mm,", len(plates), "plates")


render([P1, P2, P3, P4, P5], 2, "trail_slate_3mm.svg")
render([P6], 1, "trail_slate_2mm.svg")
print(f"display bottom {DBOT:.2f}, button row {BYC:.2f}, manager window top {mwy:.2f}, panel window {PBOT:.2f}..{PTOP:.2f}")
print(f"slots upper {r1a:.1f}..{r1b:.1f}, lower {r2a:.1f}..{r2b:.1f}")
