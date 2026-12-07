#!/usr/bin/env python3
"""Parametric wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down.

Three parts, all in the "unit frame" (millimetres):
  u  to the right, seen from the front
  v  up
  w  out of the wall, toward the viewer; w = 0 is the PCB's back surface

The board sits at u 0..97, v 0..164 (the board's own frame is in board_7b.json). Parts:
  bezel       front face with a thin lip over the glass, walls around the board; printed face down
  back_cover  seats on the four board standoffs, snaps into the bezel; printed outer face down
  plate       screwed to the flush box; four pegs hang the unit through keyholes in the back cover

Cover↔bezel join (no shell screws): default `--join snap` is a Bayer-style cantilever with a
real undercut (steep return → holds firmly; release by prying the cover from the back — no
front bezel slits). Board stays screwed to the back cover; the bezel only snaps on.
`--join tongues` keeps the first-print edge wedges for comparison. Rabbet / thick-hook
experiments did not work out; see archive/.

Run `python case.py --help`. `python case.py --check` also tests every part against the board
(keep-out boxes from the STEP model) and against the speaker and the USB-C plug.
"""

import argparse
import json
import math
import sys
from pathlib import Path

import cadquery as cq

# Cover prints outer-face down: every snap ramp must stay ≥ this angle from the build plate
# (no supports). 40° is the printer tolerance you set.
SNAP_OVERHANG_DEG = 40.0

HERE = Path(__file__).resolve().parent

# ---------------------------------------------------------------------------------------------
# Parameters. Everything the case depends on is here; nothing below hard-codes a size.
# ---------------------------------------------------------------------------------------------

BOARD_U, BOARD_V = 97.0, 164.0  # PCB size in the unit frame (short side, long side)

# Rectangular enclosed speakers: name -> (length along u, width along v). All at most 6 mm thick.
SPEAKERS = {"3525": (35.0, 25.0), "3020": (30.0, 20.0)}

P = dict(
    # Glass lens outline in the unit frame, from the STEP model (back view y -> u = 97 - y, x -> v = 164 - x).
    glass_u=(-0.585, 98.585),
    glass_v=(-0.14, 164.14),
    glass_front_w=8.8,
    # Active (pixel) area in the unit frame. The glass has uneven black borders (portrait, USB down):
    # about 4.0 left, 8.7 right, 3.1 bottom, 6.6 top.
    active_u=(3.43, 89.86),
    active_v=(2.92, 157.5),
    # Bezel.
    clearance=0.3,  # cavity wall to glass
    wall=2.4,
    # Front window vs the uneven glass border:
    #   symmetric (default) — equal white rim; board shifts so the pixels sit in the opening
    #   asymmetric — window on the active area without shifting the board (uneven white rim; kept as a variant)
    front="symmetric",
    # How much black glass stays visible around the pixels (even). 0 = lip to the active edge.
    # Keep a little for the ±0.2 mm active-area tolerance on the panel.
    active_reveal=0.4,
    lip_t=1.2,
    lip_gap=0.2,  # lip underside to glass front
    outer_radius=4.5,
    front_fillet=0.8,
    # Room below the PCB for the flat USB-C plug. Placeholder: measure the real plug.
    bottom_extra=8.0,
    # Back cover.
    cover_t=2.4,
    cover_inner_w=-9.0,  # inner face of the cover, 3 mm behind the standoff tops (6.0 mm) and 2.5 behind the tallest part
    cover_clear=0.2,  # cover edge to bezel cavity
    pad_d=8.0,
    standoff_top_w=-6.0,
    screw_hole_d=2.8,  # M2.5 clearance
    screw_csk_d=5.4,  # countersunk M2.5 (DIN 7991) head 5.0 mm
    # Cover↔bezel join. Default: Bayer cantilever adapted for FDM (no supports).
    # Lead ≈ 30° insert (face ~60° to bed); return as steep as SNAP_OVERHANG_DEG allows
    # (harder to open than to close). Open from the back with a plastic pry tool — no
    # front bezel slits (they cut the grill and look like vents).
    # "tongues" = first-print edge wedges (legacy). Board stays screwed to the cover either way.
    # Snap sites stay clear of keyhole bands (v ≈ 53–67 and 125–139): low / mid / high on
    # long sides, two each on short sides for even rim pull.
    join="snap",
    snaps=[
        ("L", 38.0), ("L", 95.0), ("L", 148.0),
        ("R", 38.0), ("R", 95.0), ("R", 148.0),
        ("B", 35.0), ("B", 70.0),
        ("T", 40.0), ("T", 75.0),
    ],
    snap_w=8.0,  # finger width along the edge (≥5 mm per Bayer/Hubs)
    snap_len=12.0,  # root (inward) to tip at the cover edge
    snap_slit=1.0,
    snap_hook=1.0,  # undercut depth into the bezel wall (shell OD unchanged)
    # w-rises derived for printable faces; see snap_ramp_heights().
    snap_seat=0.7,  # flat tip that sits on the bezel ledge
    snap_w0=0.3,
    snap_clear=0.25,  # FDM clearance around the hook in the seat
    snap_pry=False,  # no front slits; release by prying the cover back edge
    # Legacy tongues (first print that assembled).
    tongues=[
        ("L", 35.0), ("L", 80.0), ("L", 125.0),
        ("R", 35.0), ("R", 80.0), ("R", 125.0),
        ("B", 35.0), ("B", 70.0),
        ("T", 50.0), ("T", 85.0),
    ],
    tongue_len=14.0,
    tongue_w=2.0,
    slit=1.0,
    bump=0.7,
    bump_flat=0.2,
    bump_w0=0.3,
    # Plate and pegs. Peg positions are where the pegs sit when the unit hangs.
    plate_gap=1.0,  # cover back face to plate front face; the unit stands plate_t + plate_gap off the wall
    plate_t=2.5,
    pegs=[(25.0, 75.0), (72.0, 75.0), (25.0, 145.0), (72.0, 145.0)],
    peg_d=4.0,
    peg_head_d=7.0,
    peg_head_h=2.0,  # 1.5 mm cone (45 degrees, prints without support) + 0.5 mm cylinder
    keyhole_travel=6.0,
    keyhole_hole_d=8.0,
    keyhole_slot_w=4.6,
    plate_u=(11.0, 86.0),  # None: the smallest plate around the pegs, holes and openings
    plate_v=(61.0, 159.0),
    plate_radius=6.0,
    # Flush boxes (centre u, centre v). The two screw ears of a box are 60 mm apart on a line along
    # box_axis ("v": ears above and below, "u": ears left and right); wall plugs go on the other line.
    boxes=[(48.5, 110.0)],
    box_axis="v",
    wall_plugs=True,
    box_screw_pitch=60.0,
    box_hole_d=3.8,  # M3.5 box screws
    box_csk_d=7.0,
    plug_hole_d=5.0,  # wall plugs for masonry, 6 mm, screws about 4.5 mm
    plug_csk_d=9.0,
    plate_opening_d=34.0,  # over the box mouth: the PSU, wiring and the cable
    # Speaker: flat rectangular, membrane on the top face, which faces the back cover. The sound
    # goes through the air gap above the membrane (cover_inner_w - speaker top) to the bottom slots.
    speaker="3525",
    speaker_thickness=6.0,
    speaker_centre=(54.5, 41.5),  # centre of the bare PCB area, u 26..83, v 22..61
    speaker_clear=0.4,
    speaker_clip_len=7.0,
    speaker_clip_t=1.2,
    speaker_clip_bottom_w=-1.0,  # clips stop 1 mm above the PCB
    # Vents / speaker outlet in the bottom wall.
    vent_n=12,  # centred on the speaker (u), so the sound has the shortest way out
    vent_pitch=3.6,
    vent_w=1.4,
    vent_w_range=(-8.0, -1.0),
    # Microphone pinholes in the right wall (u max side).
    mic_v=(14.0, 150.0),
    mic_hole_d=1.2,
    mic_hole_w=-0.5,
    # Cable window in the back cover over the box. (centre u, centre v, size u, size v)
    cable_window=(48.5, 100.0, 16.0, 6.0),
    # USB-C plug on "USB TO UART", for the clearance check only: centre u, size u, v range, w range.
    plug_u=83.4,
    plug_size_u=12.0,
    plug_v=(-8.0, 0.0),  # beyond the PCB edge; the part inside the receptacle belongs to the board
    plug_w=(-4.2, 1.8),
)


