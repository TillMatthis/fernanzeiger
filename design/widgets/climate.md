# climate and the heating sheet

**climate.** Spans: 1×1, 2×1, 2×2. `entity_id` is one `climate.*`.

The `surface` tile (50 % when unavailable). Label (`options.label`, else `Heizung`) at `top + 30`, at most 46 % of the width. A mode pill at the top right, 28 px high, radius 14, at least 64 px and at most 48 % of the width: the mode in capitals (`AUTO`, `HEIZEN`, `AUS`, …), `bold` 12 px; `accent` with `ink` text while `hvac_action` is `heating`, else `khaki` with `cream`. The room temperature in `mono` (`valueL` on two rows, else `value`), amber while heating, at `top + 160` on two rows, else `bottom − pad − 28`. Under it `Soll 21,0°` in `regular` `body`, `muted`.

A tap anywhere opens the heating sheet. Long press: details with `Modus`, `Soll`, `Ist`.

**Heating sheet.** `HEIZUNG`, then the entity's name in `display` 40 px. A slider like the dimmer's for 15–25 °C, filled to the setpoint, ending 16 px above the preset row. To its right: `SOLL`, the setpoint in `mono` 96 px at `slider.top + 120`, `Ist 20,6°` under it. Two rows of pills, 64 px high: presets `Eco 18°`, `Normal 20,5°`, `Komfort 22°` (active when the setpoint snaps to it) 76 px above the modes `Auto`, `Heizen`, `Aus` (active for the current mode).

**Optimistic.** The slider snaps to 0.5° steps; while dragging it shows the finger and sends at most every 150 ms (`climate.set_temperature`, `temperature` in °C), always once on release. A preset sends at once. A mode sends `climate.set_hvac_mode`. Both show at once and roll back on an error `ack`.

**Indoor band.** A `weather` tile with `options.climate` and two rows draws this entity's room temperature in its bottom 64 px; see [weather.md](weather.md).
