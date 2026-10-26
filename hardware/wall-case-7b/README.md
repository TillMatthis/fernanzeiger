# Wall case for the 7 inch panel

The 3D-printed wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down. The design decisions are in `docs/esp32-board-7b.md` (section "Wall case"); this is the model.

Status: cover↔bezel is **rabbet + snap tongues** (no shell screws) — rabbet for side impact, ten stiff tongues with a deep catch for pull-apart, tuned for stability / rare service. Bump flanks are ~45° for FDM. An older tongue-only snapshot is under `archive/v1-snap-tongues/`. Default front is **symmetric** (equal white rim; the board sits slightly off-centre in the cavity so the pixels are centred). The outer shell grows if needed so every side keeps at least 2.4 mm of solid wall and the rabbet still leaves a solid skin outside the pocket. An **asymmetric** front variant is kept for comparison.

## What to print

`stl/` has **one folder per kit**. Open the folder for your choice and print only what is in it:

| Your setup | Folder |
| --- | --- |
| Equal white rim, **two** flush boxes, panel **centred** on the boxes | **`stl/symmetric_double_centered/`** |
| Equal white rim, two boxes, unit left edge with the boxes | `stl/symmetric_double_left/` |
| Equal white rim, one flush box | `stl/symmetric_single/` |
| Uneven white rim (old variant), same box options | `stl/asymmetric_*` |
| Corner fit check | `stl/tests/` |

In each kit folder:

| File | Role |
| --- | --- |
| `bezel.stl` | Front shell |
| `plate.stl` | Screws to the Unterputzdose(n); pegs for hanging |
| `back_cover_3525.stl` or `back_cover_3020.stl` | Pick **one** for your speaker |

Example for centred symmetric double boxes: print `bezel.stl`, `plate.stl`, and one `back_cover_*` from `stl/symmetric_double_centered/`.

## How it goes together

1. Speaker into the clips on the **back cover**.
2. Board onto the cover (4× M2.5 countersunk into the standoffs).
3. Snap cover+board into the **bezel** (glass under the lip): flange into the rabbet, tongues into the grooves. Firm push; meant to stay put, not for frequent opening.
4. **Plate** on the wall over the Unterputzdose(n). Hang the unit on the plate pegs through the keyholes in the back cover (lift, push on, drop 6 mm).

## Parts (geometry)

| Part | What it does | Print position |
| --- | --- | --- |
| `bezel` | Front: window on the active area (~0.4 mm even black reveal). Symmetric = equal white rim + board shift in the cavity; asymmetric = board fixed, uneven white rim. Rabbet pocket + snap grooves | front face down |
| `back_cover` | On the board standoffs, speaker clips, rabbet flange, snap tongues, keyholes | outer face down |
| `plate` | On the flush box; four pegs | wall side down |

From the wall: plate 2.5 mm, shadow gap 1.0, back cover 2.4, then the board to the glass. Bottom wall is wider for the USB-C plug (placeholder 8 mm).

## Run

```bash
pip install -r requirements.txt        # CadQuery with OpenCASCADE; a few hundred MB
python case.py --pack-stl              # rebuild stl/ as one folder per kit
python case.py --check                 # one layout into out/ (STEP + STL)
python case.py --front asymmetric --boxes double --box-align center --check
```

`--pack-stl` is what refreshes the print kits. CI does not rebuild them. Working exports also go to `out/` (gitignored).

All sizes are in `P` at the top of `case.py`. `board_7b.json` has STEP-derived numbers. The board STEP (38 MB) is not in the repo; see `docs/esp32-board-7b.md`.

`--check` tests fit against the board, speaker, USB-C plug and the other parts. Geometry only — not strength, warp, or sound.

## Assumptions to confirm

- **USB-C plug room** (`bottom_extra`, 8 mm): measure a real flat 90° cable.
- **Speaker** 3525 or 3020: membrane toward the cover; wire to `SPK` not routed.
- **Flush boxes**: double = 71 mm centres; ears above/below (`box_axis` v). Ears left/right need more offset (`--box-u`).
- **Fit**: `clearance` 0.3, `cover_clear` 0.2, `lip_gap` 0.2, `rabbet_clear` 0.2; peg/keyhole clearances are tight for FDM — try `stl/tests/` first.
- **Snap feel**: ten stiff tongues / 1.0 mm bump above the rabbet shelf — confirm assembly force and that a side bump does not pop the bezel off.

## Not in the model yet

- Microphone ducts and gaskets (only pinholes).
- Access to the ON/OFF lever.
- Power via the CAN header instead of USB-C (untested).
