#!/usr/bin/env python3
"""Fernanzeiger wall case (7B) with a new cover<->bezel join: `--join hook`.

Everything except the cover<->bezel join comes unchanged from the repo's case.py
(hardware/wall-case-7b/case.py, imported as `base`): outer package, symmetric front, lip,
window, board shift, standoffs, countersinks, speaker clips, keyholes, cable window, vents,
mic pinholes, touch-tail relief, wall plate and pegs.

New join (replaces the edge wedges / in-plane cover fingers):
  * Hook arms belong to the BEZEL. Each arm is a flat cantilever that runs ALONG the side
    wall (axis parallel to the build plate in the bezel's face-down print pose), so it bends
    inside the printed layers, not across them. A slit in the wall behind the arm gives it room
    to flex outward. Its top (the face toward the PCB) falls 42 deg along the arm, which makes it
    printable without supports and also tapers its height from root to tip
    (Bayer design type C, width b -> about b/4).
  * The hook at the free end points inward, toward the case centre, and catches a rectangular
    through-window in a short wall ("post") standing on the back cover's inner face. The window
    ceiling is the catch face: it is 40 deg to the bed in the cover's print pose and matches
    the hook's return face, which is 40 deg to the bed in the bezel's print pose.
  * Two rigid lugs on the cover's top edge sit in notches at the back edge of the bezel's top
    wall. They locate the cover and carry the bezel's weight, so the hooks only hold axially.
  * Pry access is from the back (the wall side, hidden when hung): the window is open at the
    cover's back face, so a plastic spudger pushed toward the front cams the hook outward.

Local frame per site (mm): x along the wall from the arm root toward the tip; n inward from the
bezel cavity wall (n = 0 on the cavity wall); w as in case.py (out of the wall).
"""

import argparse
import json
import math
import sys
from pathlib import Path

import cadquery as cq

HERE = Path(__file__).resolve().parent
# Repo case (hardware/wall-case-7b/case.py). It is byte-identical to the copy this
# variant was written against, so the copy is not kept in this folder.
REPO_CASE = HERE.parent
sys.path.insert(0, str(REPO_CASE))
import case as base  # noqa: E402

# ---------------------------------------------------------------------------------------------
# Parameters for the new join. Positions are in the BOARD frame like the repo's snaps
# (place_board shifts them with the board); comments give the shifted value for the default
# symmetric layout.
# ---------------------------------------------------------------------------------------------
H = dict(
    overhang_deg=40.0,      # printer limit: no downward face shallower than this to the bed
    arm_h=1.2,              # arm thickness in n (bending direction) at the root
    arm_h_tip=0.9,          # ... at the tip (gentle Bayer thickness taper on top of the height taper)
    undercut=0.8,           # engagement past the post's outer face = deflection to snap in
    seat_gap=0.25,          # arm inner face to post outer face, and window side clearance
    w_play=0.10,            # hook return face to window ceiling, along w (axial play)
    lead_deg=30.0,          # insertion angle of the lead face, from the mating axis (Bayer)
    return_deg=40.0,        # return face / window ceiling, measured from the bed (= 90 - 50)
    land=0.2,               # flat between lead and return face
    hook_len=5.0,           # hook length along the wall (>= 5 mm)
    tip_bottom_gap=0.2,     # hook tip stays this far in front of the cover's back face
    arm_bottom_gap=0.2,     # arm underside to cover inner face (outside the hook)
    w_root=1.1,             # arm top at its inner face at the root (clears the LCD by 0.3+); shifts with cover_offset
    # Extra depth: the back cover (and with it everything behind the board) sits this much further
    # back, away from the board. 0 = repo layout (cover inner face w -9.0). The hook geometry, the
    # pocket depth, the arm root height, the pads and the clips all follow, so the snap geometry
    # and the Bayer strain are identical for every value.
    cover_offset=0.0,
    pocket_bottom_w=-12.5,  # bottom of the arm pocket/slit in the bezel wall (open to the back); shifts with cover_offset
    arm_slope_deg=42.0,     # arm top falls this much along x (>= overhang_deg, 2 deg margin)
    root_slope_deg=45.0,    # arm/root top falls across n toward the inside
    root_len=4.0,           # root block length (x < 0), cavity-side arms only
    defl_room=1.0,          # slit behind the arm (undercut 0.8 + 0.2)
    pocket_gap=0.4,         # clearance above the arm's top and past its tip
    post_t=1.4,             # post thickness in n
    post_leg=2.0,           # post material each side of the window, along x
    bar_min=1.6,            # catch bar height above the window ceiling (outer face)
    post_chamfer=0.6,       # lead-in chamfer on the post's top outer edge
    # Sites: (side, hook centre along the edge [board frame], direction root->tip (+1/-1)).
    # a_in per side: n of the arm's inner face. Thick left wall (7.1 mm): arm sits inside the
    # wall (a_in = 0). Right/bottom walls (2.4 / 2.9 mm): arm stands in the cavity (a_in = 1.2)
    # and only the 1.0 mm slit goes into the wall.
    a_in={"L": 0.0, "R": 1.2, "B": 1.2, "T": 1.2},
    hooks=[
        ("L", 21.73, -1),   # v 22 in the symmetric layout
        ("L", 141.73, +1),  # v 142
        ("R", 21.73, -1),
        ("R", 141.73, +1),
        ("B", 17.65, +1),   # u 20, left of the vents and clear of the switch / USB plug
    ],
    # Rigid locating lugs on the cover's top edge (board-frame u; u 19 / 79 = symmetric about
    # the unit's centre line in the symmetric layout).
    lugs=[16.645, 76.645],
    lug_w=8.0,
    lug_out=0.85,           # lug reaches this far past the cavity wall into the top wall
    lug_tip_clear=0.15,     # bearing face: less than the glass clearance (0.3) so the lug bears first
    lug_side_clear=0.25,
    lug_notch_extra=0.25,   # notch goes this far in front of the cover's inner face
    # Speaker: Till's 3020 is 30 x 20 x 6.8 mm (was assumed <= 6.0).
    speaker="3020",
    speaker_thickness=6.8,
    speaker_recess=0.8,     # local pocket in the cover's inner face over the membrane: 2.2 -> 3.0 mm air
    speaker_recess_margin=0.3,
    # Materials for the strain/force estimate.
    E=2000.0, eps_yield=0.04, mu=0.5,
    # --- Acoustics + cable (see README "Speaker, sound path and cable"). acoustic=False gives the
    # repo's cable window under the speaker and the repo's wall plate back.
    acoustic=True,
    # Membrane / sound opening on the 3020's top face, ASSUMED 24 x 14 mm (ellipse). Measure it.
    membrane_u=24.0, membrane_v=14.0,
    sp_hole_d=2.2,          # through-holes in the cover over the membrane (vertical in print pose);
                            # 2.2 nominal prints at about 2.0-2.1 in PETG
    sp_hole_pitch=3.4,      # hex grid, 1.2 mm webs -> 19 holes = 72 mm2 = 27 % of the membrane ellipse
    sp_hole_edge=0.3,       # hole edge stays this far inside the membrane ellipse
    # Gasket: foam ring on the speaker's top face, 30 x 20 outer (= speaker), 3 mm band, seated in
    # the 0.8 mm pocket (which locates it) with a crush rib on the pocket floor.
    gasket_band=3.0,
    gasket_t=3.0,           # recommended foam thickness (closed-cell EVA/PE/neoprene); 3-4 mm
    gasket_rib_w=0.8,
    gasket_rib_h=0.6,       # rib bites 0.6 into the foam: 3.0 mm gap -> 2.4 mm at the rib
    # Cable pass-through: "lower" = in the lower box mouth, above the speaker; "upper" = in the
    # upper box mouth (7 cm away, needs a cable path between the two boxes); "repo" = unchanged.
    cable_exit="lower",
    cable_lower_dv=18.5,    # window centre above the lower box centre (box v 42.5 -> 61.0)
    cable_win=(16.0, 6.0),  # repo size: the plug end passes through
    cable_d=4.0,            # ASSUMED cable OD
    cable_pinch=0.4,        # strain-relief notch is cable_d - pinch wide
    cable_notch_len=6.0,    # notch length past the window's right end (toward +u, the USB side)
    plate_cable_margin=3.0, plate_cable_r=4.0,  # plate opening around window + notch
    # Flush-box screws: both 60 mm pairs per box (vertical and horizontal), same 3.8 mm hole / 7 mm
    # countersink. False = the repo's single pair along box_axis.
    box_holes_both=True,
    box_hole_keepout=2.0,   # plate material kept around a box countersink (duct, watermark, edges)
    # Sound duct in the wall plate: a cut-out under the hole field plus a duct down to the
    # plate's bottom edge. Between the cover's back face and the wall it is plate_t + plate_gap
    # (3.5 mm) high; it opens into the free gap below the plate and out at the unit's bottom edge.
    sound_field_margin=1.5,
    sound_duct_u=(55.0, 76.0),  # plate frame (box-fixed); clears the lower box screw at u 49 by 2.5 mm
    sound_duct_r=2.0,
    # Watermark debossed into the wall plate's FRONT face (toward the cover/device) = the top face in
    # print, so the recess floor faces up and nothing bridges. Reads correctly from above in the print
    # pose / from the device side. "" = off.
    watermark="tillmaessen.de",
    wm_depth=0.4,           # 2 layers at 0.2
    wm_size=6.8,            # font size; DejaVu Sans Bold cap height 5.5 mm, text 61.5 x 5.8 mm
    wm_font="/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    wm_pos=(23.5, 78.5),    # centre (u, v), plate frame: strip right of the left pegs/keyholes (u <= 17.5),
                            # left of the upper box opening (u >= 32), between peg bases v 66 / 132
    wm_vertical=True,       # runs along v, reading bottom -> top
)

