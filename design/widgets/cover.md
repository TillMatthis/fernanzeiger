# cover, cover_group

Spans: 1×1, 2×1, 2×2. `cover` has one `cover.*`, `cover_group` a list.

**State.** A group shows its members together: a moving member first (opening or closing), else open if any member is open, else closed. Members the hub has not reported or reports unavailable are left out; with none left the tile is unavailable. The position shows only for a single open cover between 1 and 99.

**Ink.** Amber while open or moving, the off tile when closed, 50 % when unavailable. Icon `blinds`, foreground on amber.

**Value.** `N` + `%` for a partly open cover, else `Offen`, `Zu`, `Öffnet`, `Schließt` or `—`, in `semi` `value` (`valueL` on 2×2). Baseline `bottom − pad`, `top + 150` on 2×2, and `bottom − pad − 62` when the tile has buttons.

**Buttons.** Tiles two cells wide have pills along the bottom: `options.buttons` (`open`, `stop`, `close`, in that order or another), else `Auf`, `Stopp`, `Zu` (a group: `Auf`, `Zu`). The pill of the running direction is active.

**Tap.** A button sends its call (`cover.open_cover`, `cover.stop_cover`, `cover.close_cover`) to every member. A tile without buttons stops a moving cover and otherwise opens a closed one and closes an open one. Nothing happens while an id is `TODO` or no member is usable. There is no optimistic state: the hub's deltas move the tile.
