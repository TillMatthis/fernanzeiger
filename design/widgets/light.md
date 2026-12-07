# light, switch

Spans: 1×1, 2×1, 2×2. `entity_id` is one `light.*` or `switch.*`.

**Ink.** On: amber (`accent`, `ink`, `onAccent`). Off: the off tile (`surface`, `text`, `muted`). Unavailable: the off tile at 50 % opacity, value `—`.

**Anatomy.** The header (label from `options.label`, else the kind) and the icon (default `lightbulb`; foreground when on, secondary when off). The TODO chip on a placeholder.

| Span | Value |
| --- | --- |
| 1×1 | `An` / `Aus`, or the brightness as `N` + `%` when it is a dimmer and on. `semi`, `type.value`, tracking `value`, baseline `bottom − pad`. The `%` in `semi` `unit`, secondary, 2 px after the number. |
| 2×1 | As 1×1. A dimmer also has the hint `Dimmbar · Tippen auf Wert öffnet Regler` in `regular` `body`, secondary, at `bottom − pad`; when on the hint moves up 16 px and an 8 px bar sits at the bottom (radius 4, track in secondary at 35 %, fill in foreground). The value's baseline is then `bottom − pad − 28` (− 16 more when on). |
| 2×2 | Value in `type.valueL` at `top + 150` (the `%` at 28 px). A dimmer has preset pills along the bottom: `options.presets` (percent), else 0, 50, 100; 0 reads `Aus`, others `N %`. A pill is active when it matches the shown level (`Aus` when off). |

A light is a dimmer when the hub has reported a brightness for it, or the template marks it with `options.dimmer` or gives it `options.presets`.

**Tap.** A switch, or a light without brightness: toggles anywhere on the tile. A dimmer: on 1×1 the lower 72 px open the dimmer sheet and the rest toggles; on 2×1 the lower 112 px; on 2×2 the pills set their level, the band from `top + 72` to the pills opens the sheet, and the header toggles. An unavailable tile ignores taps.

**Long press.** The details sheet: page title, label, and the lines `Art`, `Entität`, `Zustand`, and `Helligkeit` for a dimmer, in `semi` `name`, 40 px apart from `top + 160`.

**Dimmer sheet.** Header `<PAGE> · LICHT` (or `SCHALTER`) at `top + 48`, the label in `display` `title` at `top + 96`. A vertical slider 160 px wide from `top + 112` to `bottom − 32`, `surface2`, filled from the bottom in `accent` to the level, with an 8 px `ink` knob 40 px in from each side. To its right, 40 px away: `HELLIGKEIT`, the level in `semi` `valueXl` at `slider.top + 140` with `%` in `unitXl`, and the preset pills (`options.presets`, else 0/25/50/75/100) 64 px high along the bottom under `VOREINSTELLUNGEN`.

**Optimistic.** A toggle or preset shows at once and is sent as `light.turn_on` / `turn_off` (`brightness` 0–255) or `switch.turn_on` / `turn_off`. An error `ack` puts the old state back; an `entity_delta` replaces it. While the finger is on the slider the shown level follows it, a level goes out at most every 150 ms, and the last one always on release.
