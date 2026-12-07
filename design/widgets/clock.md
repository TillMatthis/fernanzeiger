# clock, title

**clock.** Spans: 1×1, 2×1, 2×2, 4×2. No entity. The tile in its tint.

The time `HH:MM` at the bottom left: `display` at `clock` (4×2), `clockL` (2×2), `clockM` (2×1), and `semi` `value` on a 1×1. The face size is that token, capped so the widest `HH:MM` (`00:00`) fits in `tileWidth − 2·tilePad` using `type.clockFit` (`displayEm` / `semiEm`) — the same rule on every profile cell (168 and 176), so the right pad stays and digits are not clipped. Baseline `bottom − pad − 8`, or `bottom − pad − 36` with a greeting (`options.greeting` or `options.subtitle`) in `semi` `unit` at `bottom − pad`. On two rows the date (`DONNERSTAG, 15. OKTOBER`) as a header label, and on tiles two wide the week (`KW 42`) right-aligned; `options.show_date` and `options.show_week` turn them off.

**title.** Spans: any. The `surface` tile with `options.text` in `display` `title` at `top + pad + 36`, and `options.subtitle` in `regular` `body`, `muted`, at `bottom − pad`.