# Per-speaker overrides (applied by build(speaker=...) before any hook= overrides). 3020 = the H
# defaults above. 3525: repo default size 35 x 25 and thickness 6.0 mm (case.py P); no pocket is
# needed for >= 3 mm air (cover inner face w -9.0, speaker top w -6.0), so the same 3 mm foam and
# 0.6 mm crush rib give the same 3.0 / 2.4 mm gaps.
SPEAKER_VARIANTS = {
    "3020": dict(),
    "3525": dict(speaker="3525", speaker_thickness=6.0, speaker_recess=0.0,
                 cover_offset=2.0,                   # speaker plug + mini cable were crushed: cover 2 mm further back
                 membrane_u=29.0, membrane_v=19.0,   # ASSUMED membrane ellipse
                 sp_hole_pitch=3.4,                  # 33 x 2.2 mm = 125 mm2 = 29 %
                 sound_duct_u=(55.0, 80.0)),         # 25 x 3.5 = 88 mm2
}


def derived_hook(h, p, d):
    t = math.tan
    r = math.radians
    proj = h["undercut"] + h["seat_gap"]  # hook projection beyond the arm's inner face
    tip_bot = d["back_w"] + h["tip_bottom_gap"]
    lead_rise = proj / t(r(h["lead_deg"]))
    ret_rise = proj * t(r(h["return_deg"]))
    hook_top = tip_bot + lead_rise + h["land"] + ret_rise  # at the arm's inner face
    ts = t(r(h["arm_slope_deg"]))
    L = (h["w_root"] - hook_top) / ts  # arm top meets the hook top at the tip
    k = dict(proj=proj, tip_bot=tip_bot, lead_rise=lead_rise, ret_rise=ret_rise,
             hook_top=hook_top, L=L, ts=ts, tr=t(r(h["root_slope_deg"])),
             arm_bot=p["cover_inner_w"] + h["arm_bottom_gap"],
             l_eff=L - h["hook_len"] / 2)
    # Window ceiling line (cover): matches the hook return face, + axial play.
    k["ceil"] = lambda dn: hook_top + h["w_play"] - dn * t(r(h["return_deg"]))  # dn = n - a_in
    k["post_top"] = k["ceil"](h["seat_gap"]) + h["bar_min"]
    return k


# ---------------------------------------------------------------------------------------------
# Geometry helpers in the local site frame.
# ---------------------------------------------------------------------------------------------

def site_frame(side, pos, direction, h, d, k):
    cu, cv = d["cav_u"], d["cav_v"]
    g0, sgn = {"L": (cu[0], 1), "R": (cu[1], -1), "B": (cv[0], 1), "T": (cv[1], -1)}[side]
    s_root = pos - direction * k["l_eff"]
    return dict(side=side, g0=g0, sgn=sgn, s_root=s_root, dir=direction,
                along_v=side in ("L", "R"))


def _g(f, n):
    return f["g0"] + f["sgn"] * n


def _s(f, x):
    return f["s_root"] + f["dir"] * x


def prism_xw(f, pts, n0, n1):
    """Polygon in local (x, w), extruded across n0..n1."""
    g_a, g_b = sorted((_g(f, n0), _g(f, n1)))
    q = [(_s(f, x), w) for x, w in pts]
    if f["along_v"]:  # (v, w) plane, extrude along u
        return cq.Workplane("YZ").polyline(q).close().extrude(g_b - g_a).translate((g_a, 0, 0))
    return cq.Workplane("XZ").polyline(q).close().extrude(-(g_b - g_a)).translate((0, g_a, 0))


def prism_nw(f, pts, x0, x1):
    """Polygon in local (n, w), extruded along x0..x1."""
    s_a, s_b = sorted((_s(f, x0), _s(f, x1)))
    q = [(_g(f, n), w) for n, w in pts]
    if f["along_v"]:  # (u, w) plane, extrude along v
        return cq.Workplane("XZ").polyline(q).close().extrude(-(s_b - s_a)).translate((0, s_a, 0))
    return cq.Workplane("YZ").polyline(q).close().extrude(s_b - s_a).translate((s_a, 0, 0))


def lbox(f, x0, x1, n0, n1, w0, w1):
    s_a, s_b = sorted((_s(f, x0), _s(f, x1)))
    g_a, g_b = sorted((_g(f, n0), _g(f, n1)))
    if f["along_v"]:
        return base.box(g_a, g_b, s_a, s_b, w0, w1)
    return base.box(s_a, s_b, g_a, g_b, w0, w1)


def lcyl_w(f, x, n, w0, w1, dia):
    s, g = _s(f, x), _g(f, n)
    u, v = (g, s) if f["along_v"] else (s, g)
    return base.cyl(u, v, w0, w1, dia)


# ---------------------------------------------------------------------------------------------
# Bezel side: slit/pocket, arm with hook, root block, lug notches.
# ---------------------------------------------------------------------------------------------

def lpoly_xn(f, pts, w0, w1):
    """Polygon in local (x, n), extruded along w from w0 to w1."""
    q = []
    for x, n in pts:
        s_, g_ = _s(f, x), _g(f, n)
        q.append((g_, s_) if f["along_v"] else (s_, g_))
    return cq.Workplane("XY").workplane(offset=w0).polyline(q).close().extrude(w1 - w0)


def arm_n_out(h, a_in, x, L):
    """Outer (wall-side) face of the arm: thickness tapers arm_h -> arm_h_tip from root to tip."""
    return a_in - (h["arm_h"] + (h["arm_h_tip"] - h["arm_h"]) * min(max(x / L, 0.0), 1.0))