def _shift_pair(pair, du, dv=None):
    """Shift a (lo, hi) span. One delta shifts both ends; pass dv to shift a point (u, v)."""
    if dv is None:
        return (pair[0] + du, pair[1] + du)
    return (pair[0] + du, pair[1] + dv)


def place_board(p, du, dv):
    """Copy of p with every board-fixed u/v moved by (du, dv). Pegs and flush boxes stay."""
    p = dict(p)
    if du == 0.0 and dv == 0.0:
        return p
    p["glass_u"] = _shift_pair(p["glass_u"], du)
    p["glass_v"] = _shift_pair(p["glass_v"], dv)
    p["active_u"] = _shift_pair(p["active_u"], du)
    p["active_v"] = _shift_pair(p["active_v"], dv)
    p["speaker_centre"] = _shift_pair(p["speaker_centre"], du, dv)
    p["mic_v"] = tuple(v + dv for v in p["mic_v"])
    p["plug_u"] = p["plug_u"] + du
    p["plug_v"] = _shift_pair(p["plug_v"], dv)
    p["tongues"] = [
        (side, pos + (dv if side in ("L", "R") else du)) for side, pos in p["tongues"]
    ]
    p["snaps"] = [
        (side, pos + (dv if side in ("L", "R") else du)) for side, pos in p["snaps"]
    ]
    return p


def join_sites(p):
    """Active cover↔bezel catch sites for the selected join."""
    return p["snaps"] if p.get("join") == "snap" else p["tongues"]


def derived(p):
    """Values computed from P.

    front=symmetric: equal white rim; board shifts so the pixels sit in the opening. The outer
    shell grows just enough (evenly) that every side keeps at least `wall` mm of solid — symmetry
    must not thin a wall to paper.
    front=asymmetric: window on the active area, board unshifted (uneven white rim).
    """
    c, wall, extra = p["clearance"], p["wall"], p["bottom_extra"]
    r = p["active_reveal"]
    gu0, gu1 = p["glass_u"]
    gv0, gv1 = p["glass_v"]
    au0, au1 = p["active_u"]
    av0, av1 = p["active_v"]

    # Nominal cavity / outer from the glass as mounted on the PCB (no board shift).
    cav_nom_u = (gu0 - c, gu1 + c)
    cav_nom_v = (gv0 - c - extra, gv1 + c)
    out_u = (cav_nom_u[0] - wall, cav_nom_u[1] + wall)
    out_v = (cav_nom_v[0] - wall, cav_nom_v[1] + wall)

    front = p.get("front", "symmetric")
    if front == "asymmetric":
        du = dv = 0.0
        win_u = (au0 - r, au1 + r)
        win_v = (av0 - r, av1 + r)
        cav_u, cav_v = cav_nom_u, cav_nom_v
    else:
        # Equal rim left/right; top rim matches the side rim; bottom keeps the USB chin.
        win_w = (au1 - au0) + 2 * r
        win_h = (av1 - av0) + 2 * r
        side_rim = (out_u[1] - out_u[0] - win_w) / 2
        win_u = (out_u[0] + side_rim, out_u[1] - side_rim)
        win_v1 = out_v[1] - side_rim
        win_v = (win_v1 - win_h, win_v1)
        du = win_u[0] - (au0 - r)
        dv = win_v[0] - (av0 - r)
        gu = _shift_pair(p["glass_u"], du)
        gv = _shift_pair(p["glass_v"], dv)
        cav_u = (gu[0] - c, gu[1] + c)
        cav_v = (gv[0] - c - extra, gv[1] + c)
        # Grow the outer shell evenly so the shifted cavity never leaves a side thinner than `wall`.
        grow_u = max(0.0, (cav_u[1] + wall) - out_u[1], out_u[0] - (cav_u[0] - wall))
        grow_v = max(0.0, (cav_v[1] + wall) - out_v[1], out_v[0] - (cav_v[0] - wall))
        out_u = (out_u[0] - grow_u, out_u[1] + grow_u)
        out_v = (out_v[0] - grow_v, out_v[1] + grow_v)

    d = {
        "front": front,
        "board_du": du,
        "board_dv": dv,
        "cav_u": cav_u,
        "cav_v": cav_v,
        "out_u": out_u,
        "out_v": out_v,
        "win_u": win_u,
        "win_v": win_v,
        "wall_u": (cav_u[0] - out_u[0], out_u[1] - cav_u[1]),
        "wall_v": (cav_v[0] - out_v[0], out_v[1] - cav_v[1]),
        "lip_u": (win_u[0] - (gu0 + du), (gu1 + du) - win_u[1]),
        "lip_v": (win_v[0] - (gv0 + dv), (gv1 + dv) - win_v[1]),
        "rim_u": (win_u[0] - out_u[0], out_u[1] - win_u[1]),
        "rim_v": (win_v[0] - out_v[0], out_v[1] - win_v[1]),
        "lip_bottom_w": p["glass_front_w"] + p["lip_gap"],
    }
    d["front_w"] = d["lip_bottom_w"] + p["lip_t"]
    d["back_w"] = p["cover_inner_w"] - p["cover_t"]
    d["cover_u"] = (cav_u[0] + p["cover_clear"], cav_u[1] - p["cover_clear"])
    d["cover_v"] = (cav_v[0] + p["cover_clear"], cav_v[1] - p["cover_clear"])
    d["plate_front_w"] = d["back_w"] - p["plate_gap"]
    d["plate_back_w"] = d["plate_front_w"] - p["plate_t"]
    return d


# ---------------------------------------------------------------------------------------------
# Small helpers.
# ---------------------------------------------------------------------------------------------


def box(u0, u1, v0, v1, w0, w1, r=0.0):
    s = (
        cq.Workplane("XY")
        .workplane(offset=w0)
        .center((u0 + u1) / 2, (v0 + v1) / 2)
        .rect(u1 - u0, v1 - v0)
        .extrude(w1 - w0)
    )
    if r > 0:
        s = s.edges("|Z").fillet(r)
    return s


def cyl(u, v, w0, w1, d):
    return cq.Workplane("XY").workplane(offset=w0).center(u, v).circle(d / 2).extrude(w1 - w0)


def cone(u, v, w0, d0, d1, h):
    return cq.Workplane("XY").newObject(
        [cq.Solid.makeCone(d0 / 2, d1 / 2, h, cq.Vector(u, v, w0), cq.Vector(0, 0, 1))]
    )


