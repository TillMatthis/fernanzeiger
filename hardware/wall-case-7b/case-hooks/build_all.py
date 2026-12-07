#!/usr/bin/env python3
"""Build every deliverable: parts (print pose, STL+STEP), assembly STEP, print plates, coupons."""
import json
import sys
from pathlib import Path

import cadquery as cq
import trimesh

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))  # hardware/wall-case-7b/case.py
import case_hooks as ch  # noqa: E402
import case as base  # noqa: E402

OUT = HERE / "out"
GAP = 10.0


def stl_mesh(path):
    return trimesh.load(str(path) + ".stl", force="mesh")


def plate(meshes, name):
    """Lay meshes out left to right on the bed (z = 0), 10 mm apart."""
    x = 0.0
    placed = []
    for m in meshes:
        m = m.copy()
        lo = m.bounds[0]
        m.apply_translation((x - lo[0], -lo[1], -lo[2]))
        x = m.bounds[1][0] + GAP
        placed.append(m)
    s = trimesh.util.concatenate(placed)
    s.export(OUT / "plates" / f"{name}.stl")
    return s.bounds[1] - s.bounds[0]


def notch_marks(shape, f, count, x0, w_lo, w_hi, n_out):
    """count vertical grooves on the outer wall face near x0 (variant marker, printable)."""
    for i in range(count):
        g = ch.lbox(f, x0 + i * 1.4, x0 + i * 1.4 + 0.6, n_out - 0.5, n_out + 0.4, w_lo, w_hi)
        shape = shape.cut(g)
    return shape


