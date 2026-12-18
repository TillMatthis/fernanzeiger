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

## Rest and night

The assistant lives in its space, the tile on the home page. It is lively while something happens, and when nothing does it idles, falls asleep, and then the panel dims. At night the panel sleeps (the night face). The settings are in `protocol/README.md`, "Rest and night"; the rules both clients run are in `design/rest/conformance/` and `design/motion/conformance/holds.json`.

**Something happens.** A touch, a message and a cue from the hub (`assistant`) each count as activity: they wake a dozing or sleeping assistant by day and start the count below again. A cue's state ends by itself: after the `returnMs` of its preset or sequence (`assistant-motion.json`: thinking 60 s, listening 30 s, speaking 20 s, waiting for an answer 90 s, an error 8 s, a warning or an alarm 30 s, the moods 3 to 10 s) the assistant is neutral again (`wach_neutral`), or shows the badge while a message waits. A bubble or a takeover keeps its own timing. A state without a `returnMs` lasts until the next cue.

| State | When | What shows |
| --- | --- | --- |
| Awake | Activity in the last `idle.doze_s` | The page, as usual. Backlight 100 %. |
| Idle (dozing) | By day, nothing for `idle.doze_s` (120 s; 0 never) | The page; the assistant plays `doest` and the clock is big again. A touch rouses it (`wach_neutral`) and counts as a tap. |
| Asleep by day | By day, nothing for `idle.sleep_s` (300 s; 0 never) | The page stays. The assistant plays `sleep_close` (eyes to the corner, big clock), then after a short settle holds still: no breath, no `z`. The backlight dims to `idle.sleep_brightness` (30 %). The first touch only wakes it (no tap); a message or a cue wakes it too. |
| Asleep | Quiet hours (`night.quiet`, 22:00 to 07:00) with `night_mode` `auto`, or `night_mode` `on` | The night face. Backlight `night.brightness` (10 %). |
| Awake at night | The first touch of a sleeping panel | The home page, backlight `night.wake_brightness` (50 %), until `idle.timeout_s` without a touch; then asleep again. |

`idle.timeout_s` (60 s) sends the panel to its home page before any of this, so the assistant is on screen when it dozes and sleeps.

**Night face.** A black screen with the assistant where its tile is on the home page, but without a card fill: the sleeping eyes and large clock are white. Falling asleep plays `sleep_close`: the eyes move to the corner and the clock grows large. After that the pose freezes (no breath, no `z`) so sleep costs almost no CPU. No rail, no page, nothing else open. Waking plays `wake`. A template with no assistant tile on its home page gets the assistant in the middle of the grid.

**The waking touch** only wakes: no tap on what is under the finger, and its drag and release do not reach the page either. It also sends the panel to its home page. Waiting messages then show: a badge that came in during the night plays again as a bubble (the `message` sequence) once `wake` is done. A takeover is answered by any touch and does not wake the panel.

**Cues while asleep at night.** A cue from the hub is ignored in the night face; only messages follow the rules below. A touched night panel is awake, and shows cues.

**Messages while asleep at night.** `info` and `normal`: a badge on the tile, the eyes stay shut. `important`: a badge, and the eyes play `doest` for 3 s, then sleep again. `critical`: the takeover over the night face at full brightness, `alarm`; after the tap the panel sleeps on.