def arm_solid(h, p, d, f, a_in):
    """The arm with its hook (and root block for cavity-side arms), in place."""
    k = derived_hook(h, p, d)
    L, ts, tr, hl = k["L"], k["ts"], k["tr"], h["hook_len"]
    n_in = a_in
    n_out0 = a_in - h["arm_h"]
    wr = h["w_root"]
    w0top = wr + (n_in - n_out0) * tr  # top at the root's outer face (highest point)
    # Side profile (x, w): bottom steps down in the hook zone; top falls along x at arm_slope.
    side_prof = [
        (0.0, k["arm_bot"]), (L - hl, k["arm_bot"]), (L - hl, k["tip_bot"]), (L, k["tip_bot"]),
        (L, w0top - L * ts), (0.0, w0top),
    ]
    body = prism_xw(f, side_prof, n_out0 - 0.01, n_in)
    # Across n: top falls toward the inside, w <= wr + (n_in - n) * tr.
    across = prism_nw(f, [(n_out0 - 0.02, -20.0), (n_in, -20.0), (n_in, wr), (n_out0 - 0.02, wr + (n_in - n_out0 + 0.02) * tr)],
                      -h["root_len"] - 1, L + 1)
    # The two sloped limits combined: w <= wr + (n_in - n)*tr - x*ts.
    body = body.intersect(across)
    # x-slope must hold at every n: cut with a plane through (x=0,n,w=wr+(n_in-n)tr) falling at ts.
    # Approximate exactly with a ruled solid: the plane w = wr + (n_in-n)*tr - x*ts.
    pl = _plane_cut(f, h, k, n_out0 - 0.02, n_in, -h["root_len"] - 1, L + 1, wr, n_in, tr, ts)
    body = body.intersect(pl)
    # Plan view (x, n): thickness taper.
    plan = lpoly_xn(f, [(0.0, n_in), (L + 0.01, n_in), (L + 0.01, arm_n_out(h, a_in, L, L)), (0.0, n_out0 - 0.01)],
                    -14.0, 6.0)
    body = body.intersect(plan)
    # Hook: (n, w) profile on the inner face, over the hook zone.
    hook = prism_nw(f, [
        (n_in - 0.05, k["tip_bot"]),
        (n_in + k["proj"], k["tip_bot"] + k["lead_rise"]),
        (n_in + k["proj"], k["tip_bot"] + k["lead_rise"] + h["land"]),
        (n_in - 0.05, k["hook_top"] + 0.05 * math.tan(math.radians(h["return_deg"]))),
    ], L - hl, L)
    body = body.union(hook)
    if a_in > 0.0:  # cavity-side arm: root block on the cavity wall, x < 0
        rb = lbox(f, -h["root_len"], 0.3, -0.3, n_in, k["arm_bot"], wr + n_in * tr + 0.5)
        rb = rb.intersect(prism_nw(f, [(-0.4, -20.0), (n_in, -20.0), (n_in, wr), (-0.4, wr + (n_in + 0.4) * tr)],
                                   -h["root_len"] - 1, 1.0))
        body = body.union(rb)
    return body


def _plane_cut(f, h, k, n0, n1, x0, x1, wr, n_in, tr, ts):
    """Solid below the plane w = wr + (n_in - n)*tr - x*ts over the box x0..x1, n0..n1."""
    pts = []
    for x in (x0, x1):
        for n in (n0, n1):
            pts.append((x, n, wr + (n_in - n) * tr - x * ts))
    lo = -20.0

    def P(x, n, w):
        s_, g_ = _s(f, x), _g(f, n)
        return cq.Vector(g_, s_, w) if f["along_v"] else cq.Vector(s_, g_, w)

    corners_top = [P(*q) for q in [pts[0], pts[1], pts[3], pts[2]]]
    corners_bot = [P(q[0], q[1], lo) for q in [pts[0], pts[1], pts[3], pts[2]]]
    faces = []
    faces.append(cq.Face.makeFromWires(cq.Wire.makePolygon(corners_top, close=True)))
    faces.append(cq.Face.makeFromWires(cq.Wire.makePolygon(corners_bot[::-1], close=True)))
    for i in range(4):
        j = (i + 1) % 4
        faces.append(cq.Face.makeFromWires(cq.Wire.makePolygon(
            [corners_bot[i], corners_bot[j], corners_top[j], corners_top[i]], close=True)))
    shell = cq.Shell.makeShell(faces)
    solid = cq.Solid.makeSolid(shell)
    if solid.Volume() < 0:
        solid = cq.Solid(solid.wrapped.Reversed())
    return cq.Workplane("XY").newObject([solid])


def pocket_solid(h, p, d, f, a_in):
    """Material removed from the bezel wall so the arm is free: arm envelope + slit + top gap."""
    k = derived_hook(h, p, d)
    hh = h["arm_h"]
    L, ts, tr = k["L"], k["ts"], k["tr"]
    n_out, n_in = a_in - hh, a_in
    n_back = n_out - h["defl_room"]
    gap = h["pocket_gap"]
    w0top = h["w_root"] + (n_in - n_out) * tr + gap  # arm top at its outer face + gap
    r = h["defl_room"] / 2
    x_end = L + gap
    pb = h["pocket_bottom_w"]
    prof = [(r, pb), (x_end, pb), (x_end, w0top - x_end * ts), (r, w0top - r * ts)]
    pk = prism_xw(f, prof, n_back, n_in)
    # Round end of the slit at the root (compression side), vertical axis -> printable.
    pk = pk.union(lcyl_w(f, r, n_back + r, pb, w0top, 2 * r + 0.06))
    # Arm envelope region between the slit and the inner face, from x = 0.
    pk = pk.union(prism_xw(f, [(r, pb), (x_end, pb), (x_end, w0top - x_end * ts), (r, w0top - r * ts)], n_out, n_in + 0.02))
    # Never cut past the cavity side of the wall (n > 0 is cavity anyway) or out of the shell.
    return pk


def lug_frame(u, d):
    # Top edge: local x along u (dir +1), n inward from the top cavity wall.
    return dict(side="T", g0=d["cav_v"][1], sgn=-1, s_root=u, dir=1, along_v=False)


def add_bezel_hooks(body, p, d):
    h = p["_hook"]
    k = derived_hook(h, p, d)
    for side, pos, direction in h["hooks"]:
        f = site_frame(side, pos, direction, h, d, k)
        a_in = h["a_in"][side]
        body = body.cut(pocket_solid(h, p, d, f, a_in))
        body = body.union(arm_solid(h, p, d, f, a_in))
    for u in h["lugs"]:
        f = lug_frame(u, d)
        half = h["lug_w"] / 2 + h["lug_side_clear"]
        notch = lbox(f, -half, half, -(h["lug_out"] + h["lug_tip_clear"]), 0.3,
                     d["back_w"] - 0.5, p["cover_inner_w"] + h["lug_notch_extra"])
        body = body.cut(notch)
    return body


# ---------------------------------------------------------------------------------------------
# Cover side: posts with windows, notches for the arm tips, lugs, speaker recess.
# ---------------------------------------------------------------------------------------------

