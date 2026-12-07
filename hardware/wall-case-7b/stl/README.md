# Print kits

> Internal documentation, not a setup guide for third parties.

Licence: [`../../LICENSE`](../../LICENSE). Private, non-commercial printing for personal use. No redistribution, selling, re-uploading, or publishing of modified versions.

**Start here:** `print/` (cantilever snap-fit). Each kit has bezel, plate, and **both** back covers — print **one** `back_cover_*` (3525 or 3020 for your speaker).

| Folder | What |
| --- | --- |
| `print/` | Default: cantilever snaps, equal rim, two boxes centered |
| `print_tongues/` | Same layout with legacy living-hinge tongues |
| `kits/snap/` | All snap layout variants |
| `kits/tongues/` | All tongue layout variants |
| `tests/snap/`, `tests/tongues/` | Corner fit checks |

Layout names under `kits/*/`:

| Folder | Front | Flush boxes |
| --- | --- | --- |
| `symmetric_single` | equal white rim | one box |
| `symmetric_double_left` | equal white rim | two boxes, unit left with the boxes |
| `symmetric_double_centered` | equal white rim | two boxes, centered |
| `asymmetric_*` | uneven white rim | same box options |
