#!/usr/bin/env python3
"""Trail slate: printed holder for the two sealed 4-wire USB-C sockets in the right wall.

Run (from this folder): python usbc_insert.py (needs build123d)
Writes usbc_bezel.stl, usbc_clip.stl and usbc_insert_assembly.stl (check only, do not print).
Print one of each, flat as exported, no supports.

The opening as built is ONE hole for both sockets (the 10.5 mm piece of wall between the two
drawn notches is not there): 49.5 along the wall as drawn (two 19.5 notches, centres 30 apart),
6.0 tall (P3 + P4), 8.0 deep (the wall). Measure the real one; kerf and sheet thickness move it.
Socket (measured): flange 19.0 wide x 5.55 thick x 3.5, ear holes 2.2 from
each end, mouth 3.0 proud of the flange, body behind the flange 10.8 wide x 5.5 thick x 9.0 long.

Two printed parts, stacked from the outside face of the wall inward:
  bezel: one flat plate across the whole opening, flush with the wall face, both mouths flush in it
  (the sockets' own flanges)
  clip:  centre block that fills the opening between the two flanges and widens between the two
         socket bodies; an arm outside each body; an ear at each end on the inside face of the
         wall (stops it pulling out); a low bar behind each body that the four wires pass over.
Four M2 x 12 (or 16) screws go in from the outside through bezel and flange ears and cut their
own thread in the clip, plus one in the centre. Bed everything in neutral silicone.

Frame: x along the wall (0 = middle of the opening), y into the case (0 = outside face of the
wall), z through the stack.
"""
import os
from build123d import *

# ---- opening, as drawn
PITCH = 30.0                       # socket centre to socket centre
OPEN_W, OPEN_H, WALL = PITCH + 19.5, 6.0, 8.0
FIT_W, FIT_H = 0.3, 0.2            # total clearance of the printed parts in the opening

CLIP_LESS = 0.5                    # clip only: thinner than the bezel through the stack. The 5.8 mm clip was
                                   # too tall on the first build and had to be thinned by hand (2026-12-15)

# ---- socket
FLANGE_W, FLANGE_T, NOSE = 19.0, 3.5, 3.0
HOLE_INSET = 2.2                   # ear hole centre from the flange end
BODY_W, BODY_L = 10.8, 9.0
MOUTH_W, MOUTH_H = 9.6, 3.9        # opening for the metal mouth (stadium shape)

# ---- screws: M2 from the black button-head kit
SCREW_CLEAR, SCREW_TAP = 2.3, 1.7
HEAD_D, HEAD_SINK = 4.0, 1.2       # counterbore so the heads sit about flush

# ---- clip
BODY_FIT = 0.5                     # total clearance around a socket body
FLANGE_FIT = 0.4                   # total clearance between the two flanges and the centre block
EAR, EAR_T = 3.0, 2.0              # how far each ear overlaps the wall, and its thickness
BAR_H, BAR_T = 1.8, 2.0            # low bar behind each body, wires pass over it
WIRE_GAP = 0.6                     # space between the back of a body and its bar

PW, PH = OPEN_W - FIT_W, OPEN_H - FIT_H
CH = PH - CLIP_LESS                # clip height through the stack
SOCK_X = (-PITCH / 2, PITCH / 2)
HOLES_X = [sx + s * (FLANGE_W / 2 - HOLE_INSET) for sx in SOCK_X for s in (-1, 1)]
Y_FL = NOSE + FLANGE_T             # back of the flanges
CLIP_END = Y_FL + BODY_L + WIRE_GAP + BAR_T


def ycyl(d, y0, y1, x):
    return Pos(x, (y0 + y1) / 2, 0) * Rot(90, 0, 0) * Cylinder(d / 2, y1 - y0)


def ybox(x0, x1, y0, y1, z0=-PH / 2, z1=PH / 2):
    return Pos((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2) * Box(x1 - x0, y1 - y0, z1 - z0)


def bezel():
    p = ybox(-PW / 2, PW / 2, 0, NOSE)
    for sx in SOCK_X:
        p -= ybox(sx - (MOUTH_W - MOUTH_H) / 2, sx + (MOUTH_W - MOUTH_H) / 2, 0, NOSE, -MOUTH_H / 2, MOUTH_H / 2)
        for s in (-1, 1):
            p -= ycyl(MOUTH_H, 0, NOSE, sx + s * (MOUTH_W - MOUTH_H) / 2)
    for x in HOLES_X + [0.0]:
        p -= ycyl(SCREW_CLEAR, 0, NOSE, x)
        p -= ycyl(HEAD_D, 0, HEAD_SINK, x)
    return p


def clip():
    def cbox(x0, x1, y0, y1, z0=-CH / 2, z1=CH / 2):
        return ybox(x0, x1, y0, y1, z0, z1)
    assert WALL - Y_FL > 0.5
    gap_fl = PITCH - FLANGE_W - FLANGE_FIT            # between the two flanges
    gap_body = PITCH - BODY_W - BODY_FIT              # between the two bodies
    c = cbox(-gap_fl / 2, gap_fl / 2, NOSE, Y_FL)     # centre block, front part (touches the bezel)
    c += cbox(-gap_body / 2, gap_body / 2, Y_FL, CLIP_END)
    for s in (-1, 1):
        inner = s * (PITCH / 2 + BODY_W / 2 + BODY_FIT / 2)
        c += cbox(*sorted((inner, s * PW / 2)), Y_FL, CLIP_END)                           # outer arm
        c += cbox(*sorted((s * PW / 2, s * (PW / 2 + EAR))), WALL, WALL + EAR_T)          # ear
        c += cbox(*sorted((s * gap_body / 2, inner)), CLIP_END - BAR_T, CLIP_END, -CH / 2, -CH / 2 + BAR_H)  # bar
    for x in HOLES_X:
        c -= ycyl(SCREW_TAP, Y_FL, CLIP_END, x)
    c -= ycyl(SCREW_TAP, NOSE, CLIP_END, 0.0)
    return c


def sockets():
    out = []
    for sx in SOCK_X:
        out += [ybox(sx - FLANGE_W / 2, sx + FLANGE_W / 2, NOSE, Y_FL, -2.775, 2.775),
                ybox(sx - BODY_W / 2, sx + BODY_W / 2, Y_FL, Y_FL + BODY_L, -2.75, 2.75),
                ybox(sx - 4.2, sx + 4.2, 0, NOSE, -1.5, 1.5)]
    return out


if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    b, c, s = bezel(), clip(), sockets()
    for name, part in (("usbc_bezel", Rot(90, 0, 0) * b), ("usbc_clip", c), ("usbc_insert_assembly", Compound([b, c] + s))):
        export_stl(part, os.path.join(here, name + ".stl"))
        bb = part.bounding_box()
        print(f"{name}: {bb.size.X:.2f} x {bb.size.Y:.2f} x {bb.size.Z:.2f} mm")
    print("overlaps (should be 0): clip/sockets", round(sum((c & q).volume for q in s), 3),
          " bezel/sockets", round(sum((b & q).volume for q in s), 3), " bezel/clip", round((b & c).volume, 3))
    print(f"opening {OPEN_W} x {OPEN_H} x {WALL}; bezel {PW:.1f} x {PH:.1f}, clip {CH:.1f} tall; clip reaches {CLIP_END - WALL:.1f} into the case; "
          f"outer arm {PW / 2 - (PITCH / 2 + BODY_W / 2 + BODY_FIT / 2):.2f} wide, centre block {PITCH - FLANGE_W - FLANGE_FIT:.1f} then {PITCH - BODY_W - BODY_FIT:.1f}")