def add_cover_hooks(plate, p, d):
    h = p["_hook"]
    k = derived_hook(h, p, d)
    L, hl = k["L"], h["hook_len"]
    cov_edge = p["cover_clear"]  # cover edge in n
    for side, pos, direction in h["hooks"]:
        f = site_frame(side, pos, direction, h, d, k)
        a_in = h["a_in"][side]
        n_po = a_in + h["seat_gap"]          # post outer face
        n_pi = n_po + h["post_t"]            # post inner face
        x0w, x1w = L - hl - h["seat_gap"], L + h["seat_gap"]  # window along x
        x0p, x1p = x0w - h["post_leg"], x1w + h["post_leg"]
        top = k["post_top"]
        post = lbox(f, x0p, x1p, max(n_po, cov_edge + 0.01) - 0.0, n_pi, p["cover_inner_w"] - 0.01, top)
        # lead-in chamfer on the top outer edge (upward-facing in the cover's print pose)
        c = h["post_chamfer"]
        post = post.cut(prism_nw(f, [(n_po - 0.05, top + 0.05), (n_po + c, top + 0.05), (n_po - 0.05, top - c - 0.05)], x0p - 1, x1p + 1))
        plate = plate.union(post)
        # notch through the plate from the cover edge to the post (arm tip + hook pass here)
        plate = plate.cut(lbox(f, x0w, x1w, -1.0, n_po, d["back_w"] - 0.5, p["cover_inner_w"] + 0.05))
        # window through the post, open at the back face, sloped ceiling = catch face
        win = prism_nw(f, [
            (n_po - 0.02, d["back_w"] - 0.5),
            (n_pi + 0.02, d["back_w"] - 0.5),
            (n_pi + 0.02, k["ceil"](n_pi + 0.02 - a_in)),
            (n_po - 0.02, k["ceil"](n_po - 0.02 - a_in)),
        ], x0w, x1w)
        plate = plate.cut(win)
    for u in h["lugs"]:
        f = lug_frame(u, d)
        lug = lbox(f, -h["lug_w"] / 2, h["lug_w"] / 2, -h["lug_out"], cov_edge + 0.5, d["back_w"], p["cover_inner_w"])
        plate = plate.union(lug)
    # Repo bug fix: case.py builds the speaker clips from cover_inner_w + 0.01, so they float
    # 0.01 mm above the cover (5 separate bodies in the STL). Fuse them with a 0.1 mm overlap.
    if h.get("fuse_speaker_clips", True):
        lu, wv = base.speaker_dims(p)
        cuu, cvv = p["speaker_centre"]
        hu, hv = lu / 2 + p["speaker_clear"], wv / 2 + p["speaker_clear"]
        t, ln = p["speaker_clip_t"], p["speaker_clip_len"]
        w0, w1 = p["cover_inner_w"] - 0.05, p["cover_inner_w"] + 0.05
        for su in (-1, 1):
            for sv in (-1, 1):
                cu0, cv0 = cuu + su * hu, cvv + sv * hv
                ua, ub = sorted((cu0 - su * ln, cu0 + su * t))
                va, vb = sorted((cv0, cv0 + sv * t))
                plate = plate.union(base.box(ua, ub, va, vb, w0, w1))
                ua, ub = sorted((cu0, cu0 + su * t))
                va, vb = sorted((cv0 - sv * ln, cv0 + sv * t))
                plate = plate.union(base.box(ua, ub, va, vb, w0, w1))
    # Speaker recess (membrane side), upward-facing in the print pose.
    if h["speaker_recess"] > 0:
        lu, wv = base.speaker_dims(p)
        cu_, cv_ = p["speaker_centre"]
        m = h["speaker_recess_margin"]
        plate = plate.cut(base.box(cu_ - lu / 2 - m, cu_ + lu / 2 + m, cv_ - wv / 2 - m, cv_ + wv / 2 + m,
                                   p["cover_inner_w"] - h["speaker_recess"], p["cover_inner_w"] + 0.01))
    return plate


# ---------------------------------------------------------------------------------------------
# Speaker sound path, gasket seat, cable pass-through (cover) and sound duct (wall plate).
# ---------------------------------------------------------------------------------------------

def speaker_holes(p):
    """Centres of the sound holes: hex grid on the speaker centre, clipped to the membrane ellipse."""
    h = p["_hook"]
    cu, cv = p["speaker_centre"]
    d_, px = h["sp_hole_d"], h["sp_hole_pitch"]
    py = px * math.sqrt(3) / 2
    a = h["membrane_u"] / 2 - d_ / 2 - h["sp_hole_edge"]
    b = h["membrane_v"] / 2 - d_ / 2 - h["sp_hole_edge"]
    pts = []
    for j in range(-20, 21):
        for i in range(-20, 21):
            du = i * px + (px / 2 if j % 2 else 0.0)
            dv = j * py
            if (du / a) ** 2 + (dv / b) ** 2 <= 1.0 + 1e-9:
                pts.append((cu + du, cv + dv))
    return pts


def acoustic_numbers(p):
    h = p["_hook"]
    holes = speaker_holes(p)
    a_mem = math.pi / 4 * h["membrane_u"] * h["membrane_v"]
    a_open = len(holes) * math.pi / 4 * h["sp_hole_d"] ** 2
    return dict(holes=len(holes), membrane_mm2=a_mem, open_mm2=a_open, ratio=a_open / a_mem,
                duct_mm2=(h["sound_duct_u"][1] - h["sound_duct_u"][0]) * (p["plate_t"] + p["plate_gap"]))


def cable_window_pos(p, h):
    if h["cable_exit"] == "lower":
        bu, bv = p["boxes"][0]
        return (bu, bv + h["cable_lower_dv"], *h["cable_win"])
    if h["cable_exit"] == "upper":
        bu, bv = p["boxes"][-1]
        return (bu, bv, *h["cable_win"])
    return p["cable_window"]


def cable_notch(p, d, w0, w1):
    h = p["_hook"]
    cwu, cwv, sw, sh = p["cable_window"]
    nw = h["cable_d"] - h["cable_pinch"]
    u0 = cwu + sw / 2 - 1.0
    u1 = cwu + sw / 2 + h["cable_notch_len"] - nw / 2
    return base.slot(u0, cwv, u1, cwv, w0, w1, nw)


def add_cover_acoustics(plate, p, d):
    h = p["_hook"]
    if not h.get("acoustic", True):
        return plate
    w_b, w_in = d["back_w"], p["cover_inner_w"]
    # Strain-relief notch next to the cable window: pass the plug through the window, then push
    # the cable sideways into the notch (cable_d - pinch wide), vertical walls in print pose.
    if h["cable_exit"] != "repo":
        plate = plate.cut(cable_notch(p, d, w_b - 0.1, w_in + 0.1))
    # Sound holes straight through the pocket floor over the membrane.
    for u, v in speaker_holes(p):
        plate = plate.cut(base.cyl(u, v, w_b - 0.1, w_in + 0.1, h["sp_hole_d"]))
    # Gasket crush rib on the pocket floor, on the gasket band's centre line (rounded rectangle).
    lu, wv = base.speaker_dims(p)
    cu, cv = p["speaker_centre"]
    band, rw = h["gasket_band"], h["gasket_rib_w"]
    floor = w_in - h["speaker_recess"]
    # With the cover moved back the speaker top is cover_offset further from the cover: a raised seat
    # ring (the gasket band, vertical walls) brings the crush rib back to the same 3.0 / 2.4 mm gap.
    ped = h["cover_offset"]
    if ped > 0:
        ring = base.box(cu - lu / 2, cu + lu / 2, cv - wv / 2, cv + wv / 2, floor - 0.05, floor + ped + 0.05, 2.0)
        ring = ring.cut(base.box(cu - lu / 2 + band, cu + lu / 2 - band, cv - wv / 2 + band, cv + wv / 2 - band,
                                 floor - 0.1, floor + ped + 0.1))
        plate = plate.union(ring)
        floor = floor + ped
    ou, ov = lu / 2 - band / 2 + rw / 2, wv / 2 - band / 2 + rw / 2
    iu, iv = ou - rw, ov - rw
    rib = base.box(cu - ou, cu + ou, cv - ov, cv + ov, floor - 0.05, floor + h["gasket_rib_h"], 1.5 + rw / 2)
    rib = rib.cut(base.box(cu - iu, cu + iu, cv - iv, cv + iv, floor - 0.1, floor + h["gasket_rib_h"] + 0.1, 1.5 - rw / 2))
    return plate.union(rib)


_orig_box_holes = base.box_holes


