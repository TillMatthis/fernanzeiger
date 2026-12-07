#!/usr/bin/env python3
"""Rebuild only the wall-plate outputs (both speakers): wall_plate[_3525].stl/.step, plate2 for both,
assembly STEPs and the unit-frame STLs used by the renders. Other parts are left untouched."""
import sys
from pathlib import Path

import cadquery as cq

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_all as ba  # noqa: E402
import case_hooks as ch  # noqa: E402

OUT = HERE / "out"
for spk, sfx in (("3020", ""), ("3525", "_3525")):
    p, d, parts = ch.build(speaker=spk)
    ch.export(ch.to_print_pose("plate", parts["plate"]), OUT / "parts" / f"wall_plate{sfx}")
    cq.exporters.export(parts["plate"], str(OUT / "render" / f"unit_plate{sfx}.stl"), tolerance=0.02, angularTolerance=0.1)
    asm = cq.Assembly()
    for n, sh in parts.items():
        asm.add(sh, name=n)
    asm.save(str(OUT / "parts" / f"assembly_unit_frame{sfx}.step"))
    cov = ba.stl_mesh(OUT / "parts" / f"back_cover_{spk}")
    pl = ba.stl_mesh(OUT / "parts" / f"wall_plate{sfx}")
    print(spk, "plate2", ba.plate([cov, pl], f"plate2_cover_and_wallplate{sfx}"))
