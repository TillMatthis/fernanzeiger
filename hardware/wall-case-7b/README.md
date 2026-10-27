# Wall case for the 7 inch panel

The 3D-printed wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down. The design decisions are in `docs/esp32-board-7b.md` (section "Wall case"); this is the model.

Status: cover↔bezel has two screwless joins — **tongues** (first-print living hinges) and **clamps** (wide hooked housing clamps). Default layout is **symmetric**, two flush boxes centered. `--check` asserts each catch tip is fused and each flex root still has material.

## What to print

Open **one** of these and print only what is in it:

| Folder | Join | Layout |
| --- | --- | --- |
| **`stl/print/`** | snap tongues | equal rim, two boxes centered |
| **`stl/print_clamps/`** | housing clamps | same layout |
| `stl/kits/tongues/…` | tongues | other layouts |
| `stl/kits/clamps/…` | clamps | other layouts |
| `stl/tests/tongues/`, `stl/tests/clamps/` | — | corner fit check |

In each kit folder:

| File | Role |
| --- | --- |
| `bezel.stl` | Front shell |
| `plate.stl` | Screws to the Unterputzdose(n); pegs for hanging |
| `back_cover_3525.stl` or `back_cover_3020.stl` | Pick **one** for your speaker |

## Joins

- **Tongues** — thin living-hinge strips with a bump (`tongue_w` 2.0, bump 0.7, ten sites). Same flex as the first print that assembled.
- **Clamps** — wider hooked arms (`clamp_span` 14, `clamp_arm` 2.4, hook 1.2, ten sites) that catch a flat seat in the bezel wall. The usual plastic-housing retention clamp, FDM-friendly (~45° flanks). Try `print_clamps/` if tongues feel too soft or break.

## How it goes together

1. Speaker into the clips on the **back cover**.
2. Board onto the cover (4× M2.5 countersunk into the standoffs).
3. Snap cover+board into the **bezel** (glass under the lip).
4. **Plate** on the wall over the Unterputzdose(n). Hang the unit on the plate pegs through the keyholes in the back cover (lift, push on, drop 6 mm).

## Run

```bash
pip install -r requirements.txt
python case.py --pack-stl
python case.py --check --join tongues
python case.py --check --join clamps
```

All sizes are in `P` at the top of `case.py`.

## Assumptions to confirm

- **USB-C plug room** (`bottom_extra`, 8 mm): measure a real flat 90° cable.
- **Speaker** 3525 or 3020.
- **Flush boxes**: double = 71 mm centres.
- **Fit**: try `stl/tests/<join>/` first, then the full `print/` or `print_clamps/` kit.

## Not in the model yet

- Microphone ducts and gaskets (only pinholes).
- Access to the ON/OFF lever.
- Power via the CAN header instead of USB-C (untested).