def _box_holes(p):
    """Box screws: with box_holes_both, a pair on each axis (4 per box); plugs as in the repo."""
    screws, plugs = _orig_box_holes(p)
    if not p.get("_hook", {}).get("box_holes_both", False):
        return screws, plugs
    half = p["box_screw_pitch"] / 2
    out = []
    for bu, bv in p["boxes"]:
        out += [(bu, bv - half), (bu, bv + half), (bu - half, bv), (bu + half, bv)]
    return out, plugs


base.box_holes = _box_holes


def plate_sound_cut(p, d, w0, w1):
    """Cut-out through the wall plate: under the hole field + duct to the plate's bottom edge."""
    h = p["_hook"]
    holes = speaker_holes(p)
    m = h["sound_field_margin"] + h["sp_hole_d"] / 2
    u0 = min(u for u, _ in holes) - m
    u1 = max(u for u, _ in holes) + m
    v0 = min(v for _, v in holes) - m
    v1 = max(v for _, v in holes) + m
    r = h["sound_duct_r"]
    field = base.box(u0, u1, v0, v1, w0, w1, r)
    du0, du1 = h["sound_duct_u"]
    duct = base.box(du0, du1, p["plate_v"][0] - 5.0, (v0 + v1) / 2, w0, w1, r)
    # Plate material stays around every box countersink (they sit beside the duct).
    if h.get("box_holes_both"):
        screws, _ = base.box_holes(p)
        for su, sv in screws:
            duct = duct.cut(base.cyl(su, sv, w0 - 1, w1 + 1, p["box_csk_d"] + 2 * h["box_hole_keepout"]))
    return field.union(duct), (u0, u1, v0, v1)


def make_plate_hooks(p, d):
    plate = base.make_plate(p, d)
    h = p["_hook"]
    if not h.get("acoustic", True) or h["cable_exit"] == "repo":
        return add_watermark(plate, p, d)
    w_f, w_b = d["plate_front_w"], d["plate_back_w"]
    # Close the repo's 34 mm opening over the lower box (it lies under the speaker) ...
    bu, bv = p["boxes"][0]
    plate = plate.union(base.cyl(bu, bv, w_b, w_f, p["plate_opening_d"] + 0.02))
    # ... open only what the cable needs (window + notch + margin) if the cable comes from there ...
    if h["cable_exit"] == "lower":
        cwu, cwv, sw, sh = p["cable_window"]
        mg = h["plate_cable_margin"]
        u0, u1 = cwu - sw / 2 - mg, cwu + sw / 2 + h["cable_notch_len"] + mg
        plate = plate.cut(base.box(u0, u1, cwv - sh / 2 - mg, cwv + sh / 2 + mg, w_b - 0.1, w_f + 0.1, h["plate_cable_r"]))
    # ... and cut the sound duct.
    cut, _ = plate_sound_cut(p, d, w_b - 0.1, w_f + 0.1)
    plate = plate.cut(cut)
    return add_watermark(plate, p, d)


def watermark_solid(p, d, extra=0.1):
    """Text solid from just outside the plate's front (print top) face to wm_depth into the plate."""
    h = p["_hook"]
    w_f = d["plate_front_w"]
    u, v = h["wm_pos"]
    # Normal +w points at a viewer on the device side (= above in print); xDir = reading direction.
    xdir = (0, 1, 0) if h["wm_vertical"] else (1, 0, 0)
    pl = cq.Plane(origin=(u, v, w_f + extra), xDir=xdir, normal=(0, 0, 1))
    return cq.Workplane(pl).text(h["watermark"], h["wm_size"], -(h["wm_depth"] + extra), fontPath=h["wm_font"],
                                 halign="center", valign="center", combine=False)


def add_watermark(plate, p, d):
    if not p["_hook"].get("watermark"):
        return plate
    return plate.cut(watermark_solid(p, d))


# Hook the new join into the unchanged base module.
_orig_bezel_join, _orig_cover_join, _orig_place = base.add_bezel_join, base.add_cover_join, base.place_board


def _bezel_join(body, p, d):
    return add_bezel_hooks(body, p, d) if p.get("join") == "hook" else _orig_bezel_join(body, p, d)


def _cover_join(plate, p, d):
    if p.get("join") != "hook":
        return _orig_cover_join(plate, p, d)
    return add_cover_acoustics(add_cover_hooks(plate, p, d), p, d)


def _place(p, du, dv):
    q = _orig_place(p, du, dv)
    if "_hook" in q:
        h = dict(q["_hook"])
        h["hooks"] = [(s, pos + (dv if s in ("L", "R") else du), dr) for s, pos, dr in h["hooks"]]
        h["lugs"] = [u + du for u in h["lugs"]]
        q["_hook"] = h
    return q


_orig_sites = base.join_sites


def _sites(p):
    return [(s, pos) for s, pos, _ in p["_hook"]["hooks"]] if p.get("join") == "hook" else _orig_sites(p)


base.add_bezel_join, base.add_cover_join, base.place_board = _bezel_join, _cover_join, _place
base.join_sites = _sites


def build(front="symmetric", boxes="double", box_align="center", hook=None, speaker="3020"):
    h = dict(H, **SPEAKER_VARIANTS[speaker])
    h.update(hook or {})
    off = h["cover_offset"]
    h["w_root"] = h["w_root"] - off
    h["pocket_bottom_w"] = h["pocket_bottom_w"] - off
    p = dict(base.P, speaker=h["speaker"], speaker_thickness=h["speaker_thickness"], front=front, join="hook",
             cover_inner_w=base.P["cover_inner_w"] - off)
    p["snaps"], p["tongues"] = [], []
    p["_hook"] = h
    p = base.apply_layout(p, boxes, None, None, box_align)
    if h.get("acoustic", True):
        p["cable_window"] = cable_window_pos(p, h)
    d = base.derived(p)
    p = base.place_board(p, d["board_du"], d["board_dv"])
    parts = {"bezel": base.make_bezel(p, d), "back_cover": base.make_cover(p, d), "plate": make_plate_hooks(p, d)}
    return p, d, parts


# ---------------------------------------------------------------------------------------------
# Strain / force (beam model of the actual arm profile + Bayer handbook factors).
# ---------------------------------------------------------------------------------------------

def strain_report(h, p, d):
    """Beam model of the real arm: height b(x) from the sloped top, thickness h(x) tapered.

    Tip load P at the hook centre (l = l_eff). Deflection y = P * int (l-x)^2 / (E I(x)) dx,
    I = b h^3 / 12; strain eps(x) = M c / (E I) = 6 P (l-x) / (E b h^2). P is chosen so that y
    equals the undercut (the deflection needed to pass the post).
    """
    k = derived_hook(h, p, d)
    l, y, E, L = k["l_eff"], h["undercut"], h["E"], k["L"]
    N = 4000
    comp, smax, xmax = 0.0, 0.0, 0.0
    for i in range(N):
        x = (i + 0.5) * l / N
        hh = h["arm_h"] + (h["arm_h_tip"] - h["arm_h"]) * x / L
        top = h["w_root"] + hh / 2 * k["tr"] - x * k["ts"]  # top at mid-thickness
        bot = k["tip_bot"] if x >= L - h["hook_len"] else k["arm_bot"]
        b = top - bot
        I = b * hh ** 3 / 12
        comp += (l - x) ** 2 / (E * I) * (l / N)
        c = 6 * (l - x) / (E * b * hh ** 2)
        if c > smax:
            smax, xmax = c, x
    P = y / comp  # N
    eps = P * smax
    tl, tr_ = math.tan(math.radians(h["lead_deg"])), math.tan(math.radians(90 - h["return_deg"]))
    mu = h["mu"]
    W_in = P * (mu + tl) / (1 - mu * tl)
    W_out = P * (mu + tr_) / (1 - mu * tr_) if mu * tr_ < 1 else float("inf")
    hr = h["arm_h"]
    eps_allow = 0.6 * 0.7 * h["eps_yield"]  # 60 % (repeated use) of the one-shot 70 % of yield strain
    return dict(L=L, l=l, h=hr, h_tip=h["arm_h_tip"], y=y, P=P, eps=eps, x_eps_max=xmax,
                eps_bayer_rect=y * hr / (0.67 * l ** 2), eps_bayer_C=y * hr / (0.86 * l ** 2),
                eps_bayer_B=y * hr / (1.09 * l ** 2), eps_allow=eps_allow,
                W_in=W_in, W_out=W_out, alpha_lead=h["lead_deg"], alpha_ret=90 - h["return_deg"],
                b_root=h["w_root"] + hr / 2 * k["tr"] - k["arm_bot"],
                b_load=h["w_root"] + hr / 2 * k["tr"] - l * k["ts"] - k["tip_bot"])