def slot(u0, v0, u1, v1, w0, w1, width):
    """A stadium from (u0,v0) to (u1,v1)."""
    import math

    length = math.hypot(u1 - u0, v1 - v0) + width
    ang = math.degrees(math.atan2(v1 - v0, u1 - u0))
    return (
        cq.Workplane("XY")
        .workplane(offset=w0)
        .center((u0 + u1) / 2, (v0 + v1) / 2)
        .slot2D(length, width, ang)
        .extrude(w1 - w0)
    )


def prism_aw(points, b0, b1):
    """Polygon in (a, w) extruded along b from b0 to b1 (a is X, b is Y, w is Z)."""
    s = cq.Workplane("XZ").polyline(points).close().extrude(-(b1 - b0))
    return s.translate((0, b0, 0))


SIDE_ROT = {"R": 0.0, "T": 90.0, "L": 180.0, "B": 270.0}


def on_side(shape, side, anchor):
    """Place a feature built with a = outward from the edge, b = along the edge, at anchor (u, v)."""
    s = shape.rotate((0, 0, 0), (0, 0, 1), SIDE_ROT[side])
    return s.translate((anchor[0], anchor[1], 0))


def tongue_anchor(side, pos, d):
    cu, cv = d["cover_u"], d["cover_v"]
    return {"R": (cu[1], pos), "L": (cu[0], pos), "T": (pos, cv[1]), "B": (pos, cv[0])}[side]


# Bump profile (a, w): ~45° ramps (prints without support, cover outer-face down) and a short flat.
# Rooted at the cover's back face so the wedge is solid with the living-hinge strip.
def bump_points(p, d):
    b, f, w0 = p["bump"], p["bump_flat"], d["back_w"] + p["bump_w0"]
    return [(-0.1, w0), (b, w0 + b + 0.1), (b, w0 + b + 0.1 + f), (-0.1, w0 + 2 * (b + 0.1) + f)]


def groove_points(p, d):
    b, f, w0 = p["bump"], p["bump_flat"], d["back_w"] + p["bump_w0"]
    return [
        (-0.1, w0 - 0.15),
        (b + 0.2, w0 + b + 0.15),
        (b + 0.2, w0 + b + 0.05 + f),
        (-0.1, w0 + 2 * b + 0.35 + f),
    ]


def snap_ramp_heights(p):
    """Lead/return w-rises so both ramps stay ≥ SNAP_OVERHANG_DEG from the build plate.

    Cover prints outer-face down (w up from the bed). A ramp spanning undercut y over rise r
    meets the plate at atan(r/y). We want that ≥ 40°.

    Lead uses a gentler *insert* angle (~30°, Bayer) → face ~60° to the bed (easy to print,
    easy to snap in). Return uses the steepest printable face (40° to the bed) → harder to
    pull out; open with a pry tool.
    """
    y = p["snap_hook"]
    lead = p.get("snap_lead")
    ret = p.get("snap_return")
    if lead is None:
        # Insert angle ~30° → face angle 60° to bed.
        lead = y * math.tan(math.radians(90.0 - 30.0))
    if ret is None:
        ret = y * math.tan(math.radians(SNAP_OVERHANG_DEG))
    # Never shallower than the printer tolerance.
    amin = y * math.tan(math.radians(SNAP_OVERHANG_DEG))
    return max(lead, amin), max(ret, amin)


# Hook in (a, w): printable lead-in, flat tip on the ledge, printable return (tool to open).
def snap_hook_points(p, d):
    y, seat = p["snap_hook"], p["snap_seat"]
    lead, ret = snap_ramp_heights(p)
    w0 = d["back_w"] + p["snap_w0"]
    return [
        (-0.05, w0),
        (y, w0 + lead),
        (y, w0 + lead + seat),
        (-0.05, w0 + lead + seat + ret),
    ]


def snap_groove_points(p, d):
    """Seat pocket: same shape as the hook plus clearance — leaves a ledge under the tip flat."""
    y, seat, clear = p["snap_hook"], p["snap_seat"], p["snap_clear"]
    lead, ret = snap_ramp_heights(p)
    w0 = d["back_w"] + p["snap_w0"]
    return [
        (-0.05, w0 - clear),
        (y + clear, w0 + lead - 0.05),
        (y + clear, w0 + lead + seat + 0.1),
        (-0.05, w0 + lead + seat + ret + clear),
    ]


def snap_hook_span(p):
    """Half-width of the hook along the edge; centered, with a small margin inside the finger."""
    return (p["snap_w"] - 1.5) / 2


def snap_hook_w_range(p, d):
    """w span of the hook (for pry-slot height)."""
    lead, ret = snap_ramp_heights(p)
    w0 = d["back_w"] + p["snap_w0"]
    return (w0 - 0.5, w0 + lead + p["snap_seat"] + ret + 0.5)


# ---------------------------------------------------------------------------------------------
# Flush box layouts.
# ---------------------------------------------------------------------------------------------

BOX_PITCH_COMBINATION = 71.0  # centre to centre of boxes in a combination (German standard)
BOX_MOUTH_D = 60.0  # the box's bore


def box_holes(p):
    """Centres of the box screw holes and of the wall plug holes in the plate."""
    half = p["box_screw_pitch"] / 2
    screws, plugs = [], []
    for bu, bv in p["boxes"]:
        along_v = p["box_axis"] == "v"
        screws += [(bu, bv - half), (bu, bv + half)] if along_v else [(bu - half, bv), (bu + half, bv)]
        if p["wall_plugs"]:
            plugs += [(bu - half, bv), (bu + half, bv)] if along_v else [(bu, bv - half), (bu, bv + half)]
    return screws, plugs


def plate_extent(p):
    """The smallest plate around the pegs, the holes and the openings."""
    screws, plugs = box_holes(p)
    pts = list(p["pegs"]) + screws + plugs
    m, r = 8.0, p["plate_opening_d"] / 2 + 3.0
    us = [q[0] for q in pts]
    vs = [q[1] for q in pts]
    ou = [(bu - r, bu + r) for bu, _ in p["boxes"]]
    ov = [(bv - r, bv + r) for _, bv in p["boxes"]]
    return (
        (min([min(us) - m] + [a for a, _ in ou]), max([max(us) + m] + [b for _, b in ou])),
        (min([min(vs) - m] + [a for a, _ in ov]), max([max(vs) + m] + [b for _, b in ov])),
    )


