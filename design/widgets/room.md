# room

A room is one primary light (or light group) plus optional blinds. Spans: 1×1, 2×1, 2×2. `entity_id` is one `light.*` or `switch.*`. `options.cover` is one cover id or a list. `options.color` (bool) shows colour presets in the room sheet. `options.dimmer` / `options.presets` mark the light dimmable before Home Assistant reports brightness. Icon from `options.icon` (default `lightbulb`).

**Ink.** As a light: amber when on, the off tile when off, 50 % when unavailable. A cover that is open or moving does not change the ink.

**Anatomy.** Header and icon as on every tile. The TODO chip when the light id or any cover id starts with `TODO`.

| Span | Value |
| --- | --- |
| 1×1 | `An` / `Aus`, or brightness `N` + `%` when the light is a dimmer and on. |
| 2×1 | As 1×1. With a cover, a second line in `regular` `body`, secondary: `Rollo offen` / `zu` / `öffnet` / `schließt` / `—`. |
| 2×2 | Value in `type.valueL` at `top + 150`. Cover line at `bottom − pad − 62` when there is a cover. No preset pills on the tile (those live in the sheet). |

**Tap.** Toggle the light anywhere on the upper part of the tile. The lower band (72 px on 1×1, 112 px on wider tiles) opens the room sheet. An unavailable light ignores taps. Long press opens the same room sheet (not the plain details sheet).

**Room sheet.** Same panel size as the dimmer sheet. Header `<PAGE> · RAUM`, the label in `display` `title`. Left: the brightness slider when the light is a dimmer (else omitted). Right of the slider: `HELLIGKEIT`, the level, and the brightness presets (`options.presets`, else 0/25/50/75/100). With `options.color`: a `FARBE` row of four pills — Warm `[255,180,80]`, Neutral `[255,220,180]`, Cool `[180,210,255]`, Soft `[255,120,160]` — that call `light.turn_on` with `rgb_color`. With covers: an `ROLLO` row of `Auf` / `Stopp` / `Zu` that call the cover services on every member. A `TODO` cover id stays inert.

**Optimistic.** Light toggle, brightness and colour follow the light rules. Cover calls have no optimistic state.