# ---------------------------------------------------------------------------------------------
# Checks: the repo's generic fit checks (board, speaker, plug, plate, hanging) plus hook checks.
# ---------------------------------------------------------------------------------------------

def run_checks(parts, p, d):
    ov, vol, box = base.overlap, base.volume, base.box
    board, speaker, plug = base.make_board(p, d), base.make_speaker(p), base.make_plug(p)
    h = p["_hook"]
    k = derived_hook(h, p, d)
    ok = True

    def rep(name, good, detail):
        nonlocal ok
        ok = ok and good
        print(f"  {'ok' if good else 'PROBLEM':9s} {name}: {detail}")

    def zero(name, a, b, tol=0.5):
        v = ov(a, b)
        rep(name, v <= tol, f"overlap {v:.2f} mm3")

    print("fit checks")
    ok = base.layout_checks(p, d) and ok
    for n in ("bezel", "back_cover", "plate"):
        zero(f"{n} / board", parts[n], board)
        zero(f"{n} / speaker {p['speaker']} ({h['speaker_thickness']} mm)", parts[n], speaker)
        zero(f"{n} / USB-C plug", parts[n], plug)
    zero("back_cover / bezel (assembled)", parts["back_cover"], parts["bezel"], tol=0.05)
    zero("plate / back_cover", parts["plate"], parts["back_cover"])
    zero("plate / bezel", parts["plate"], parts["bezel"])
    lu, wv = base.speaker_dims(p)
    cu_, cv_ = p["speaker_centre"]
    gap = -h["speaker_thickness"] - p["cover_inner_w"] + h["speaker_recess"]
    # Air column over the membrane. With acoustic=True only the gasket's inner opening must stay
    # free: the band outside it is the gasket seat (crush rib on the pocket floor).
    bnd = h["gasket_band"] if h.get("acoustic", True) else 0.0
    above = box(cu_ - lu / 2 + bnd, cu_ + lu / 2 - bnd, cv_ - wv / 2 + bnd, cv_ + wv / 2 - bnd,
                p["cover_inner_w"] - h["speaker_recess"], -h["speaker_thickness"])
    zero("air over the speaker membrane (inside the gasket) / back cover", above, parts["back_cover"])
    print(f"            membrane to cover: {gap:.1f} mm of air (recess {h['speaker_recess']} mm)")
    for kk in (0.0, 1.5, 3.0, 4.5, p["keyhole_travel"]):
        mp = parts["plate"].translate((0, -kk, 0))
        a, b = ov(mp, parts["back_cover"]), ov(mp, board)
        rep(f"hang, plate {kk:.1f} mm below hung", a <= 0.5 and b <= 0.5, f"cover {a:.2f}, board {b:.2f} mm3")

    if h.get("acoustic", True):
        ok = acoustic_checks(parts, p, d, rep) and ok
    ok = clearance_checks(parts, p, d, board, rep) and ok
    ok = box_hole_checks_ok(parts, p, d, rep) and ok

    # Hook engagement: each hook must sit inside its window (overlap with a cover WITHOUT
    # windows > 0) and clear the real cover (checked above).
    plain = dict(p)
    plain["_hook"] = dict(h, hooks=[], lugs=[])
    plain_cover = base.make_cover(plain, d)
    plain_bezel = base.make_bezel(plain, d)
    for side, pos, dr in h["hooks"]:
        f = site_frame(side, pos, dr, h, d, k)
        a_in = h["a_in"][side]
        arm = arm_solid(h, p, d, f, a_in)
        hook_zone = lbox(f, k["L"] - h["hook_len"], k["L"], a_in, a_in + 2.0, d["back_w"], p["cover_inner_w"] + 3.0)
        eng = ov(arm.intersect(hook_zone), plain_cover)
        # deflected arm (rigidly moved outward by the undercut) must fit in its slit
        # Deflected shape of an end-loaded cantilever, applied piecewise to arm segments.
        sgn = -f["sgn"]  # outward = -inward
        bez_wo = parts["bezel"].cut(arm)
        coll = 0.0
        l_e = k["l_eff"]
        edges = [1.5, 3.0, 4.5, 6.0, 7.5, k["L"] + 0.01]
        for xa, xb in zip(edges[:-1], edges[1:]):
            t_ = min(xb / l_e, 1.0)
            defl = h["undercut"] * t_ * t_ * (3 - t_) / 2 * 1.05
            seg = arm.intersect(lbox(f, xa, xb, a_in - 5, a_in + 3, -20, 10))
            dv = (sgn * defl, 0, 0) if f["along_v"] else (0, sgn * defl, 0)
            coll += ov(seg.translate(dv), bez_wo)
        # the arm must be fused to the bezel (root)
        fused = ov(arm, parts["bezel"]) / max(vol(arm), 1e-6)
        rep(f"hook {side}@{pos:.1f}", eng > 1.0 and coll < 0.3 and fused > 0.98,
            f"catch {eng:.1f} mm3 into a plain cover, deflected arm vs bezel {coll:.2f} mm3, fused {fused:.0%}")
    # Insertion sweep: with the cover pulled back k mm, any cover/bezel clash must be at the hooks.
    zones = None
    for side, pos, dr in h["hooks"]:
        f = site_frame(side, pos, dr, h, d, k)
        a_in = h["a_in"][side]
        z = lbox(f, k["L"] - h["hook_len"] - 2.5, k["L"] + 2.5, a_in - 2.5, a_in + h["post_t"] + 1.0, -20, 10)
        zones = z if zones is None else zones.union(z)
    for kk in (0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 4.0):
        c = parts["back_cover"].translate((0, 0, -kk))
        clash = c.intersect(parts["bezel"])
        tot = vol(clash)
        outside = vol(clash.cut(zones)) if tot > 0 else 0.0
        rep(f"insertion, cover {kk:.1f} mm out", outside < 0.05, f"clash {tot:.2f} mm3, outside hook zones {outside:.3f} mm3")
    v = ov(plain_cover, parts["bezel"])
    rep("control: hooks vs cover without windows", v > 1.0, f"overlap {v:.2f} mm3 (must be > 0)")
    v = ov(parts["back_cover"], plain_bezel)
    print(f"  info      cover vs bezel without notches/arms: {v:.2f} mm3 (lugs + posts need the notches)")
    v = ov(parts["bezel"], board.translate((1.5, 0, 0)))
    rep("control: bezel / board moved 1.5 mm", v > 0.5, f"overlap {v:.2f} mm3 (must be > 0)")
    return ok


def box_hole_checks_ok(parts, p, d, rep0):
    state = {"ok": True}

    def rep(name, good, detail):
        state["ok"] = state["ok"] and good
        rep0(name, good, detail)

    print("flush-box screw holes")
    box_hole_checks(parts, p, d, rep)
    return state["ok"]