def apply_layout(p, name, box_u=None, axis=None, box_align="left"):
    """name: "single" keeps P; "double" is two boxes one above the other, replacing two vertical switches.

    box_align (double only, when box_u is None):
      left    — unit's left edge in line with the boxes' left edge (door-side alignment)
      center  — boxes on the unit's horizontal centre (enough room on both sides)
    """
    p = dict(p)
    p["box_align"] = "left" if name == "single" else box_align
    if name == "double":
        d = derived(p)
        mid_u = (d["out_u"][0] + d["out_u"][1]) / 2
        mid_v = (d["out_v"][0] + d["out_v"][1]) / 2
        if box_u is not None:
            u0 = box_u
            p["box_align"] = "custom"
        elif box_align == "center":
            u0 = mid_u
        else:
            u0 = d["out_u"][0] + BOX_MOUTH_D / 2
        p["boxes"] = [(u0, mid_v - BOX_PITCH_COMBINATION / 2), (u0, mid_v + BOX_PITCH_COMBINATION / 2)]
        p["wall_plugs"] = False
        # Pegs centred on the unit horizontally (71 mm apart). Vertically they stay clear of the
        # box openings: same v as the boxes would collide on a left-aligned plate.
        peg_du = 35.5
        peg_v0, peg_v1 = mid_v - 15.0, mid_v + 57.0  # was 70 / 142 for mid_v ≈ 85
        p["pegs"] = [
            (mid_u - peg_du, peg_v0),
            (mid_u - peg_du, peg_v1),
            (mid_u + peg_du, peg_v0),
            (mid_u + peg_du, peg_v1),
        ]
        p["plate_u"] = p["plate_v"] = None
        p["cable_window"] = (u0, p["boxes"][0][1], 16.0, 6.0)  # over the lower box, where the PSU sits
    elif box_u is not None:
        p["boxes"] = [(box_u, p["boxes"][0][1])]
        p["plate_u"] = p["plate_v"] = None
    if axis:
        p["box_axis"] = axis
        p["plate_u"] = p["plate_v"] = None
    # Single (and any unset plate): centre the stock pegs on the unit mid-u.
    if name == "single" and box_u is None and not axis:
        d = derived(p)
        mid_u = (d["out_u"][0] + d["out_u"][1]) / 2
        half = (max(u for u, _ in p["pegs"]) - min(u for u, _ in p["pegs"])) / 2
        vs = sorted({v for _, v in p["pegs"]})
        p["pegs"] = [(mid_u - half, vs[0]), (mid_u + half, vs[0]), (mid_u - half, vs[1]), (mid_u + half, vs[1])]
        p["plate_u"] = p["plate_v"] = None
    if p["plate_u"] is None or p["plate_v"] is None:
        p["plate_u"], p["plate_v"] = plate_extent(p)
    return p


# ---------------------------------------------------------------------------------------------
# The parts.
# ---------------------------------------------------------------------------------------------


def make_bezel(p, d):
    ou, ov = d["out_u"], d["out_v"]
    body = box(ou[0], ou[1], ov[0], ov[1], d["back_w"], d["front_w"], p["outer_radius"])
    body = body.faces(">Z").edges().fillet(p["front_fillet"])

    # Cavity: open at the back, up to the lip underside.
    cav = box(*d["cav_u"], *d["cav_v"], d["back_w"] - 1.0, d["lip_bottom_w"], 0.3)
    body = body.cut(cav)

    # Window: active area (+ reveal). Symmetric front: equal white rim. Asymmetric: board unshifted.
    win = box(
        d["win_u"][0], d["win_u"][1], d["win_v"][0], d["win_v"][1],
        d["lip_bottom_w"] - 0.1, d["front_w"] + 1.0, 1.5,
    )
    body = body.cut(win)

    # Lead-in chamfer on the inner back edge of the cavity.
    try:
        body = body.faces("<Z").edges(cq.selectors.BoxSelector(
            (d["cav_u"][0] - 0.01, d["cav_v"][0] - 0.01, d["back_w"] - 0.01),
            (d["cav_u"][1] + 0.01, d["cav_v"][1] + 0.01, d["back_w"] + 0.01))).chamfer(0.5)
    except Exception:
        pass

    # Relief for the touch FPC tail (past the glass on the right). Pocket into the side wall from
    # the cavity, but leave a solid outer skin (do not punch a hole through the shell).
    du, dv = d["board_du"], d["board_dv"]
    tail_v = (164.0 - 27.16 - 0.5 + dv, 164.0 - 8.86 + 0.5 + dv)
    min_skin = 1.2
    tail_u_end = min(BOARD_U + 2.59 + 0.3 + du, d["out_u"][1] - min_skin)
    if tail_u_end > d["cav_u"][1]:
        body = body.cut(box(d["cav_u"][1] - 0.1, tail_u_end, tail_v[0], tail_v[1], 3.2, d["lip_bottom_w"] + 0.1))

    # Cover↔bezel catch seats in the cavity wall. Local a = 0 is the cover's edge; the cavity
    # wall is cover_clear further out, so the groove starts at the wall.
    body = add_bezel_join(body, p, d)

    # Microphone pinholes, right wall.
    for v in p["mic_v"]:
        body = body.cut(
            cq.Workplane("YZ").workplane(offset=d["cav_u"][1] - 0.1).center(v, p["mic_hole_w"])
            .circle(p["mic_hole_d"] / 2).extrude(p["wall"] + 0.5)
        )

    # Vents and speaker outlet, bottom wall.
    vw0, vw1 = p["vent_w_range"]
    vent_u0 = p["speaker_centre"][0] - ((p["vent_n"] - 1) * p["vent_pitch"] + p["vent_w"]) / 2
    for i in range(p["vent_n"]):
        u = vent_u0 + i * p["vent_pitch"]
        body = body.cut(box(u, u + p["vent_w"], d["out_v"][0] - 0.5, d["cav_v"][0] + 0.5, vw0, vw1))
    return body


def speaker_dims(p):
    lu, wv = SPEAKERS[p["speaker"]]
    return lu, wv


def make_cover(p, d):
    cu, cv = d["cover_u"], d["cover_v"]
    plate = box(*cu, *cv, d["back_w"], p["cover_inner_w"], 0.5)
    du, dv = d["board_du"], d["board_dv"]

    # Standoff pads and countersunk screw holes.
    stand = json.loads((HERE / "board_7b.json").read_text())["standoffs"]["centres"]
    for x, y in stand:
        u, v = BOARD_U - y + du, BOARD_V - x + dv
        plate = plate.union(cyl(u, v, p["cover_inner_w"] - 0.01, p["standoff_top_w"], p["pad_d"]))
    for x, y in stand:
        u, v = BOARD_U - y + du, BOARD_V - x + dv
        plate = plate.cut(cyl(u, v, d["back_w"] - 0.1, p["standoff_top_w"] + 0.1, p["screw_hole_d"]))
        csk_h = (p["screw_csk_d"] - p["screw_hole_d"]) / 2
        plate = plate.cut(cone(u, v, d["back_w"] - 0.01, p["screw_csk_d"], p["screw_hole_d"], csk_h + 0.01))

    # Speaker clips: an L at each corner of the speaker footprint, from the cover plane toward the PCB.
    lu, wv = speaker_dims(p)
    cuu, cvv = p["speaker_centre"]
    hu, hv = lu / 2 + p["speaker_clear"], wv / 2 + p["speaker_clear"]
    t, ln = p["speaker_clip_t"], p["speaker_clip_len"]
    wb = p["speaker_clip_bottom_w"]
    top = p["cover_inner_w"] + 0.01
    for su in (-1, 1):
        for sv in (-1, 1):
            cu0, cv0 = cuu + su * hu, cvv + sv * hv  # corner of the footprint
            # Two legs that overlap in the square outside the corner.
            ua, ub = sorted((cu0 - su * ln, cu0 + su * t))
            va, vb = sorted((cv0, cv0 + sv * t))
            plate = plate.union(box(ua, ub, va, vb, wb, top))
            ua, ub = sorted((cu0, cu0 + su * t))
            va, vb = sorted((cv0 - sv * ln, cv0 + sv * t))
            plate = plate.union(box(ua, ub, va, vb, wb, top))

    # Keyholes: large hole at the bottom, slot running up to where the peg sits when hung.
    for pu, pv in p["pegs"]:
        plate = plate.cut(cyl(pu, pv - p["keyhole_travel"], d["back_w"] - 0.1, p["cover_inner_w"] + 0.1, p["keyhole_hole_d"]))
        plate = plate.cut(slot(pu, pv - p["keyhole_travel"], pu, pv, d["back_w"] - 0.1, p["cover_inner_w"] + 0.1, p["keyhole_slot_w"]))

    # Cable window.
    cwu, cwv, sw, sh = p["cable_window"]
    plate = plate.cut(box(cwu - sw / 2, cwu + sw / 2, cwv - sh / 2, cwv + sh / 2, d["back_w"] - 0.1, p["cover_inner_w"] + 0.1, 1.5))

    return add_cover_join(plate, p, d)


