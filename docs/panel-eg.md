# Ground-floor panel (`kueche-flur`)

The Android frame in the hall uses template `protocol/templates/kueche-flur.json` and `frame_id` `kueche-flur` (`HubSettings.FRAME_ID`).

## Layout

**Home.** Assistant + weather (with indoor climate band), six compact `room` tiles (tap toggles light; lower band / long-press opens the room sheet for brightness, optional colour, blinds), four `scene` cards, next calendar event.

**Räume.** Same six rooms as 2×1 tiles (light state + rollo line), all-blinds group, Alles-aus scene, scene row, next calendar.

**Kalender / Familie / Diagnose.** Unchanged roles.

Available tile sizes stay the profile spans: **1×1**, **2×1**, **2×2**, **4×2**, full-width bars. Scenes use **1×1** cards (not `scene_bar` pills). Rooms use **1×1** on Home and **2×1** on Räume.

## Home Assistant entities to create

Create these **light groups** (Helpers → Group → Light group) so each room toggles every lamp in that room:

| Entity id | Suggested members (from earlier wiring) |
| --- | --- |
| `light.flur` | Flur lights |
| `light.auffahrt` | Auffahrt / outdoor lights |
| `light.wohnzimmer` | e.g. `switch.sonoff_10021936c7_1`, `switch.sonoff_1002198678_1`, `light.essentials_gu10_8` |
| `light.esszimmer` | e.g. `light.itius_e27_rgbw` |
| `light.kueche` | e.g. `light.essentials_gu10_7`, `switch.sonoff_1002199870_1`, `switch.sonoff_10020c9579_1` |
| `light.buero` | Büro lights |

**Covers** already known: `cover.kuche`, `cover.esstisch`, `cover.wohnen_links`. Add or rename:

| Entity id | Room |
| --- | --- |
| `cover.flur` | Flur |
| `cover.auffahrt` | Auffahrt |
| `cover.buero` | Büro |

**Scenes** (include blinds where you want them):

| Entity id | Role |
| --- | --- |
| `scene.eg_morgen` | Morning lights + blinds |
| `scene.eg_essen` | Dining |
| `scene.eg_film` | Film / dim living |
| `scene.eg_nacht` | Night |
| `scene.eg_alles_aus` | Everything off + blinds as you prefer |

Weather `weather.forecast_home`, climate `climate.zuhause_zone_1_circuit_0_climate`, and the three calendars stay as in the template.

Until a group or cover exists, its tile shows unavailable (`—`). Rename entity ids in the template if your HA names differ.

## Hub

Point `FERNANZEIGER_TEMPLATES` at a directory that contains `kueche-flur.json` (or set `FERNANZEIGER_TEMPLATE` to that file), set `FERNANZEIGER_HA_URL` / `FERNANZEIGER_HA_TOKEN`, restart the hub. The frame discovers the hub via mDNS or a long-press on the empty rail for a manual URL.