def clearance_checks(parts, p, d, board, rep0):
    """Free height between the board's back side and the cover's inner face."""
    state = {"ok": True}

    def rep(name, good, detail):
        state["ok"] = state["ok"] and good
        rep0(name, good, detail)

    h = p["_hook"]
    data = json.loads((REPO_CASE / "board_7b.json").read_text())
    tops = [base.board_to_unit(b)[4] for b in data["keepout_boxes"]["boxes"]]
    tall = min(tops)  # most negative w = tallest part behind the PCB
    inner = p["cover_inner_w"]
    free_tall = tall - inner
    base_free = free_tall - h["cover_offset"]
    plug_w0 = p["plug_w"][0]
    st = p["standoff_top_w"]
    print("clearance behind the board")
    rep("free height over the tallest board part", free_tall >= (4.0 if h["cover_offset"] > 0 else 2.5),
        f"cover inner face w {inner:.1f}, tallest modelled part at w {tall:.1f}: {free_tall:.1f} mm free "
        f"(was {base_free:.1f} mm with the repo layout, +{h['cover_offset']:.1f} mm)")
    rep("free height over the USB-C plug model", (plug_w0 - inner) >= (4.0 if h["cover_offset"] > 0 else 0.0),
        f"plug modelled to w {plug_w0:.1f}: {plug_w0 - inner:.1f} mm free (was {plug_w0 - inner - h['cover_offset']:.1f} mm)")
    rep("board screws: standoff pad height", True,
        f"pads {st - inner:.1f} mm tall (was {st - inner - h['cover_offset']:.1f}); cover {p['cover_t']} mm + pad = {p['cover_t'] + st - inner:.1f} mm "
        f"of plastic under the screw head -> M2.5 x {10 if h['cover_offset'] > 0 else 8}")
    return state["ok"]


def box_hole_gap(p, shape):
    """Smallest distance from any box countersink (wide end) to a solid, in plan."""
    screws, _ = base.box_holes(p)
    sh = shape.val() if hasattr(shape, "val") else shape
    return min(sh.distance(base.cyl(su, sv, 0.0, 1.0, p["box_csk_d"]).val()) for su, sv in screws)


def box_hole_checks(parts, p, d, rep):
    """The flush-box screw holes (both axes) against everything else on the plate."""
    h = p["_hook"]
    screws, plugs = base.box_holes(p)
    rc = p["box_csk_d"] / 2
    nb = len(p["boxes"])
    rep("box screw holes per box", len(screws) == nb * (4 if h.get("box_holes_both") else 2),
        f"{len(screws)} holes for {nb} boxes ({len(screws) // nb} per box, pitch {p['box_screw_pitch']:.0f} mm, "
        f"{p['box_hole_d']} mm hole, {p['box_csk_d']:.0f} mm countersink)")
    pu, pv = p["plate_u"], p["plate_v"]
    edge = min(min(su - pu[0], pu[1] - su, sv - pv[0], pv[1] - sv) - rc for su, sv in screws)
    rep("box screws vs plate edge", edge >= 2.0, f"{edge:.1f} mm of plate between countersink and edge (>= 2)")
    hp = p["peg_head_d"] / 2
    gp = min(math.dist(g, q) - hp - rc for g in p["pegs"] for q in screws)
    rep("box screws vs pegs", gp >= 2.0, f"{gp:.1f} mm between peg head and countersink (keyholes are in the cover, not the plate)")
    ro = p["plate_opening_d"] / 2
    go = min(math.dist(b, q) - ro - rc for b in p["boxes"] for q in screws)
    rep("box screws vs box openings", go >= 2.0, f"{go:.1f} mm between the 34 mm openings and the nearest countersink")
    gs = min(math.dist(a, b) - 2 * rc for i, a in enumerate(screws) for b in screws[i + 1:])
    rep("box screws vs each other", gs >= 2.0, f"{gs:.1f} mm between neighbouring countersinks")
    cwu, cwv, sw, sh_ = p["cable_window"]
    if h["cable_exit"] == "lower":
        mg = h["plate_cable_margin"]
        u0, u1 = cwu - sw / 2 - mg, cwu + sw / 2 + h["cable_notch_len"] + mg
        cab = base.box(u0, u1, cwv - sh_ / 2 - mg, cwv + sh_ / 2 + mg, 0.0, 1.0, h["plate_cable_r"])
        rep("box screws vs cable opening", box_hole_gap(p, cab) >= 2.0 - 1e-6,
            f"{box_hole_gap(p, cab):.1f} mm between the cable opening (u {u0:.1f}-{u1:.1f}) and the nearest countersink")
    if h.get("watermark"):
        wm = watermark_solid(p, d)
        g = box_hole_gap(p, cq.Compound.makeCompound(wm.vals()))
        rep("box screws vs watermark", g >= 2.0 - 1e-6, f"{g:.1f} mm between the text and the nearest countersink")
    cut_sh, _ = plate_sound_cut(p, d, 0.0, 1.0)
    g = box_hole_gap(p, cut_sh)
    rep("box screws vs sound field / duct", g >= 2.0 - 1e-6, f"{g:.1f} mm")
    # holes must really be open in the plate, and the plate must hold the screw head: solid ring around each hole
    for su, sv in screws:
        ring = base.cyl(su, sv, d["plate_back_w"], d["plate_front_w"], p["box_csk_d"] + 2 * 2.0).cut(
            base.cyl(su, sv, d["plate_back_w"] - 1, d["plate_front_w"] + 1, p["box_csk_d"]))
        solid = ov_ratio(ring, parts["plate"])
        hole = base.overlap(base.cyl(su, sv, d["plate_back_w"], d["plate_front_w"] - 1.5, p["box_hole_d"] - 0.2), parts["plate"])
        rep(f"box screw hole ({su:.1f}, {sv:.1f})", solid > 0.97 and hole < 1e-3,
            f"through-hole free, plate solid in the 2 mm ring around the countersink {solid:.1%}")


def ov_ratio(a, b):
    return base.overlap(a, b) / max(base.volume(a), 1e-9)