def add_bezel_join(body, p, d):
    """Cut catch seats (and optional pry slots) for snaps, or legacy tongue grooves."""
    if p.get("join") == "snap":
        hh = snap_hook_span(p)
        clear = p["snap_clear"]
        w_lo, w_hi = snap_hook_w_range(p, d)
        ou, ov, cu, cv = d["out_u"], d["out_v"], d["cav_u"], d["cav_v"]
        for side, pos in p["snaps"]:
            a = tongue_anchor(side, pos, d)
            # Tight seat matching the centered hook — leaves a ledge under the tip flat.
            g = prism_aw(snap_groove_points(p, d), -(hh + clear), hh + clear)
            body = body.cut(on_side(g, side, a))
            if p.get("snap_pry", True):
                # Slot through the outer wall so a plastic tool can push the finger inward.
                # Slightly taller than the hook; ~2 mm wide along the edge.
                half_pry = 1.0
                if side == "L":
                    body = body.cut(box(ou[0] - 0.2, cu[0] + 0.6, pos - half_pry, pos + half_pry, w_lo, w_hi))
                elif side == "R":
                    body = body.cut(box(cu[1] - 0.6, ou[1] + 0.2, pos - half_pry, pos + half_pry, w_lo, w_hi))
                elif side == "B":
                    body = body.cut(box(pos - half_pry, pos + half_pry, ov[0] - 0.2, cv[0] + 0.6, w_lo, w_hi))
                else:  # T
                    body = body.cut(box(pos - half_pry, pos + half_pry, cv[1] - 0.6, ov[1] + 0.2, w_lo, w_hi))
        return body
    for side, pos in p["tongues"]:
        a = tongue_anchor(side, pos, d)
        g = prism_aw(groove_points(p, d), p["tongue_len"] - 6.5, p["tongue_len"] - 0.5)
        body = body.cut(on_side(g, side, a))
    return body


def add_cover_join(plate, p, d):
    """Add Bayer-style cantilevers (default) or legacy living-hinge tongues on the cover edge."""
    zlo, zhi = d["back_w"] - 0.1, p["cover_inner_w"] + 0.1
    if p.get("join") == "snap":
        # Tapered cantilever: side slits free a finger rooted inward; thickness thins toward the tip
        # (Bayer: tip ≈ h/2). Hook centered on the tip — no end-slit through the hook.
        L, W, sl = p["snap_len"], p["snap_w"], p["snap_slit"]
        half = W / 2
        hh = snap_hook_span(p)
        # Cover thickness in w; taper by cutting the inner face toward the tip (printable).
        cover_h = p["cover_inner_w"] - d["back_w"]
        for side, pos in p["snaps"]:
            a = tongue_anchor(side, pos, d)
            left = box(-L - 0.2, 0.25, -half - sl, -half, zlo, zhi)
            right = box(-L - 0.2, 0.25, half, half + sl, zlo, zhi)
            plate = plate.cut(on_side(left, side, a)).cut(on_side(right, side, a))
            # Bayer taper: tip ≈ h/2. Cut a wedge off the inner face (printable, no overhang).
            # Triangle in (a,w): zero cut at the root, half thickness removed at the tip.
            mid_w = d["back_w"] + cover_h * 0.5
            taper = cq.Workplane("XZ").polyline([
                (-L, p["cover_inner_w"] + 0.05),
                (0.25, p["cover_inner_w"] + 0.05),
                (0.25, mid_w),
            ]).close().extrude(-(W + 0.4)).translate((0, -half - 0.2, 0))
            plate = plate.cut(on_side(taper, side, a))
            hook = prism_aw(snap_hook_points(p, d), -hh, hh)
            plate = plate.union(on_side(hook, side, a))
        return plate
    # Tongues: L-slit frees a thin strip (root at b < 3 mm); bump on the free end (~45° FDM).
    L, tw, sl = p["tongue_len"], p["tongue_w"], p["slit"]
    for side, pos in p["tongues"]:
        a = tongue_anchor(side, pos, d)
        inner = box(-(tw + sl), -tw, 3.0, L + sl, zlo, zhi)
        end = box(-(tw + sl), 0.5, L, L + sl, zlo, zhi)
        plate = plate.cut(on_side(inner, side, a)).cut(on_side(end, side, a))
        bump = prism_aw(bump_points(p, d), L - 6.0, L - 1.0)
        plate = plate.union(on_side(bump, side, a))
    return plate


def make_plate(p, d):
    pu, pv = p["plate_u"], p["plate_v"]
    w_f, w_b = d["plate_front_w"], d["plate_back_w"]
    plate = box(*pu, *pv, w_b, w_f, p["plate_radius"])

    # Pegs.
    for u, v in p["pegs"]:
        h_total = p["cover_inner_w"] + 0.1 - w_f  # up to the head's underside, just above the cover's inner face
        flare = p["plate_gap"] - 0.2  # a flare at the foot, inside the gap, clear of the cover
        base = cone(u, v, w_f - 0.01, p["peg_d"] + 2.0, p["peg_d"], flare)
        shaft = cyl(u, v, w_f - 0.01, w_f + h_total, p["peg_d"])
        cone_h = (p["peg_head_d"] - p["peg_d"]) / 2
        head = cone(u, v, w_f + h_total, p["peg_d"], p["peg_head_d"], cone_h)
        cap = cyl(u, v, w_f + h_total + cone_h - 0.01, w_f + h_total + p["peg_head_h"], p["peg_head_d"])
        plate = plate.union(base).union(shaft).union(head).union(cap)

    # Box screws, wall plug holes, openings.
    screws, plugs = box_holes(p)
    for pts, hole_d, csk_d in ((screws, p["box_hole_d"], p["box_csk_d"]), (plugs, p["plug_hole_d"], p["plug_csk_d"])):
        for hu, hv in pts:
            plate = plate.cut(cyl(hu, hv, w_b - 0.1, w_f + 0.1, hole_d))
            csk_h = (csk_d - hole_d) / 2
            plate = plate.cut(cone(hu, hv, w_f - csk_h, hole_d, csk_d, csk_h + 0.01))
    for bu, bv in p["boxes"]:
        plate = plate.cut(cyl(bu, bv, w_b - 0.1, w_f + 0.1, p["plate_opening_d"]))
    return plate


# ---------------------------------------------------------------------------------------------
# The board, the speaker and the plug, for fit checks.
# ---------------------------------------------------------------------------------------------


def board_to_unit(b):
    x0, y0, z0, x1, y1, z1 = b
    return (BOARD_U - y1, BOARD_U - y0, BOARD_V - x1, BOARD_V - x0, -z1, -z0)


