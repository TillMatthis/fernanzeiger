# weather

Spans: 1×1, 2×1, 2×2. `entity_id` is one `weather.*`; the hub sends its `forecast`.

The tile in its tint, `indigo` by default.

**One row (h = 1).** The condition icon (`sun` for clear, `zap` for lightning, `droplet` for rain, snow and hail, `triangle-alert` for exceptional, else `cloud`) 32 px at the top right. The temperature in `semi` 48 px at `top + 96`. The day's high and low (`15,2° / 8°`) in `regular` `body`, secondary, at `bottom − pad`.

**Two rows.** Label (`options.label`, else `Wetter`) at `top + 30`, the icon 32 px at the top right. The temperature in `semi` 56 px at `top + 110`. The day's line at `top + 140` in `regular` `body`, secondary: the condition, or `Regen ab 15 Uhr` when rain comes later today. On a tile two wide, three days (`DO`, `FR`, `SA` and their highs in `semi` `unit`) in equal columns, 56 px above the bottom (or above the band).

**Indoor band.** With `options.climate` (an entity id) the bottom 64 px read `Innen` in `regular` `body`, `muted`, and `20,6° · Heizen` in `mono` 22 px, amber while that entity is heating. A tap on the band opens the heating sheet.

No tap on the rest of the tile.
