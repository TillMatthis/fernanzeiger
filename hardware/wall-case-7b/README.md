# Wall case for the 7 inch panel

The 3D-printed wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down. The design decisions are in `docs/esp32-board-7b.md` (section "Wall case"); this is the model.

Status: first full bezel and back cover printed. Mechanical fit is good. The glass's black border is uneven (panel native landscape), so the lip is asymmetric and centres the window on the active area. Tolerances (0.2 to 0.3 mm) held on the first print.

## Parts

| Part | What it does | Print position |
| --- | --- | --- |
| `bezel` | The front: an asymmetric lip over the glass (window on the active area, ~0.4 mm even black reveal), walls around the board, vents and a speaker outlet in the bottom wall, microphone pinholes in the right wall, grooves for the cover's snap tongues | front face down on the textured sheet |
| `back_cover` | Seats on the four board standoffs (M2.5 × 10 countersunk screws), holds the speaker with four corner clips, has six snap tongues and four keyholes | outer face down |
| `plate` | Screwed to the flush box (two box screws 60 mm apart, two wall plugs), four pegs for the keyholes | wall side down |

From the wall: plate 2.5 mm, shadow gap 1.0, back cover 2.4, 3.0 to the standoff tops, 14.8 from there to the glass front, lip gap 0.2 and lip 1.2. That is 25.1 mm from the wall, 104.6 × 177.7 mm; the unit's back edge stands 3.5 mm off the wall (plate and gap). The outer white rim is thicker where the glass border is thicker (right and top in portrait), so the pixels sit centred in the opening. At the bottom 8 mm more wall, as room for the flat USB-C plug (placeholder).

The unit hangs on the plate like a keyhole mount: lift it 6 mm over the pegs, push it onto them, let it down. The pegs' heads sit in the case, behind the keyholes, above the tallest part of the board (0.4 mm to spare).

## Run

```bash
pip install -r requirements.txt        # CadQuery with OpenCASCADE; a few hundred MB
python case.py --check                 # builds, checks the fit, writes out/ (STEP and STL)
python case.py --tests                 # also the two corner test pieces
python case.py --speaker 3020          # the back cover for the 30 × 20 mm speaker
python case.py --boxes double --check  # left-aligned double plate (plate_double_ears-v)
python case.py --boxes double --box-align center --check  # centred double plate + cover
```

`stl/` has the files for printing, in print position: the plate and the two corner pieces (the first test prints), the full `bezel` and `back_cover` for the speakers 3525 and 3020, and for two boxes with the ears above and below both the left-aligned `plate_double_ears-v` / `back_cover_3525_double` and the centred `plate_double_ears-v_centered` / `back_cover_3525_double_centered` (the 3020 version: `python case.py --boxes double --speaker 3020`). They come from `case.py`; CI does not rebuild them, so generate them again after any change to the model. Everything else in `out/` is generated and not tracked.

All sizes are in the dictionary `P` at the top of `case.py`. `board_7b.json` holds what was taken from the STEP file: the outlines, the standoffs, and 204 boxes for every part that stands at least 1 mm behind the PCB. The STEP file itself (38 MB) is not in the repository; `docs/esp32-board-7b.md` links the download.

`--check` tests every part against the board's parts, the speaker, the USB-C plug and the other parts: bezel, cover and plate must not overlap the board; the cover's tongues must sit in their grooves; the pegs must clear the cover and the board along their whole way into the keyholes. It also runs four controls (a board moved into the wall, a bezel without grooves, a plate moved sideways) that must show a collision, so a check that silently sees nothing fails. It exits with 1 on any failure.

The check is geometry only. It says nothing about strength, warping, tolerances after printing, or sound.

## Test prints

1. `plate`: 75 × 98 × 8 mm. Check the box screws and the wall plugs on the real box; the pegs go through the cover corner's keyhole.
2. `test_bezel_corner` and `test_cover_corner`: the top right corner (60 × 60 mm) of the bezel and of the back cover, with the touch tail relief, a microphone hole, a standoff pad and countersink, a keyhole, and two snap tongues with their grooves. Snap them together, check the tongues and the pegs.
3. Then the full `bezel` and `back_cover`.

The wall is 2.4 mm (six lines at 0.4 mm). The tongues are 2.0 mm wide with about 11 mm free length and lie in the plane of the cover, so they bend along their layers. The overhangs are 45° or bridge 1.5 mm at most, so the parts should print without supports; not tried yet.

## Assumptions to confirm

- **USB-C plug room at the bottom** (`bottom_extra`, 8 mm): measure a real flat 90° USB-C cable and set it.
- **Speaker** (`speaker`, `speaker_centre`): 3525 or 3020, flat and rectangular, 6 mm thick, membrane on the top face. It sits on the bare PCB with the membrane toward the back cover, 3.0 mm of air above it; the sound goes through that gap to the slots in the bottom edge, centred on the speaker. The gap narrows to 2.7 mm over the USB-A socket on the way. The speaker's wire to the `SPK` header is not routed. If the speaker has an open back it needs a sealed volume behind it; check yours.
- **Flush boxes** (`--boxes single|double`, `--box-align left|center`, `--box-u`, `--box-axis u|v`): `single` is one box at the horizontal centre. `double` is two boxes one above the other at 71 mm (the German standard for combinations), no wall plugs. Screws are 60 mm apart. `--box-align left` (default) lines the unit's left edge up with the boxes' left edge (door-side); `--box-align center` puts the boxes on the unit mid-u — both fit; keep both STLs. **Ears left and right** (`--box-axis u`) still need more room on the left: at least `--box-u 38.5`. Measure your boxes; the numbers are the standard, not yours.
- **Cable window and plate opening** (`cable_window`, `plate_opening_d`): over the box centre; they need the real PSU position.
- **Fit**: `clearance` 0.3 mm around the glass, `cover_clear` 0.2 mm, `lip_gap` 0.2 mm.
- **Active-area window** (`active_u` / `active_v`, `active_reveal`): the lip covers the panel's uneven black border so the pixels sit centred. First print used a uniform 1 mm lip and showed thin black on the left, thick on the right.

## Not in the model yet

- Microphone ducts and gaskets (only pinholes).
- A lock against lifting the unit off the pegs.
- Access to the ON/OFF lever.
- Feeding the board through the CAN header instead of the USB-C port: the plug room would go, but it is untested (`docs/esp32-board-7b.md`, electrical table).