def make_board(p, d):
    du, dv = d["board_du"], d["board_dv"]
    data = json.loads((HERE / "board_7b.json").read_text())
    solids = []
    for b in data["keepout_boxes"]["boxes"]:
        u0, u1, v0, v1, w0, w1 = board_to_unit(b)
        u0, u1, v0, v1 = u0 + du, u1 + du, v0 + dv, v1 + dv
        if w1 - w0 > 0.05 and u1 - u0 > 0.05 and v1 - v0 > 0.05:
            solids.append(box(u0, u1, v0, v1, w0, w1))
    # PCB plus the LCD module and the glass in front of it, then the touch tail.
    solids.append(box(0.0 + du, BOARD_U + du, 0.0 + dv, BOARD_V + dv, 0.0, 1.6))
    solids.append(box(-0.05 + du, BOARD_U + 0.85 + du, 0.0 + dv, BOARD_V + dv, 1.6, 8.2))
    solids.append(box(p["glass_u"][0], p["glass_u"][1], p["glass_v"][0], p["glass_v"][1], 8.2, p["glass_front_w"]))
    solids.append(box(BOARD_U + du, BOARD_U + 2.59 + du, 164.0 - 27.16 + dv, 164.0 - 8.86 + dv, 5.7, 8.3))
    out = solids[0]
    for s in solids[1:]:
        out = out.union(s, clean=False)
    return out


def make_speaker(p):
    lu, wv = speaker_dims(p)
    cu, cv = p["speaker_centre"]
    return box(cu - lu / 2, cu + lu / 2, cv - wv / 2, cv + wv / 2, -p["speaker_thickness"], 0.0)


def make_plug(p):
    u = p["plug_u"]
    return box(u - p["plug_size_u"] / 2, u + p["plug_size_u"] / 2, *p["plug_v"], *p["plug_w"])


def volume(shape):
    try:
        return shape.val().Volume()
    except Exception:
        return 0.0


def overlap(a, b):
    return volume(a.intersect(b))


def layout_checks(p, d):
    """Plain geometry on the plate's layout: nothing here needs the solids."""
    import math

    ok = True

    def report(name, good, detail):
        nonlocal ok
        ok = ok and good
        print(f"  {'ok' if good else 'PROBLEM':9s} {name}: {detail}")

    screws, plugs = box_holes(p)
    csk = [(q, p["box_csk_d"] / 2) for q in screws] + [(q, p["plug_csk_d"] / 2) for q in plugs]
    pu, pv, cu, cv = p["plate_u"], p["plate_v"], d["cover_u"], d["cover_v"]
    inset = min(pu[0] - cu[0], cu[1] - pu[1], pv[0] - cv[0], cv[1] - pv[1])
    report("plate hides behind the cover", inset >= 1.0, f"{inset:.1f} mm inside the cover's edge")
    room = min((min(q[0] - pu[0], pu[1] - q[0], q[1] - pv[0], pv[1] - q[1]) - r for q, r in csk), default=99.0)
    report("box screws and plugs on the plate", room >= 2.0, f"countersinks {room:.1f} mm from the plate's edge")
    head_r = p["peg_head_d"] / 2
    gap = min((math.dist(g, q) - head_r - r for g in p["pegs"] for q, r in csk), default=99.0)
    report("pegs / box screws and plugs", gap >= 2.0, f"{gap:.1f} mm between peg head and countersink")
    ro = p["plate_opening_d"] / 2
    gap = min((math.dist(g, b) - head_r - ro for g in p["pegs"] for b in p["boxes"]), default=99.0)
    report("pegs / box openings", gap >= 2.0, f"{gap:.1f} mm between peg head and opening")
    # The boxes' bores are covered by the unit.
    ou, ov = d["out_u"], d["out_v"]
    margin = min(min(b[0] - ou[0], ou[1] - b[0], b[1] - ov[0], ov[1] - b[1]) - BOX_MOUTH_D / 2 for b in p["boxes"])
    report("box bores under the unit", margin >= -0.5, f"{margin:+.1f} mm between the bore and the unit's edge")
    if len(p["boxes"]) == 2:
        # Information only: a typical vertical two-gang frame is 80 x 151 mm; yours may differ.
        fu = (sum(b[0] for b in p["boxes"]) / 2, sum(b[1] for b in p["boxes"]) / 2)
        left, right = (fu[0] - 40) - ou[0], ou[1] - (fu[0] + 40)
        bottom, top = (fu[1] - 75.5) - ov[0], ov[1] - (fu[1] + 75.5)
        print(f"  info      an old 80 x 151 mm frame, centred on the boxes, leaves {left:+.1f} mm left, "
              f"{right:+.1f} right, {bottom:+.1f} bottom, {top:+.1f} top to the unit's edge (negative: it sticks out)")
    return ok


