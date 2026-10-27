# Wall case for the 7 inch panel

The 3D-printed wall case for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, portrait, USB edge down. The design decisions are in `docs/esp32-board-7b.md` (section "Wall case"); this is the model.

Status: cover↔bezel uses a compact **cantilever snap-fit** (default). Board and display stay screwed to the back cover; the bezel only snaps on. Outer size unchanged — hooks sit inside the bezel wall. Legacy living-hinge tongues remain as `--join tongues`.

## What to print

| Folder | Join | Layout |
| --- | --- | --- |
| **`stl/print/`** | cantilever snaps | equal rim, two boxes centered |
| `stl/print_tongues/` | legacy tongues | same layout |
| `stl/kits/snap/…` | snaps | other layouts |
| `stl/kits/tongues/…` | tongues | other layouts |
| `stl/tests/snap/`, `stl/tests/tongues/` | — | corner fit check |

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

## Snap-fit (default)

Six cantilever fingers on the cover edge (2 per long side, 1 per short). Each finger is 8×10 mm with a **centered** 0.8 mm hook and a matching tight seat in the bezel wall — the usual FDM snap-fit, without growing the shell.

## Run

```bash
pip install -r requirements.txt
python case.py --pack-stl
python case.py --check --join snap
python case.py --check --join tongues
```

All sizes are in `P` at the top of `case.py`.

## Assumptions to confirm

- **USB-C plug room** (`bottom_extra`, 8 mm): measure a real flat 90° cable.
- **Speaker** 3525 or 3020.
- **Flush boxes**: double = 71 mm centres.
- **Fit**: try `stl/tests/snap/` first, then the full `print/` kit.

## Not in the model yet

- Microphone ducts and gaskets (only pinholes).
- Access to the ON/OFF lever.
- Power via the CAN header instead of USB-C (untested).
