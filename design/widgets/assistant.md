# assistant

Spans: from 2×1 up to the full grid; the motion file's size bucket (`2x1`, `2x2`, `4x2`, `6x2`, `fullscreen`) follows the tile's px size. Kind `assistant` (`habitat` is read the same). No entity.

The tile is the habitat of `../motion/assistant-motion.json`: its background, the eyes, the habitat clock, the sleeping `z` glyphs, all as that file and `../motion/conformance/` describe. The size bucket and scale follow the tile's px size. In the overview miniature and under a sheet the tile is a plain `cream` rectangle.

**Clock.** `options.clock`: `auto` (the preset decides), `small`, `large`, `hidden`. In `small` the date sits as a header label at the top left, scaled with the tile.

**Messages.** A `message_show` for this frame:

| Surface | On the tile |
| --- | --- |
| badge | An `accent` circle, radius 14, 28 px in from the top right, with the unread count (`9+` above nine) in `bold` 14 px, `ink`. |
| bubble | Plays the `message` sequence; the clock hides, then a box grows from the bottom right (30 % in from the left, 16 px inset, radius 16): `ink`, or `night.accent` for important. Title in `semi` 16 px, up to three lines in `regular` 18 px, `cream`. After its time (12 s normal, 30 s important) it becomes a badge. |
| takeover | Over the whole screen: the backdrop at 88 %, a `critical` card from 22 % to 78 % of the height, 48 px from the sides, title in `semi` 28 px, up to six lines in `regular` 22 px, `TIPPEN ZUM SCHLIESSEN` at the bottom. A tap anywhere acknowledges it. |

**Tap.** With a badge or bubble up, a tap acknowledges the message (`message_ack`). Otherwise the tile reacts (`bounce_happy`; five taps in ten seconds: `wuetend`) and an `event` `tap` goes to the hub. A long press opens the assistant bench where a client has one.

**Wander.** `options.wander` (default true) lets the eyes drift.