def run_checks(parts, p, d):
    board = make_board(p, d)
    speaker = make_speaker(p)
    plug = make_plug(p)

    def expect_zero(name, a, b, tol=0.5):
        nonlocal ok
        v = overlap(a, b)
        status = "ok" if v <= tol else "COLLISION"
        if v > tol:
            ok = False
        print(f"  {status:9s} {name}: overlap {v:.2f} mm3")

    print("fit checks")
    ok = layout_checks(p, d)
    for name in ("bezel", "back_cover", "plate"):
        expect_zero(f"{name} / board", parts[name], board)
    expect_zero("back_cover / bezel", parts["back_cover"], parts["bezel"])
    expect_zero("plate / back_cover", parts["plate"], parts["back_cover"])
    expect_zero("plate / bezel", parts["plate"], parts["bezel"])
    for name in ("bezel", "back_cover", "plate"):
        expect_zero(f"{name} / speaker", parts[name], speaker)
        expect_zero(f"{name} / USB-C plug", parts[name], plug)
    expect_zero("speaker / board", speaker, board)
    lu, wv = speaker_dims(p)
    cu_, cv_ = p["speaker_centre"]
    above = box(cu_ - lu / 2, cu_ + lu / 2, cv_ - wv / 2, cv_ + wv / 2, p["cover_inner_w"], -p["speaker_thickness"])
    expect_zero("air above the speaker's membrane / back cover", above, parts["back_cover"])
    gap = -p["speaker_thickness"] - p["cover_inner_w"]
    print(f"            membrane to cover: {gap:.1f} mm of air")
    expect_zero("USB-C plug / board", plug, board)

    # Catch tips must stand out of the cover's edge so zero cover/bezel overlap means they sit in seats.
    sites = join_sites(p)
    label = "snap hooks" if p.get("join") == "snap" else "tongue bumps"
    cu, cv = d["cover_u"], d["cover_v"]
    big = 50.0
    zones = {
        "R": box(cu[1] + 0.05, cu[1] + big, cv[0] - big, cv[1] + big, d["back_w"] - 1, 5),
        "L": box(cu[0] - big, cu[0] - 0.05, cv[0] - big, cv[1] + big, d["back_w"] - 1, 5),
        "T": box(cu[0] - big, cu[1] + big, cv[1] + 0.05, cv[1] + big, d["back_w"] - 1, 5),
        "B": box(cu[0] - big, cu[1] + big, cv[0] - big, cv[0] - 0.05, d["back_w"] - 1, 5),
    }
    for side, zone in zones.items():
        n = sum(1 for sd, _ in sites if sd == side)
        v = overlap(parts["back_cover"], zone)
        status = "ok" if (v > 1.0 if n else v < 0.01) else "WRONG"
        if status == "WRONG":
            ok = False
        print(f"  {status:9s} {label}, side {side}: {n} site(s), {v:.1f} mm3 outside the cover edge")

    # Tip fused into the cover; cantilever root (or tongue root) still has material.
    if p.get("join") == "snap":
        L, W, hh = p["snap_len"], p["snap_w"], snap_hook_span(p)
        for side, pos in p["snaps"]:
            a = tongue_anchor(side, pos, d)
            tip = on_side(prism_aw(snap_hook_points(p, d), -hh, hh), side, a)
            rooted = overlap(tip, parts["back_cover"])
            tv = volume(tip)
            # Root of the finger: full width, just inward of the tip.
            root = on_side(box(-L, -L + 1.5, -W / 2 + 0.2, W / 2 - 0.2, d["back_w"], p["cover_inner_w"]), side, a)
            hinge = overlap(parts["back_cover"], root)
            # Hook should nearly fill its tight seat.
            seat = on_side(prism_aw(snap_groove_points(p, d), -(hh + p["snap_clear"]), hh + p["snap_clear"]), side, a)
            fill = overlap(parts["back_cover"], seat) / max(volume(seat), 1e-6)
            status = "ok" if (tv > 0 and rooted > 0.95 * tv and hinge > 1.0 and fill > 0.55) else "BROKEN"
            if status == "BROKEN":
                ok = False
            print(f"  {status:9s} snap {side}@{pos:.0f}: hook {rooted:.2f}/{tv:.2f} mm3, "
                  f"root {hinge:.1f} mm3, seat fill {fill:.0%}")
        # Finger footprint must not cut into a keyhole (large hole + travel slot).
        kh_r = p["keyhole_hole_d"] / 2
        half = p["snap_w"] / 2 + p["snap_slit"]
        L = p["snap_len"]
        for side, pos in p["snaps"]:
            if side in ("L", "R"):
                fu0, fu1 = (cu[0] - 0.5, cu[0] + L) if side == "L" else (cu[1] - L, cu[1] + 0.5)
                fv0, fv1 = pos - half, pos + half
            else:
                fu0, fu1 = pos - half, pos + half
                fv0, fv1 = (cv[0] - 0.5, cv[0] + L) if side == "B" else (cv[1] - L, cv[1] + 0.5)
            hits = []
            for pu, pv in p["pegs"]:
                hu0, hu1 = pu - kh_r, pu + kh_r
                hv0, hv1 = pv - p["keyhole_travel"] - kh_r, pv + kh_r
                if fu0 < hu1 and fu1 > hu0 and fv0 < hv1 and fv1 > hv0:
                    hits.append((pu, pv))
            status = "ok" if not hits else "KEYHOLE"
            if hits:
                ok = False
            detail = "clear of keyholes" if not hits else (
                "hits peg " + ", ".join(f"({pu:.0f},{pv:.0f})" for pu, pv in hits)
            )
            print(f"  {status:9s} snap {side}@{pos:.0f} vs keyholes: {detail}")
    else:
        L, tw = p["tongue_len"], p["tongue_w"]
        for side, pos in p["tongues"]:
            a = tongue_anchor(side, pos, d)
            bump = on_side(prism_aw(bump_points(p, d), L - 6.0, L - 1.0), side, a)
            rooted = overlap(bump, parts["back_cover"])
            bv = volume(bump)
            root = on_side(box(-tw, 0.05, 0.2, 2.8, d["back_w"], p["cover_inner_w"]), side, a)
            hinge = overlap(parts["back_cover"], root)
            status = "ok" if (bv > 0 and rooted > 0.95 * bv and hinge > 1.0) else "BROKEN"
            if status == "BROKEN":
                ok = False
            print(f"  {status:9s} tongue {side}@{pos:.0f}: bump {rooted:.2f}/{bv:.2f} mm3 in cover, "
                  f"hinge root {hinge:.1f} mm3")

    # Hanging the unit: the plate's pegs travel from the keyholes' large holes up the slots to
    # their ends. The pegs must clear the cover and the board all along the way.
    for k in (0.0, 1.5, 3.0, 4.5, p["keyhole_travel"]):
        moved_plate = parts["plate"].translate((0, -k, 0))
        a = overlap(moved_plate, parts["back_cover"])
        b = overlap(moved_plate, board)
        status = "ok" if a <= 0.5 and b <= 0.5 else "COLLISION"
        if status != "ok":
            ok = False
        print(f"  {status:9s} hang, plate {k:.1f} mm below the hung position: cover {a:.2f}, board {b:.2f} mm3")

    # Control: the same checks must see a collision when the board is moved into the wall.
    moved = board.translate((1.5, 0, 0))
    v = overlap(parts["bezel"], moved)
    print(f"  control   bezel / board moved 1.5 mm: overlap {v:.2f} mm3 (must be > 0)")
    ok = ok and v > 0.5
    plain = make_bezel(dict(p, tongues=[], snaps=[]), d)
    v = overlap(plain, parts["back_cover"])
    print(f"  control   cover / bezel without seats: overlap {v:.2f} mm3 (must be > 0)")
    ok = ok and v > 0.5
    v = overlap(parts["plate"].translate((2.5, 0, 0)), parts["back_cover"])
    print(f"  control   pegs / cover with the plate moved 2.5 mm sideways: overlap {v:.2f} mm3 (must be > 0)")
    ok = ok and v > 0.5
    return ok


# ---------------------------------------------------------------------------------------------
# Output.
# ---------------------------------------------------------------------------------------------


def to_print_pose(name, shape, d):
    """Rotate to print orientation and rest on z = 0."""
    if name == "bezel":  # face down
        shape = shape.rotate((0, 0, 0), (1, 0, 0), 180)
    bb = shape.val().BoundingBox()
    return shape.translate((-bb.xmin, -bb.ymin, -bb.zmin))


def corner_cut(shape, d, size=60.0):
    """The top right corner (u max, v max), where the touch tail relief and a standoff are."""
    ou, ov = d["out_u"], d["out_v"]
    b = box(ou[1] - size, ou[1] + 1, ov[1] - size, ov[1] + 1, d["back_w"] - 5, d["front_w"] + 5)
    return shape.intersect(b)


def export(shape, path, step=True):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if step:
        cq.exporters.export(shape, str(path) + ".step")
    cq.exporters.export(shape, str(path) + ".stl", tolerance=0.02, angularTolerance=0.1)


def variant_dirname(front, boxes, box_align):
    """One folder per printable kit: only the parts for that choice."""
    if boxes == "single":
        return f"{front}_single"
    align = "centered" if box_align == "center" else box_align
    return f"{front}_double_{align}"


def part_basename(n, speaker):
    """Short names inside a variant folder (folder already encodes the layout)."""
    if n == "back_cover":
        return f"back_cover_{speaker}"
    return n


def build_parts(front, boxes, box_align, speaker, box_u=None, box_axis=None, join=None):
    p = apply_layout(dict(P, speaker=speaker, front=front, join=join or P["join"]), boxes, box_u, box_axis, box_align)
    d = derived(p)
    p = place_board(p, d["board_du"], d["board_dv"])
    parts = {"bezel": make_bezel(p, d), "back_cover": make_cover(p, d), "plate": make_plate(p, d)}
    return p, d, parts


