# Wall case for the 7 inch panel

The 3D-printed wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down. The design decisions are in `docs/esp32-board-7b.md` (section "Wall case"); this is the model.

Status: cover↔bezel is snap tongues with **first-print flex** (`tongue_w` 2.0, bump 0.7) and **ten** tabs (was six). Default front is **symmetric**. `--check` asserts each bump is fused and each hinge root still has material.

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

## How it goes together

1. Speaker into the clips on the **back cover**.
2. Board onto the cover (4× M2.5 countersunk into the standoffs).
3. Snap cover+board into the **bezel** (glass under the lip).
4. **Plate** on the wall over the Unterputzdose(n). Hang the unit on the plate pegs through the keyholes in the back cover (lift, push on, drop 6 mm).

## Run

```bash
pip install -r requirements.txt
python case.py --pack-stl
python case.py --check
```

All sizes are in `P` at the top of `case.py`.

## Assumptions to confirm

- **USB-C plug room** (`bottom_extra`, 8 mm): measure a real flat 90° cable.
- **Speaker** 3525 or 3020.
- **Flush boxes**: double = 71 mm centres.
- **Fit / snap**: first-print tongue values; try `stl/tests/` first.

## Not in the model yet

- Microphone ducts and gaskets (only pinholes).
- Access to the ON/OFF lever.
- Power via the CAN header instead of USB-C (untested).