def main():
    (OUT / "parts").mkdir(parents=True, exist_ok=True)
    (OUT / "plates").mkdir(parents=True, exist_ok=True)
    (OUT / "coupon").mkdir(parents=True, exist_ok=True)
    (OUT / "render").mkdir(parents=True, exist_ok=True)
    p, d, parts = ch.build()
    base.print_summary(p, d, parts)
    names = {"bezel": "bezel", "back_cover": "back_cover_3020", "plate": "wall_plate"}
    for n, sh in parts.items():
        ch.export(ch.to_print_pose(n, sh), OUT / "parts" / names[n])
    asm = cq.Assembly()
    for n, sh in parts.items():
        asm.add(sh, name=n)
    asm.save(str(OUT / "parts" / "assembly_unit_frame.step"))
    # unit-frame STLs for renders
    for n, sh in parts.items():
        cq.exporters.export(sh, str(OUT / "render" / f"unit_{n}.stl"), tolerance=0.02, angularTolerance=0.1)
    m = {n: stl_mesh(OUT / "parts" / names[n]) for n in parts}
    sz1 = plate([m["bezel"]], "plate1_bezel")
    sz2 = plate([m["back_cover"], m["plate"]], "plate2_cover_and_wallplate")
    print("plates", sz1, sz2)

    # 3525 speaker variant: own back cover and wall plate (hole field, duct), same bezel.
    p5, d5, parts5 = ch.build(speaker="3525")
    # The 3525 variant sits its cover 2 mm further back (cover_offset), so it has its own bezel too.
    names5 = {"bezel": "bezel_3525", "back_cover": "back_cover_3525", "plate": "wall_plate_3525"}
    for n, nm in names5.items():
        ch.export(ch.to_print_pose(n, parts5[n]), OUT / "parts" / nm)
        cq.exporters.export(parts5[n], str(OUT / "render" / f"unit_{n}_3525.stl"), tolerance=0.02, angularTolerance=0.1)
    asm5 = cq.Assembly()
    for n, sh in parts5.items():
        asm5.add(sh, name=n)
    asm5.save(str(OUT / "parts" / "assembly_unit_frame_3525.step"))
    m5 = {n: stl_mesh(OUT / "parts" / nm) for n, nm in names5.items()}
    print("plate1 3525", plate([m5["bezel"]], "plate1_bezel_3525"))
    print("plate2 3525", plate([m5["back_cover"], m5["plate"]], "plate2_cover_and_wallplate_3525"))

    # Coupons: one right-side hook site (thin 2.4 mm wall: the hardest case), 3 arm thicknesses.
    h0 = p["_hook"]
    site = [s for s in h0["hooks"] if s[0] == "R"][0]
    info = []
    for idx, ah in enumerate((1.0, 1.2, 1.4), start=1):
        hk = dict(arm_h=ah, arm_h_tip=round(ah * 0.75, 3))
        pv, dv, pr = ch.build(hook=hk)
        hv = pv["_hook"]
        sv = [s for s in hv["hooks"] if s[0] == "R"][0]
        bx, f = ch.site_box(pv, dv, sv, n_range=(-4.0, 6.0), w_range=(-12.0, 3.5))
        bz = pr["bezel"].intersect(bx)
        # flange on the bed, outside the shell, so the 2.4 mm wall strip stands firmly
        bz = bz.union(ch.lbox(f, -hv["root_len"] - 6.0, ch.derived_hook(hv, pv, dv)["L"] + hv["post_leg"] + 4.0,
                              -dv["wall_u"][1] - 8.0, -dv["wall_u"][1] + 0.01, 2.0, 3.5))
        bz = notch_marks(bz, f, idx, -hv["root_len"] - 5.0, -12, 3.6, -dv["wall_u"][1])
        ch.export(ch.to_print_pose("bezel", bz), OUT / "coupon" / f"coupon_bezel_{idx}_arm{ah:.1f}")
        if idx == 2:
            bxc, _ = ch.site_box(pv, dv, sv, n_range=(-4.0, 9.0), w_range=(-12.0, 3.5))
            cv_ = pr["back_cover"].intersect(bxc)
            ch.export(ch.to_print_pose("back_cover", cv_), OUT / "coupon" / "coupon_cover")
        r = ch.strain_report(hv, pv, dv)
        info.append(dict(variant=idx, arm_h=ah, arm_h_tip=hk["arm_h_tip"], strain_pct=round(r["eps"] * 100, 2),
                         P_N=round(r["P"], 1), push_on_N=round(r["W_in"], 1), pull_off_N=round(r["W_out"], 1)))
    cm = [stl_mesh(OUT / "coupon" / f"coupon_bezel_{i}_arm{a:.1f}") for i, a in ((1, 1.0), (2, 1.2), (3, 1.4))]
    cm.append(stl_mesh(OUT / "coupon" / "coupon_cover"))
    print("coupon plate", plate(cm, "plate3_coupon_3arms_1cover"))
    r = ch.strain_report(h0, p, d)
    k = r.pop("k", None)
    ac = ch.acoustic_numbers(p)
    ac.update(cable_window=p["cable_window"], cable_exit=h0["cable_exit"], speaker_centre=p["speaker_centre"],
              sound_duct_u=h0["sound_duct_u"], gasket=dict(outer=list(base.speaker_dims(p)), band=h0["gasket_band"],
              foam_t=h0["gasket_t"], rib_w=h0["gasket_rib_w"], rib_h=h0["gasket_rib_h"]))
    h5 = p5["_hook"]
    ac5 = ch.acoustic_numbers(p5)
    ac5.update(cable_window=p5["cable_window"], speaker_thickness=h5["speaker_thickness"], speaker_recess=h5["speaker_recess"],
               sound_duct_u=h5["sound_duct_u"], gasket=dict(outer=list(base.speaker_dims(p5)), band=h5["gasket_band"],
               foam_t=h5["gasket_t"], rib_w=h5["gasket_rib_w"], rib_h=h5["gasket_rib_h"]))
    (OUT / "report.json").write_text(json.dumps(dict(default=r, coupons=info, acoustics=ac, acoustics_3525=ac5,
                                                     watermark=dict(text=h0["watermark"], depth=h0["wm_depth"], pos=h0["wm_pos"])),
                                                indent=2, default=str))
    print(json.dumps(info, indent=1))


if __name__ == "__main__":
    main()