def print_summary(p, d, parts):
    out_u, out_v = d["out_u"], d["out_v"]
    depth = d["front_w"] - d["plate_back_w"]
    n_sites = len(join_sites(p))
    join = p.get("join", "tongues")
    print(f"unit {out_u[1] - out_u[0]:.1f} x {out_v[1] - out_v[0]:.1f} mm, {depth:.1f} mm from the wall "
          f"(plate {p['plate_t']}, gap {p['plate_gap']}, case {d['front_w'] - d['back_w']:.1f})")
    print(f"  join {join}: {n_sites} site(s)")
    print(f"  front {d['front']}: board shift u/v {d['board_du']:+.2f}/{d['board_dv']:+.2f} mm")
    print(f"  solid wall L/R {d['wall_u'][0]:.2f}/{d['wall_u'][1]:.2f} mm, "
          f"B/T {d['wall_v'][0]:.2f}/{d['wall_v'][1]:.2f} mm (min {p['wall']})")
    print(f"  white rim L/R {d['rim_u'][0]:.2f}/{d['rim_u'][1]:.2f} mm, "
          f"B/T {d['rim_v'][0]:.2f}/{d['rim_v'][1]:.2f} mm")
    print(f"  lip over glass L/R {d['lip_u'][0]:.2f}/{d['lip_u'][1]:.2f} mm, "
          f"B/T {d['lip_v'][0]:.2f}/{d['lip_v'][1]:.2f} mm (reveal {p['active_reveal']:.2f})")
    for name, s in parts.items():
        bb = s.val().BoundingBox()
        print(f"  {name:11s} {bb.xlen:6.1f} x {bb.ylen:6.1f} x {bb.zlen:5.1f} mm, {s.val().Volume() / 1000:.1f} cm3")


def write_kit(outdir, front, boxes, align, join, check=False):
    """Write bezel + plate + both speaker covers for one layout/join into outdir."""
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    p, d, parts = build_parts(front, boxes, align, "3525", join=join)
    print_summary(p, d, parts)
    ok = True
    if check:
        ok = run_checks(parts, p, d)
    export(to_print_pose("bezel", parts["bezel"], d), outdir / "bezel", step=False)
    export(to_print_pose("plate", parts["plate"], d), outdir / "plate", step=False)
    export(to_print_pose("back_cover", parts["back_cover"], d), outdir / "back_cover_3525", step=False)
    _, d3020, parts3020 = build_parts(front, boxes, align, "3020", join=join)
    export(to_print_pose("back_cover", parts3020["back_cover"], d3020), outdir / "back_cover_3020", step=False)
    return ok


def pack_stl(stldir, check=False):
    """Rebuild stl/ with clear print folders + kits by join.

    stl/print/         — default kit (cantilever snaps, symmetric double centered)
    stl/print_tongues/ — same layout with legacy living-hinge tongues
    stl/kits/snap/     — all snap layout variants
    stl/kits/tongues/  — all tongue layout variants
    stl/tests/         — corner fit checks (both joins)
    """
    import shutil

    stldir = Path(stldir)
    if stldir.exists():
        shutil.rmtree(stldir)
    stldir.mkdir(parents=True)
    layouts = [
        ("single", "left"),
        ("double", "left"),
        ("double", "center"),
    ]
    ok = True
    for join in ("snap", "tongues"):
        for front in ("symmetric", "asymmetric"):
            for boxes, align in layouts:
                name = variant_dirname(front, boxes, align)
                outdir = stldir / "kits" / join / name
                print(f"\n=== {join}/{name} ===")
                ok = write_kit(outdir, front, boxes, align, join, check=check) and ok
                print(f"  written {outdir.relative_to(stldir)}")

    print("\n=== print (snap, symmetric_double_centered) ===")
    ok = write_kit(stldir / "print", "symmetric", "double", "center", "snap", check=False) and ok
    print("\n=== print_tongues (legacy tongues, symmetric_double_centered) ===")
    ok = write_kit(stldir / "print_tongues", "symmetric", "double", "center", "tongues", check=False) and ok

    for join in ("snap", "tongues"):
        tests = stldir / "tests" / join
        p, d, parts = build_parts("symmetric", "single", "left", "3525", join=join)
        export(to_print_pose("bezel", corner_cut(parts["bezel"], d), d), tests / "test_bezel_corner", step=False)
        export(to_print_pose("back_cover", corner_cut(parts["back_cover"], d), d), tests / "test_cover_corner", step=False)

    (stldir / "README.md").write_text(
        "# Print kits\n\n"
        "**Start here:** `print/` (cantilever snap-fit). "
        "Each kit has bezel, plate, and **both** back covers — print **one** `back_cover_*` "
        "(3525 or 3020 for your speaker).\n\n"
        "| Folder | What |\n"
        "| --- | --- |\n"
        "| `print/` | Default: cantilever snaps, equal rim, two boxes centered |\n"
        "| `print_tongues/` | Same layout with legacy living-hinge tongues |\n"
        "| `kits/snap/` | All snap layout variants |\n"
        "| `kits/tongues/` | All tongue layout variants |\n"
        "| `tests/snap/`, `tests/tongues/` | Corner fit checks |\n\n"
        "Layout names under `kits/*/`:\n\n"
        "| Folder | Front | Flush boxes |\n"
        "| --- | --- | --- |\n"
        "| `symmetric_single` | equal white rim | one box |\n"
        "| `symmetric_double_left` | equal white rim | two boxes, unit left with the boxes |\n"
        "| `symmetric_double_centered` | equal white rim | two boxes, centered |\n"
        "| `asymmetric_*` | uneven white rim | same box options |\n"
    )
    print(f"\npacked into {stldir}")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--speaker", choices=sorted(SPEAKERS), default=P["speaker"])
    ap.add_argument("--join", choices=("snap", "tongues"), default=P["join"],
                    help="cover↔bezel: snap = cantilever snap-fit (default); tongues = legacy living hinges")
    ap.add_argument("--front", choices=("symmetric", "asymmetric"), default=P["front"],
                    help="symmetric: equal white rim, board shifts to centre the pixels; "
                         "asymmetric: window on the active area, uneven white rim (variant)")
    ap.add_argument("--boxes", choices=("single", "double"), default="single",
                    help="flush boxes: one, or two one above the other (replacing two vertical switches)")
    ap.add_argument("--box-u", type=float, help="u of the box centres (overrides --box-align)")
    ap.add_argument("--box-align", choices=("left", "center"), default="left",
                    help="double only: left = unit left edge with the boxes; center = boxes on the unit mid-u")
    ap.add_argument("--box-axis", choices=("u", "v"), help="line through a box's two screw ears: v = ears above and below, u = left and right")
    ap.add_argument("--out", default=str(HERE / "out"), help="output directory (default: out/ next to this file)")
    ap.add_argument("--check", action="store_true", help="fit checks against the board, speaker and plug")
    ap.add_argument("--no-export", action="store_true")
    ap.add_argument("--tests", action="store_true", help="also write the test prints: top right corner of bezel and cover")
    ap.add_argument("--pack-stl", action="store_true",
                    help="rebuild stl/ as print/ + print_tongues/ + kits by join")
    args = ap.parse_args()

    if args.pack_stl:
        return 0 if pack_stl(HERE / "stl", check=args.check) else 1

    p, d, parts = build_parts(
        args.front, args.boxes, args.box_align, args.speaker, args.box_u, args.box_axis, join=args.join,
    )
    print_summary(p, d, parts)

    ok = True
    if args.check:
        ok = run_checks(parts, p, d)

    if not args.no_export:
        outdir = Path(args.out)
        if outdir.resolve() == (HERE / "stl").resolve():
            outdir = outdir / args.join / variant_dirname(args.front, args.boxes, args.box_align)
        outdir.mkdir(parents=True, exist_ok=True)
        for n, s in parts.items():
            export(to_print_pose(n, s, d), outdir / part_basename(n, args.speaker))
        if args.tests:
            export(to_print_pose("bezel", corner_cut(parts["bezel"], d), d), outdir / "test_bezel_corner")
            export(to_print_pose("back_cover", corner_cut(parts["back_cover"], d), d), outdir / "test_cover_corner")
        print(f"written to {outdir}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
