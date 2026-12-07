# Wall case for the 7 inch panel

> Internal documentation, not a setup guide for third parties.

Licence: [`../LICENSE`](../LICENSE). Private, non-commercial printing for personal use. No redistribution, selling, re-uploading, or publishing of modified versions.

The 3D-printed wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down. The design decisions are in `docs/esp32-board-7b.md` (section "Wall case"); this is the model.

Status: cover↔bezel uses a **Bayer-style cantilever snap-fit**, adapted for FDM without supports (ramps ≥ 40° to the build plate). Ten clips (3×L/R, 2×B/T) sit clear of the keyhole bands. Board and display stay screwed to the back cover; the bezel only snaps on. Outer size unchanged. Open from the back with a plastic pry tool (no front slits). Legacy edge wedges remain as `--join tongues`.

Hook-clip variant (same private-printing licence as the rest of `hardware/`; [`../LICENSE`](../LICENSE), also [`case-hooks/LICENSE.txt`](case-hooks/LICENSE.txt)): [`case-hooks/`](case-hooks/README.md).

## What to print

| Folder | Join | Layout |
| --- | --- | --- |
| **`stl/print/`** | cantilever snaps | equal rim, two boxes centered |
| `stl/print_tongues/` | legacy tongues | same layout |
| `stl/kits/snap/…` | snaps | other layouts |
| `stl/kits/tongues/…` | tongues | other layouts |
| `stl/tests/snap/`, `stl/tests/tongues/` | — | corner fit check |

In each kit folder: `bezel.stl`, `plate.stl`, and **one** of `back_cover_3525.stl` / `back_cover_3020.stl`.

## How it goes together

1. Speaker into the clips on the **back cover**.
2. Board onto the cover (4× M2.5 countersunk into the standoffs).
3. Snap cover+board into the **bezel** (glass under the lip).
4. **Plate** on the wall over the Unterputzdose(n). Hang the unit on the plate pegs through the keyholes in the back cover (lift, push on, drop 6 mm).
5. To open: pry the **cover** from the back edge with a plastic tool (no front bezel slits), then lift the cover out.

## Snap-fit (FDM adaptation of Bayer)

Ten tapered cantilever fingers on the cover (3 per long side, 2 per short), each with a centered hook, placed clear of the keyhole bands:

| | Value | Why |
| --- | --- | --- |
| Undercut `y` | 1.0 mm | real catch into the bezel wall |
| Lead rise | ≈ 1.73 mm | ~30° insert (Bayer), face ~60° to bed |
| Return rise | ≈ 0.84 mm | steepest face still ≥ 40° to bed (no support) |
| Tip flat | 0.7 mm | sits on the bezel ledge |
| Finger | 8 × 12 mm, tip ≈ h/2 | width ≥ 5 mm; taper lowers root strain |
| Clearance | 0.25 mm | FDM seat fit |
| Pry | from the back cover edge | no front bezel slits |

Cover: outer face down. Bezel: face down. No supports on the snaps.

## Run

```bash
pip install -r requirements.txt
python case.py --pack-stl
python case.py --check --join snap
```

All sizes are in `P` at the top of `case.py` (`SNAP_OVERHANG_DEG` for the printer limit).

## Assumptions to confirm

- **USB-C plug room** (`bottom_extra`, 8 mm): measure a real flat 90° cable.
- **Speaker** 3525 or 3020.
- **Flush boxes**: double = 71 mm centres.
- **Fit**: try `stl/tests/snap/` first, then the full `print/` kit.

## Not in the model yet

- Microphone ducts and gaskets (only pinholes).
- Access to the ON/OFF lever.
- Power via the CAN header instead of USB-C (untested).
