# Ground-floor panel (EG)

> Internal documentation, not a setup guide for third parties.

Two frames share the same Home Assistant groups and scenes: the Android hall panel and the ESP32 7″ portrait wall panel.

| Frame | Template | Profile | Grid |
| --- | --- | --- | --- |
| `kueche-flur` | `protocol/templates/kueche-flur.json` | `wall-1280x800` (default) | 6×4 |
| `wand-7zoll-hochkant` | `protocol/templates/wand-7zoll-hochkant.json` | `wall-600x1024` | 3×5 |

Android sets `HubSettings.FRAME_ID` to `kueche-flur`. The ESP32 firmware embeds `wand-7zoll-hochkant` (`clients/esp32/main/CMakeLists.txt`) and uses that `frame_id` until the hub sends a template.

## Layout

### Android (`kueche-flur`, 6×4)

**Home.** Assistant + weather (with indoor climate band), six compact `room` tiles (tap toggles light; lower band / long-press opens the room sheet for brightness, optional colour, blinds), four `scene` cards, next calendar event.

**Räume.** Same six rooms as 2×1 tiles (light state + rollo line), all-blinds group, Alles-aus scene, scene row, next calendar.

**Kalender / Familie / Diagnose.** Unchanged roles.

Available tile sizes stay the profile spans: **1×1**, **2×1**, **2×2**, **4×2**, full-width bars. Scenes use **1×1** cards (not `scene_bar` pills). Rooms use **1×1** on Home and **2×1** on Räume.

### ESP32 portrait (`wand-7zoll-hochkant`, 3×5)

**Home.** Full-width assistant habitat **3×2**, six `room` tiles **1×1**, weather **1×1**, next calendar **2×1**. Scenes do not fit beside the rooms on this grid; they live on Räume.

**Räume.** All-blinds **2×1**, Alles-aus scene **1×1**, six rooms **1×1** (covers via the room sheet; the 3-column grid has no spare cells for 2×1 room rows plus scenes), four `scene` cards, next calendar.

**Kalender.** Week view full grid **3×5**. **Diagnose** stays hidden.

Allowed spans on this profile: **1×1**, **2×1**, **2×2**, **2×3**, and full-width **3×1** / **3×2** / **3×5**.

## Home Assistant entities to create

Create these **light groups** (Helpers → Group → Light group) so each room toggles every lamp in that room:

| Entity id | Suggested members (examples) |
| --- | --- |
| `light.flur` | Flur lights |
| `light.aussen` | Aussen / outdoor lights |
| `light.wohnzimmer` | e.g. `switch.wohnen_decke`, `switch.wohnen_wand`, `light.stehlampe` |
| `light.esszimmer` | e.g. `light.esstisch` |
| `light.kueche` | e.g. `light.kueche_spots`, `switch.kueche_leuchte`, `switch.kueche_arbeit` |
| `light.buero` | Büro lights |

**Covers** already known: `cover.kuche`, `cover.esstisch`, `cover.wohnen_links`. Add or rename:

| Entity id | Room |
| --- | --- |
| `cover.flur` | Flur |
| `cover.aussen` | Aussen |
| `cover.buero` | Büro |

**Scenes** (include blinds where you want them):

| Entity id | Role |
| --- | --- |
| `scene.eg_morgen` | Morning lights + blinds |
| `scene.eg_essen` | Dining |
| `scene.eg_film` | Film / dim living |
| `scene.eg_nacht` | Night |
| `scene.eg_alles_aus` | Everything off + blinds as you prefer |

Weather `weather.forecast_home`, climate `climate.home`, and the three calendars stay as in the templates.

Until a group or cover exists, its tile shows unavailable (`—`). Rename entity ids in the template if your HA names differ.

## Hub

Point `FERNANZEIGER_TEMPLATES` at a directory that contains both `kueche-flur.json` and `wand-7zoll-hochkant.json` (for example the repo’s `protocol/templates/`), set `FERNANZEIGER_HA_URL` / `FERNANZEIGER_HA_TOKEN`, restart the hub. The hub only sends a template when the frame’s screen profile matches (`600×1024` → `wall-600x1024` for the portrait panel).

```bash
export FERNANZEIGER_TEMPLATES=/path/to/fernanzeiger/protocol/templates
# or a single file for every unmatched frame:
# export FERNANZEIGER_TEMPLATE=/path/to/wand-7zoll-hochkant.json
```

Android discovers the hub via mDNS or a long-press on the empty rail for a manual URL. The ESP32 firmware joins Wi-Fi and the hub (`fz_net`); with no SSID, or if Wi-Fi or the hub fails, it keeps the embedded template and `demo::greet`. The same JSON is what the hub serves for `frame_id` `wand-7zoll-hochkant`.

## Preview without a hub

```bash
cmake -S clients/esp32/host -B build/esp32-host -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/esp32-host --target fz_sim fz_shots

build/esp32-host/fz_sim --demo
# or the real portrait template explicitly:
build/esp32-host/fz_sim --hub … --frame wand-7zoll-hochkant --profile wall-600x1024

build/esp32-host/fz_shots /tmp/shots
build/esp32-host/fz_shots /tmp/eg --pages protocol/templates/wand-7zoll-hochkant.json wand-7zoll-hochkant wall-600x1024 eg-portrait
```
