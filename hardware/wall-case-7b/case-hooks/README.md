# Fernanzeiger wall case 7B — new cover↔bezel join (`--join hook`)

> Internal documentation, not a setup guide for third parties.

Full case (bezel, back cover, wall plate) for the Waveshare ESP32-P4 7B, portrait, USB edge down.
New in this variant: the **cover↔bezel join** (hooks) and the **speaker sound path + cable pass-through**
(see "Speaker, sound path and cable"). Everything else comes unchanged from the repo's
`hardware/wall-case-7b/case.py` (`case_hooks.py` imports that file and swaps the join
functions). That file is byte-identical to the copy this variant was written against, so it is
not duplicated here. `board_7b.json` is read from the same parent folder (the bundled file
differed only by leading and trailing blank lines):

- outer package 109.3 × 178.2 mm, case depth 21.6 mm, 25.1 mm off the wall (3525 variant: 23.6 mm / 27.1 mm, see the variant table)
- symmetric front: equal 11.03 mm side rims, board shifted +2.36/+0.27 mm
- lip over the glass, window, front fillet R0.8, outer radius 4.5
- standoff pads + M2.5 countersinks, keyholes (6 mm travel)
- vents, mic pinholes, touch-tail relief, the wall plate and its pegs
- Layout built by default: symmetric front, two flush boxes, centred (the repo's `stl/print/` kit)

**License: Standard Digital File License – private printing only, no commercial use, no redistribution.**
© Till Maessen (tillmaessen.de). Same terms as the rest of `hardware/`: [`../../LICENSE`](../../LICENSE), also `LICENSE.txt`. The wall plates carry a debossed `tillmaessen.de` mark on their front (print top) face.

## Variants (speaker)

Pick the parts for your speaker. The **3020** uses the default depth; the **3525** sits its back cover **2 mm further back**
(`cover_offset = 2.0`), so it has its **own bezel** (side walls 2 mm deeper) as well as its own cover and plate.
Build one with `python case_hooks.py --speaker 3020|3525 --check`; `--cover-offset N` overrides the depth for either.

| | **3020** (default) | **3525** |
| --- | --- | --- |
| Speaker (u × v × height) | 30 × 20 × 6.8 mm | 35 × 25 × **6.0 mm** (repo default `P`, assumed) |
| Bezel | `out/parts/bezel.*`, `out/plates/plate1_bezel.stl` | `out/parts/bezel_3525.*`, `out/plates/plate1_bezel_3525.stl` |
| Back cover | `out/parts/back_cover_3020.*` | `out/parts/back_cover_3525.*` |
| Cover depth `cover_offset` | 0 (cover inner face w −9.0) | **2.0 mm** (w −11.0): 27.1 mm off the wall instead of 25.1 |
| Free height behind the board | 2.5 mm over the tallest part, 4.8 mm over the plug model | **4.5 mm**, 6.8 mm (+2.0) |
| Standoff pads on the cover | 3.0 mm tall | **5.0 mm** tall |
| Board screws | 4 × M2.5 × 8 countersunk (DIN 7991) | **4 × M2.5 × 10** countersunk (DIN 7991) |
| Flush-box screws | 4 per box (both 60 mm pairs), M3–M3.5 countersunk | same |
| Wall plate | `out/parts/wall_plate.*` | `out/parts/wall_plate_3525.*` |
| Print plate 2 | `out/plates/plate2_cover_and_wallplate.stl` | `out/plates/plate2_cover_and_wallplate_3525.stl` |
| Assembly STEP | `assembly_unit_frame.step` | `assembly_unit_frame_3525.step` |
| Pocket in the cover | 0.8 mm (30.6 × 20.6) → 3.0 mm air | none; **2.0 mm raised seat ring** (the 3 mm gasket band, vertical walls) under the foam → 3.0 mm gap, 5.0 mm air over the membrane |
| Membrane (assumed ellipse) | 24 × 14 mm (264 mm²) | 29 × 19 mm (433 mm²) |
| Sound holes | 19 × Ø2.2, pitch 3.4 → 72 mm² = **27 %** | 33 × Ø2.2, pitch 3.4 → 125 mm² = **29 %** |
| Gasket (foam ring, 3 mm band, 3 mm thick) | 30 × 20 outer, 24 × 14 inner | 35 × 25 outer, 29 × 19 inner |
| Crush rib 0.8 × 0.6 | 27.8 × 17.8 outer | 32.8 × 22.8 outer |
| Gap speaker → cover (at the rib) | 3.0 (2.4) mm | 3.0 (2.4) mm |
| Plate sound duct | u 55–76: 21 × 3.5 = 74 mm² | u 55–80: 25 × 3.5 = 88 mm² |
| Duct to box screw heads (4 per box) | ≥ 2.0 mm (duct notched round the countersinks) | ≥ 2.0 mm (same) |
| Cable window 16 × 6 + notch | at 49 / 61 (same) | at 49 / 61 (same) |
| Window to clips / to gasket | 4.6 / 6.2 mm | **2.1** / 3.7 mm |
| Plate web sound field → cable opening | 7.7 mm | 4.7 mm |
| Check log | `out/check_log.txt` | `out/check_log_3525.txt` |
| Renders | `section_speaker.png`, `back_view_speaker_cable.png`, `back_3d_speaker_cable.png` | same names with `_3525` |

The 3525 sits where the repo puts it (centre u 56.9 / v 41.8, on the bare PCB area); the board, speaker and plug
checks pass for it with no overlap.

## Watermark

- `tillmaessen.de`, DejaVu Sans Bold, font size 6.8 (text 55.7 × 5.3 mm; was 7.5 / 61.5 × 5.8 before the horizontal box holes),
  **debossed 0.4 mm into the wall plate's front face**: the side toward the cover/device, which is the
  **top face in print**. It reads correctly from above in the print pose and from the device side.
- Placement (both wall plates): centre u 23.5 / v 78.5, running along v and reading bottom to top
  (u 20.7–26.0, v 50.5–106.2). That is right of the left pegs and the cover's keyholes (u ≤ 17.5), left of the upper
  box opening (u ≥ 32), and **between the two left horizontal box-screw countersinks** (lower v 42.5, upper v 113.5; 2 mm
  margin each).
- Check (`check_log*.txt`): with a 2 mm margin around the text, the plate is 100 % solid (no hole, duct, opening or
  edge), no peg or peg base stands in the zone, and the cover above it is 100 % solid in the hung position (no keyhole
  or window over it). The cover sits 1.0 mm in front of the plate, so nothing touches the text.
- Print: the recess floor faces up and its walls are vertical, so there is no bridge and no support. The overhang
  check lists nothing for the watermark (the bed face is flat again; the only listed bridges are the 4 peg-head caps
  as before). Turn it off with `watermark = ""`. Render: `out/render/wall_plate_top_watermark.png`.
- The earlier bed-face (back) deboss has been removed.

## Files

| Path | What |
| --- | --- |
| `../case.py`, `../board_7b.json` | the repo case this variant imports (not copied into this folder) |
| `case_hooks.py` | new join + speaker/cable/plate changes, `cover_offset`, both box-screw pairs; `python case_hooks.py --check` (parameters in `H` at the top) |
| `build_all.py` | writes everything under `out/` |
| `check_overhangs.py` | support-free check of the print-pose STLs (40° rule) plus watertight and body count |
| `render.py` | PNGs in `out/render/` |
| `out/parts/` | `bezel`, `bezel_3525`, `back_cover_3020`, `back_cover_3525`, `wall_plate`, `wall_plate_3525` (.stl + .step, print pose); `assembly_unit_frame[_3525].step` |
| `out/plates/` | `plate1_bezel.stl`, `plate1_bezel_3525.stl`, `plate2_cover_and_wallplate.stl` (3020), `plate2_cover_and_wallplate_3525.stl`, `plate3_coupon_3arms_1cover.stl` |
| `LICENSE.txt` | Standard Digital File License – private printing only |
| `out/coupon/` | optional test coupon cut from the real geometry: 3 bezel strips (arm 1.0 / 1.2 / 1.4 mm, 1/2/3 grooves on the outside) + 1 cover strip |
| `out/check_log.txt`, `out/overhang_log.txt`, `out/report.json` | check output, strain numbers |
| `out/render/section_hook_*.png` | hook section: assembled, bezel as printed, cover as printed |
| `out/render/arm_side_*.png` | arm side view (42° top = height taper), assembled and as printed |
| `out/render/print_*.png`, `assembly_*.png` | parts in print pose, exploded and front views |
| `out/render/section_speaker.png` | section through the speaker, hung: speaker, gasket, pocket + crush rib, holes, plate duct, wall |
| `out/render/back_view_speaker_cable.png` | back view (from the wall) of cover + wall plate: hole field, duct, cable window + notch |
| `out/render/back_3d_speaker_cable.png` | 3D, cover and plate from the wall side (plate pulled 12 mm off) |
| `out/render/*_3525.png` | the same three for the 3525 variant |
| `out/render/wall_plate_top_watermark.png` | wall plate top face (front, print top) with the watermark |
| `rebuild_plates.py` | rebuilds only the wall plates (both speakers), both `plate2`, the assembly STEPs and the render STLs |

## How the join works

Three things work together:

1. **Five hook arms on the bezel.** They sit at L v22 and v142, R v22 and v142, and B u20.
   - Each arm runs **along** the side wall. In the bezel's face-down print pose the arm lies parallel to the bed. It bends sideways (in n), so the bending stress runs **along the printed layers**, not across them. This avoids the old failure, where stacked layers peeled off.
   - A 1.0 mm slit in the wall behind the arm gives it room to flex outward.
   - The arm's top (the face toward the PCB) falls 42° toward the tip. That makes its underside in print rise 42° from the root, so it prints without support. It also tapers the arm's height from 10.5 mm at the root to 5.8 mm at the hook, which is Bayer design type C.
2. **A window in a post on the cover.** The hook points inward and catches a rectangular **window** in a short post (1.4 mm thick, 9.5 mm long) standing on the cover's inner face. The window's ceiling is the catch face.
3. **Two rigid lugs on the cover's top edge.** They sit at u19 and u79, symmetric about the centre line, in notches at the back edge of the bezel's top wall.
   - The lugs locate the cover in u and v.
   - The lug tips bear the bezel's weight. Their 0.15 mm tip clearance is less than the 0.3 mm glass clearance, so the lugs take that load and not the glass.
   - The hooks only hold along w, which is the Bayer principle "lugs take shear, snaps only hold".

Where each arm sits depends on the wall:

- **Left wall** (7.1 mm solid, because of the symmetric-front shift): the arm sits *inside* the wall, so its inner face is flush with the cavity wall.
- **Right wall** (2.4 mm) and **bottom wall** (2.9 mm): the arm stands in the 1.2 mm strip next to the wall, and only the slit goes into the wall. That leaves 1.4 mm of skin on the right and 1.9 mm on the bottom.
- **Top edge:** no hooks. Connectors there sit 1.6 mm from the wall, so only the lugs fit.

Pry access is from the **back**, the wall side, which is hidden when the unit hangs. The window and the notch are open at the cover's back face, so you can see the hook's lead face. A spudger pushed toward the front cams the hook out. Nothing new is visible on the front or the sides; the slits open only at the back edge.

### Which hook face is up and which bears load

The axes are the ones from `case.py`: w points out of the wall toward the viewer, n points inward from the cavity wall. The bezel prints with z = 10.2 − w; the cover prints with z = w + 11.4.

| Face | Bezel print pose | Cover print pose | Load |
| --- | --- | --- | --- |
| Hook lead face (faces −w, inward) | faces **up**: no limit; 30° insertion angle | — | meets the post's chamfered top edge when you push the cover on |
| Hook land, 0.2 mm | vertical | — | — |
| Hook return face (faces +w, inward) | faces **down**: exactly 40° to the bed | — | **holds**: bears on the window ceiling |
| Window ceiling | — | faces **down**: 40° to the bed. It starts at the plate side and grows outward, so there is no bridge | **holds**: same plane as the return face, with 0.10 mm play |
| Arm top (faces +w) | faces down: 42° along x, 45° across n | — | — |
| Post top outer edge | — | 0.6 × 45° lead-in chamfer, faces up | lead-in |

Because the downward faces are limited to 40° to the bed, the retention angle is **α′ = 50°**. Bayer's self-locking point (μ·tanα′ ≥ 1) would need about 63°, so the join is "hard to open, but can be opened". The pull-off force is about 2.8 × the push-on force. Open it with the spudger rather than by pulling.

## Key dimensions (defaults, mm)

| Item | Value |
| --- | --- |
| Arm length L (root → tip) | 10.44 |
| Load point (hook centre) | 7.94 |
| Arm thickness h (bending direction) | 1.2 at the root → 0.9 at the tip |
| Arm height b (w) | 10.5 at the root → 5.75 at the load point |
| Hook length along the wall | 5.0 |
| Hook projection | 1.05 = undercut **0.80** + seat gap 0.25 |
| Lead face | 30° insertion angle, rise 1.82 |
| Return face | 40° to the bed, rise 0.88 |
| Hook w-span | −11.2 … −8.30 (the cover's back face is at −11.4) |
| Seat clearance | 0.25 between arm and post and at the window sides |
| Axial play | 0.10 in the window, plus the repo's 0.2 lip gap |
| Post | 1.4 thick, 9.5 long, from −9.0 up to −6.81 |
| Window | 5.5 wide, open at the back face; ceiling at −8.41 (outer face) / −9.59 (inner face) |
| Slit behind the arm | 1.0, with a round end at the root (vertical axis) |
| Lugs | 8 wide, reach 0.85 into the top wall; notch 8.5 × 1.0 from the back edge up to w −8.75 |

## Strain and force

- **Material:** PETG, E = 2000 MPa, yield strain 4 %, μ = 0.5 (PETG on PETG).
- **Allowable strain** for repeated opening: 0.6 × (0.7 × 4 %) = **1.68 %**. Here 0.7 is the one-shot limit for an amorphous plastic and 0.6 is Bayer's factor for repeated assembly.
- **Beam model** of the real arm profile, with height b(x) from the sloped top and thickness h(x) tapered:
  - y = P ∫₀ˡ (l−x)² / (E·I(x)) dx, with I = b·h³/12
  - ε(x) = 6·P·(l−x) / (E·b·h²)
  - P is chosen so that y equals the 0.8 mm undercut.
- **Bayer handbook check** with y = K·ε·l²/h:
  - rectangular (K = 0.67): 2.27 %
  - **type C, width b → b/4 (K = 0.86): 1.77 %**. This is the factor the brief gave. In Bayer it belongs to the width taper, which this arm actually has (its height tapers). Bayer type B, thickness h → h/2, would be K = 1.09.
  - The arm combines a 2:1 height taper with a gentle 1.2 → 0.9 thickness taper. The beam model covers both, so it is the number to use.
- **Push-on** force: W = P·(μ + tanα)/(1 − μ·tanα), with α = 30°.
- **Pull-off** force: same formula with α′ = 50°.

| Arm (coupon no.) | Max strain (beam) | Deflection force P | Push-on per hook | Pull-off per hook |
| --- | --- | --- | --- | --- |
| 1.0 → 0.75 (1) | 1.31 % | 5.7 N | 8.6 N | 23.8 N |
| **1.2 → 0.9 (2, default)** | **1.57 %** | **9.9 N** | **15.0 N** | **41.5 N** |
| 1.4 → 1.05 (3) | 1.84 % ⚠ above 1.68 % | 15.9 N | 24.1 N | 66.7 N |

The strain peaks about 1 mm from the root and is spread along the arm by the taper. With 5 hooks, the theoretical pull-off of the whole cover is about 200 N. Friction is the big unknown, so treat the forces as ±50 %.

## Speaker, sound path and cable

### What the repo design did (for reference)

- **Speaker:** 3020, 30 × 20 × 6.8 mm, centre u 56.9 / v 41.8 (on the bare PCB area). It lies on the PCB's back
  (w 0 … −6.8), **membrane facing the back cover**, held by four L clips on the cover.
- **Air over the membrane:** the cover's inner face is at w −9.0; a 0.8 mm pocket (30.6 × 20.6) brings that to 3.0 mm.
  The cover is 1.6 mm thick there.
- **Sound openings:** no dedicated ones. Only the 12 bottom-wall vents in the bezel (1.4 × 7 mm, 118 mm² in total),
  40 mm away through the open case interior, and the **cable window (16 × 6 = 96 mm², u 41–57, v 39.5–45.5)
  directly under the membrane**. Nothing sealed the speaker rim, so front and case interior were one volume.
- **Behind the cover:** the cover's back face sits **1.0 mm in front of the wall plate** (plate 2.5 mm, unit 3.5 mm off the
  wall). The plate (u 5.5–92.5, v 4.5–151.5) covers the whole speaker area, and its 34 mm opening over the lower flush
  box (centre 49 / 42.5) sits right under the speaker. So the sound went mostly **into the flush box** or through the
  1 mm gap.

### What changed (`acoustic=True`, default)

1. **Sound holes over the membrane** (cover): 19 × Ø2.2 mm through the 1.6 mm pocket floor, hex grid with 3.4 mm pitch
   and 1.2 mm webs, all inside the assumed membrane ellipse 24 × 14 mm (264 mm²). Open area **72 mm² = 27 %**
   (Ø2.2 nominal prints at about Ø2.0–2.1 in PETG, roughly 25 %). The holes are vertical in the print pose, so they
   have no overhang. Parameters: `membrane_u/v`, `sp_hole_d`, `sp_hole_pitch`, `sp_hole_edge`.
2. **Sound duct in the wall plate** (the back sits on the plate, so the holes must not blow into the wall/box):
   - The plate is cut away under the hole field (field + 1.5 mm) and a **21 mm wide duct (u 55–76)** runs from there
     down **through the plate's bottom edge (v 4.5)**. Between the cover's back face and the wall the duct is
     plate + gap = **3.5 mm high → 74 mm² cross-section**, about the same as the hole area.
   - Below the plate there is 15.6 mm of free 3.5 mm gap to the unit's bottom edge, so the sound leaves **at the
     bottom edge, behind the unit**, not into the wall or the box.
   - The duct keeps >= 2.0 mm of plate round every box countersink (4 per box now; it is notched round the right horizontal one at u 79 / v 42.5). Parameters: `sound_duct_u`,
     `sound_field_margin`, `sound_duct_r`.
3. **Gasket seat** (front and back of the speaker acoustically separated from the case interior):
   - Foam ring **30 × 20 mm outer (= speaker outline), 3 mm band (inner 24 × 14)**, closed-cell EVA/PE/neoprene,
     **3 mm thick** (4 mm if very soft), stuck on the speaker's top face.
   - It sits in the existing 0.8 mm pocket (30.6 × 20.6), which locates it, on a **crush rib 0.8 wide × 0.6 high**
     on the pocket floor along the band's centre line (rounded rectangle 27.8 × 17.8 outer).
   - Gap speaker top → pocket floor 3.0 mm, 2.4 mm at the rib (foam 20 % compressed at the rib). Air over the membrane
     stays 3.0 mm. The rib faces up in the print pose.
   - The speaker clips are untouched and stay fused (`fuse_speaker_clips`).
4. **Cable pass-through moved off the speaker** (`cable_exit = "lower"`):
   - Window 16 × 6 mm (repo size, so the plug end still passes) at **u 49 / v 61** in the upper part of the lower box
     mouth: 20.8 mm centre to centre from the membrane, 4.6 mm clear of the speaker clips, outside the gasket.
     It does not open into the speaker's front volume (that is sealed by the gasket and vents only through the holes).
   - **Strain-relief notch:** a 3.6 mm wide slot (cable Ø4.0 − 0.4) running 6 mm to the right (+u, toward the USB-C
     side) from the window. Push the plug through the window, then press the cable sideways into the notch.
   - **Wall plate:** the repo's 34 mm opening over the lower box is closed (it lay under the speaker). Instead there is a
     rounded 28 × 12 mm opening around window + notch (3 mm margin), with 7.7 mm of plate between it and the sound
     field and 2 mm to the head of the lower box's upper screw (49 / 72.5). The 34 mm opening over the upper box is unchanged.
   - Inside the case, the cable route to the USB-C plug (u ≈ 86, bottom edge) runs right of the speaker (u 78–90):
     the keep-out boxes there stay at w ≥ −3.3, so a 4 mm cable lying on the cover (w −9 … −5) clears them.
   - **Option `cable_exit = "upper"`:** window in the upper box mouth (49 / 113.5), 72 mm from the speaker. It only
     works if the two flush boxes are connected so the cable can come up from the PSU in the lower box. The lower box
     is then closed completely by the plate. `"repo"` restores the repo window and plate opening.
5. **Front:** no change, still symmetric. Front holes are not used. If you want them later, a symmetric slot pattern in
   the bottom chin would be the option; it is not built.
6. The 12 bottom vents in the bezel stay as they are (now only for ventilation).

`acoustic = False` gives the repo cover/plate (cable window under the speaker, no holes, no rib).

## Print settings (FDM printer, PETG, no supports)

| Part | Face on the bed | Notes |
| --- | --- | --- |
| Bezel | **front face** (`plate1_bezel.stl`, as exported) | Arms print upright in the wall area; brim optional |
| Back cover + wall plate | cover **outer (wall) face**, plate back face (`plate2` or `plate2_…_3525`, 196 × 174 mm) | watermark is on the plate's top face (no effect on the first layers) |
| Coupon | bezel strips on their flange, cover strip flat (`plate3`) | about 25–35 min |

- **Layers:** 0.2 mm (0.16 mm is nicer for the hook faces). Walls: **4**, top/bottom 5. Infill 30–40 % gyroid.
  - With 4 walls at 0.4–0.45 mm line width, the 1.2 mm arms and 1.4 mm posts come out solid perimeter. Check in the slicer preview that the arm is not gap-filled. If needed, set the line width to 0.42 so the arm gets 3 lines.
- **Temperature:** 240–250 °C nozzle, 70–80 °C bed, part fan 30–50 % (more fan only on bridges). Slow outer walls (≤ 40 mm/s) help the 40° faces.
- **Supports: off.** Overhang check: `out/overhang_log.txt`.

## Assembly

1. Stick the foam ring (30 × 20 for the 3020, 35 × 25 for the 3525; 3 mm band, 3 mm thick) onto the speaker's top face around the membrane. Put the
   speaker into the clips on the back cover, membrane toward the cover (onto the hole field).
2. Pass the cable's plug through the cable window from the back and press the cable sideways into the notch. Route it
   right of the speaker down to the USB-C socket. Then screw the board onto the cover: **4 × M2.5 × 10 countersunk (DIN 7991) on the 3525 variant** (× 8 on the 3020).
   With the 2.4 mm cover plus the 5.0 mm pad the screw passes 7.4 mm of plastic and still bites 2.6 mm into the board's standoff (same as before). If the standoff thread is shallower than that, use × 8.
3. Lay the bezel face down on a cloth.
4. Lower the cover with the board into it: glass under the lip, the top-edge **lugs into the notches first**, then press the bottom down. Each hook clicks into its window, at about 15 N per hook.
5. Hang the unit on the wall plate (lift, push on, drop 6 mm), as before. The plate goes onto the flush boxes with **M3–M3.5 countersunk box screws (typically 15–25 mm, the ones that come with the switches): up to 4 per box** (two are enough; vertical pair or horizontal pair, 60 mm pitch, Ø3.8 hole, Ø7 countersink). The cable comes out of the box through the
   plate's cable opening; the sound duct stays free.

**To open:** lift the unit off the wall plate and lay it face down. From the back, push a 2–3 mm plastic spudger into each hook's window (at the cover edge, L/R/B), toward the front. That cams the hook outward; lift that edge about 1 mm and move to the next hook. Bottom first, then the sides, then lift the cover out of the top notches.

## Test procedure and what to report back

Print `plate3` first (coupons 1 / 2 / 3 = arm 1.0 / 1.2 / 1.4, counted by the grooves on the outside):

1. Snap the cover strip onto each bezel strip 10× and open it 10× with the spudger. Report:
   - whether it clicks clearly
   - whether any part whitens at the arm root or in the hook
   - whether the hook or the window bar is damaged
2. Rate the push-on effort (easy / OK / hard), and whether you can pull it off by hand without the spudger.
3. Measure with calipers on the printed strips:
   - hook projection beyond the arm, nominal 1.05
   - arm thickness at the root, nominal 1.0 / 1.2 / 1.4
   - window height at the outer face (back face to ceiling), nominal 2.99
   - post thickness, nominal 1.4
4. Check the 40° faces (hook underside, window ceiling) for sag, curl or stringing. A photo is enough.
5. Tell me which variant feels right. I then set `arm_h` (and maybe `undercut`) for the full case and rebuild.

## Checks (all pass)

`out/check_log.txt` covers these:

- Both speaker variants (`check_log.txt` 3020, `check_log_3525.txt` 3525). The watermark sits on a solid plate area.
- The repo's layout checks; the board, speaker (6.8 / 6.0 mm) and USB plug against every part; plate, cover and bezel against each other; hanging at 0–6 mm.
- The assembled cover against the bezel: 0.00 mm³.
- **Cover offset:** with `cover_offset = 2` the hook arm (L 10.44 mm), the strain (1.57 %, limit 1.68 %), the forces (9.9 N / 15.0 N / 41.5 N) and the catch volumes are identical to the 3020; the free height over the tallest board part (≥ 4.0 mm) and the plug model is reported.
- **Flush-box screws (both axes):** 4 holes per box; each ≥ 2 mm from the plate edge, pegs, box openings, cable opening, sound field/duct, watermark and each other; through-hole free and the plate solid in a 2 mm ring around each countersink.
- Each hook bites 4.5–6.5 mm³ into a cover without windows, so it really catches.
- The deflected arm, using the cantilever bending curve, does not collide with the bezel.
- During insertion (cover 0.5–4 mm out), cover/bezel contact happens only in the hook zones.
- Acoustics / cable: open area 25–30 % of the membrane, wall plate does not cover any hole (hung), duct reaches the
  plate edge, duct vs box screws ≥ 2 mm, cable window clear of the speaker clips, window + notch column free of plate
  material, plate web between sound field and cable opening ≥ 2 mm, air column inside the gasket free.
- Control checks.

The overhang check (`out/overhang_log.txt`) passes for all parts, plates and coupons, with no face below 40°. All parts are watertight and single bodies. What the check accepts and lists, all from features already in the repo:

- **Bezel:**
  - front-edge fillet R0.8 at the bed
  - 12 vent tops (1.4 mm bridges)
  - the touch-tail relief ceiling (1.0 mm deep)
  - the tops of the 1.2 mm mic holes
  - 2 zero-area slivers
- **Wall plates (both):** only the 4 peg-head caps (7 mm, listed as bridges; unchanged from before). The watermark
  on the top face adds no flagged face.
- **Back cover:** no flagged faces (sound holes, notch and rib are all vertical or upward).
- The coupon STLs, `plate3`, `bezel.stl`, `plate1_bezel.stl` and `back_cover_3020.stl` are byte-identical to the previous build. The STEP files differ only in the timestamp in their header. `wall_plate.*`, `plate2_cover_and_wallplate.stl` (3020) changed because of the horizontal box holes, the notched duct and the moved watermark. The 3525 cover, bezel, plate and plates are new (`cover_offset`).

## Assumptions and differences from the repo

- **3525 test result (print by Till):** the speaker plug and its mini cable were crushed by the cover (1–2 mm missing). Fix: cover 2 mm further back. Open measurement: the real height of plug + cable above the board is not in the board model (`board_7b.json`); if it needs more than 2 mm extra, raise `cover_offset` (it is a parameter).

- **Speaker clips: repo bug fixed.** `case.py` builds the clips from `cover_inner_w + 0.01`, so in the repo STL they float **0.01 mm above the cover** as 4 separate bodies. `case_hooks.py` adds a 0.1 mm overlap so the cover is one body. Switch it off with `fuse_speaker_clips = False`.
- **Cable window under the speaker (repo):** fixed in this variant, see "Speaker, sound path and cable".
- **Assumed, please measure:** membrane / sound opening of the 3020 = 24 × 14 mm, of the 3525 = 29 × 19 mm and its
  height 6.0 mm (repo default), cable Ø4.0 mm, the plug end passes
  16 × 6 mm (repo size), nothing sticks out of the lower box mouth further than the wall surface (its plate opening is
  now 28 × 12 instead of Ø34).
- **The old join is gone** in this variant: the cover-edge fingers, the bezel seats and the legacy tongues. `case.py` still has them via its own `--join snap|tongues`.
- **Hook positions** were chosen from the STEP keep-out boxes:
  - all clear of the standoff pads, keyholes, mic holes, vents, the switch and the USB-C plug zone
  - the bottom has only one hook (u 20), because the vents (u 36–77) and the plug (u 80–92) take the rest of the edge
  - the bottom-right corner is held by the R v22 hook
- **Materials:** E = 2000 MPa, yield 4 % and μ = 0.5 are typical PETG values, not measured. Real interlayer strength doesn't matter for the arm (it bends in-layer), but it does for the hook's 40° return face under pull-off.
- **Bezel skin behind the slits:** 1.4 mm on the right wall and 1.9 mm on the bottom wall, over about 11 × 14 mm per site. It is not visible from the front.
- **Reproduced but not verified on a print:** the fit of the lugs and windows. That is what the coupon is for.