def acoustic_checks(parts, p, d, rep):
    """Sound path, gasket seat and cable path (geometry, not acoustics)."""
    ov, box, cyl = base.overlap, base.box, base.cyl
    h = p["_hook"]
    a = acoustic_numbers(p)
    print("acoustics / cable")
    rep("sound holes", 0.25 <= a["ratio"] <= 0.30,
        f"{a['holes']} x {h['sp_hole_d']} mm = {a['open_mm2']:.1f} mm2 open = {a['ratio']:.0%} of the "
        f"{h['membrane_u']:.0f} x {h['membrane_v']:.0f} mm membrane ellipse ({a['membrane_mm2']:.0f} mm2)")
    # The plate must not cover any hole (hung position): hole column from the cover to the wall.
    cols = None
    for u, v in speaker_holes(p):
        c = cyl(u, v, d["plate_back_w"] - 0.5, d["back_w"] + 0.05, h["sp_hole_d"])
        cols = c if cols is None else cols.union(c)
    rep("wall plate vs sound holes", ov(cols, parts["plate"]) < 1e-3, f"overlap {ov(cols, parts['plate']):.3f} mm3")
    _, (fu0, fu1, fv0, fv1) = plate_sound_cut(p, d, 0, 1)
    du0, du1 = h["sound_duct_u"]
    pv0 = p["plate_v"][0]
    rep("sound duct exit", pv0 > d["cover_v"][0] + 5,
        f"duct u {du0:.1f}-{du1:.1f}, {du1 - du0:.0f} x {p['plate_t'] + p['plate_gap']:.1f} mm = {a['duct_mm2']:.0f} mm2, "
        f"from the field (v {fv0:.1f}-{fv1:.1f}) to the plate edge v {pv0:.1f}, then {pv0 - d['out_v'][0]:.1f} mm of free gap to the unit's bottom edge")
    cut_sh, _ = plate_sound_cut(p, d, 0.0, 1.0)
    gap_scr = box_hole_gap(p, cut_sh)
    rep("duct / sound field vs box screws", gap_scr >= 2.0 - 1e-6,
        f"{gap_scr:.1f} mm of plate between the duct or sound field and the nearest box screw countersink "
        f"(duct u {du0:.0f}-{du1:.0f}, notched round each countersink)")
    lu, wv = base.speaker_dims(p)
    cu, cv = p["speaker_centre"]
    cwu, cwv, sw, sh = p["cable_window"]
    ext = p["speaker_clear"] + p["speaker_clip_t"]
    spk = (cu - lu / 2 - ext, cu + lu / 2 + ext, cv - wv / 2 - ext, cv + wv / 2 + ext)
    win = (cwu - sw / 2, cwu + sw / 2 + (h["cable_notch_len"] if h["cable_exit"] != "repo" else 0), cwv - sh / 2, cwv + sh / 2)
    sep_v = max(win[2] - spk[3], spk[2] - win[3])
    sep_u = max(win[0] - spk[1], spk[0] - win[1])
    sep = max(sep_u, sep_v)
    cc = math.hypot(cwu - cu, cwv - cv)
    gas = (cu - lu / 2, cu + lu / 2, cv - wv / 2, cv + wv / 2)
    sep_g = max(win[2] - gas[3], gas[2] - win[3], win[0] - gas[1], gas[0] - win[1])
    rep("cable window away from the speaker", sep >= 2.0 and sep_g >= 3.0,
        f"window centre ({cwu:.1f}, {cwv:.1f}), {cc:.1f} mm from the membrane centre, {sep:.1f} mm from the speaker clips, "
        f"{sep_g:.1f} mm outside the gasket")
    # Cable path through the plate: window + notch column must be free of plate material.
    col = box(cwu - sw / 2, cwu + sw / 2, cwv - sh / 2, cwv + sh / 2, d["plate_back_w"] - 0.5, d["back_w"] + 0.05)
    if h["cable_exit"] != "repo":
        col = col.union(cable_notch(p, d, d["plate_back_w"] - 0.5, d["back_w"] + 0.05))
    v = ov(col, parts["plate"])
    rep("cable path through the wall plate", v < 1e-3, f"window/notch column vs plate {v:.3f} mm3")
    if h["cable_exit"] == "lower":
        mg = h["plate_cable_margin"]
        gap = (cwv - sh / 2 - mg) - fv1
        rep("plate web between sound field and cable opening", gap >= 2.0, f"{gap:.1f} mm")
    if h.get("watermark"):
        wm = watermark_solid(p, d)
        bb = wm.val().BoundingBox() if len(wm.vals()) == 1 else cq.Compound.makeCompound(wm.vals()).BoundingBox()
        mg = 2.0
        w_b, w_f = d["plate_back_w"], d["plate_front_w"]
        zone = box(bb.xmin - mg, bb.xmax + mg, bb.ymin - mg, bb.ymax + mg, w_b + 0.01, w_f - 0.01)
        plain = dict(p)
        plain["_hook"] = dict(h, watermark="")
        solid = ov(zone, make_plate_hooks(plain, d)) / base.volume(zone)
        depth = ov(zone, parts["plate"]) / base.volume(zone)
        # Nothing stands on the front face in the zone (pegs and their base cones) ...
        above = box(bb.xmin - mg, bb.xmax + mg, bb.ymin - mg, bb.ymax + mg, w_f + 0.01, p["cover_inner_w"])
        pegs_in = ov(above, parts["plate"])
        # ... and the cover over it is solid in the hung position (no keyhole, window or hole above it).
        cov_col = box(bb.xmin - mg, bb.xmax + mg, bb.ymin - mg, bb.ymax + mg, d["back_w"] + 0.01, p["cover_inner_w"] - 0.01)
        cov_solid = ov(cov_col, parts["back_cover"]) / base.volume(cov_col)
        floor_w = w_f - h["wm_depth"]
        rep("watermark on solid plate (front = print top face)",
            solid > 0.999 and pegs_in < 1e-3 and cov_solid > 0.999 and bb.zmax >= w_f + 0.05 and abs(bb.zmin - floor_w) < 0.01,
            f"'{h['watermark']}' {bb.xlen:.1f} x {bb.ylen:.1f} mm at u {bb.xmin:.1f}-{bb.xmax:.1f}, v {bb.ymin:.1f}-{bb.ymax:.1f}, "
            f"{h['wm_depth']} deep from the front face (floor w {floor_w:.1f}); zone +{mg:.0f} mm: {solid:.1%} solid plate, "
            f"pegs in zone {pegs_in:.3f} mm3, cover over it {cov_solid:.1%} solid (no keyholes); plate there {depth:.1%} after the deboss")
    floor = p["cover_inner_w"] - h["speaker_recess"] + h["cover_offset"]
    print(f"            gasket: foam ring {lu:.0f} x {wv:.0f} outer, {h['gasket_band']:.0f} mm band, "
          f"gap speaker top to pocket floor {-h['speaker_thickness'] - floor:.1f} mm, "
          f"{-h['speaker_thickness'] - floor - h['gasket_rib_h']:.1f} mm at the rib")
    return True


def to_print_pose(name, shape):
    return base.to_print_pose(name, shape, None)


def export(shape, path, step=True):
    base.export(shape, path, step=step)


def site_box(p, d, side_pos, margin_x=(6.0, 4.0), n_range=(-8.0, 7.0), w_range=(-12.0, 4.0)):
    off = p["_hook"].get("cover_offset", 0.0)
    w_range = (w_range[0] - off, w_range[1])
    """Box around one hook site in the unit frame (for coupons and sections)."""
    h = p["_hook"]
    k = derived_hook(h, p, d)
    side, pos, dr = side_pos
    f = site_frame(side, pos, dr, h, d, k)
    x0 = -h["root_len"] - margin_x[0]
    x1 = k["L"] + h["post_leg"] + margin_x[1]
    return lbox(f, x0, x1, n_range[0], n_range[1], *w_range), f


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--front", choices=("symmetric", "asymmetric"), default="symmetric")
    ap.add_argument("--boxes", choices=("single", "double"), default="double")
    ap.add_argument("--box-align", choices=("left", "center"), default="center")
    ap.add_argument("--arm-h", type=float, default=H["arm_h"])
    ap.add_argument("--speaker", choices=sorted(SPEAKER_VARIANTS), default="3020")
    ap.add_argument("--cover-offset", type=float, default=None, help="move the back cover this far back (default: per speaker variant)")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--out", default=str(HERE / "out"))
    ap.add_argument("--no-export", action="store_true")
    a = ap.parse_args()
    hk = dict(arm_h=a.arm_h, arm_h_tip=a.arm_h * H["arm_h_tip"] / H["arm_h"])
    if a.cover_offset is not None:
        hk["cover_offset"] = a.cover_offset
    p, d, parts = build(a.front, a.boxes, a.box_align, hk, speaker=a.speaker)
    base.print_summary(p, d, parts)
    r = strain_report(p["_hook"], p, d)
    print(f"  hook arm: L {r['L']:.2f} mm (load at {r['l']:.2f}), h {r['h']:.2f}->{r['h_tip']:.2f} mm, undercut {r['y']:.2f} mm")
    print(f"  strain {r['eps']*100:.2f} % (beam model; allow {r['eps_allow']*100:.2f} %), Bayer rect {r['eps_bayer_rect']*100:.2f} / type C {r['eps_bayer_C']*100:.2f} %")
    print(f"  deflection force {r['P']:.1f} N, push-on {r['W_in']:.1f} N, pull-off {r['W_out']:.1f} N per hook")
    ok = True
    if a.check:
        ok = run_checks(parts, p, d)
    if not a.no_export:
        out = Path(a.out)
        out.mkdir(parents=True, exist_ok=True)
        for n, sh in parts.items():
            nm = f"back_cover_{a.speaker}" if n == "back_cover" else n
            export(to_print_pose(n, sh), out / nm)
        print(f"written to {out}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
