# Layout system

Status: the hub side is built: profiles, the check of a template against its profile, the template per frame, `hello.features` and `config.profile`. The clients' use of `config.profile` and the `nav` kind are not built.

One hub serves many clients with different screens: the 1280×800 Android frame, the 1024×600 ESP32-P4 panel, and later smaller room satellites. Today one screen's geometry is a set of constants in `PanelGrid.kt`, and the template schema fixes the grid at 6×4 (`col` ≤ 5, `row` ≤ 3, `w` in 1, 2, 4, 6). The hub loads one template file at startup (`FERNANZEIGER_TEMPLATE`) and sends it to every frame. A second panel size would copy the constants and the schema, and a second room would need a second hub.

This document replaces that with a layout system: one lattice, a screen profile per device class, a template written for one profile and one frame, and a hub that picks the profile of each frame and checks the template against it.

## Lattice

The unit `u` is 8 px. Every length in a profile (rail, margin, cell, gutter, tile padding, radius, icon box) is a whole number of units. Text sizes are not on the lattice; their line boxes are. The 1280×800 panel already complies: 112, 16, 24, 176 and 16 are all multiples of 8.

Profiles are written in logical px. `scale` maps them to device px and is 1 for every panel so far. It is reserved for a high-density panel.

## Screen profile

A profile is data in `protocol/profiles/<id>.json`, checked by a JSON Schema.

| Field | Meaning |
| --- | --- |
| `id` | `wall-1280x800`. |
| `width`, `height` | Device px. |
| `scale` | Device px per logical px. Default 1. |
| `rail` | `position` (`left`, `top`, `bottom`, or `none`), `size`, `item`. |
| `margin` | `x` and `y`, the space on each side of the content. |
| `grid` | `cols`, `rows`, `cell`, `gutter`. |
| `type_scale` | `regular` or `compact`. Picks the text size step. |

A unit test per profile checks these, as `PanelGrid.screenChecks` does today. The rail counts along the axis it takes space from: `rail_w` is the rail size for a `left` rail and 0 otherwise, `rail_h` is the rail size for a `top` or `bottom` rail and 0 otherwise. The rail size is 0 for `none`:

```
rail_w + 2 * margin.x + cols * cell + (cols - 1) * gutter == width
rail_h + 2 * margin.y + rows * cell + (rows - 1) * gutter == height
every length % 8 == 0
```

Derived: `pitch = cell + gutter`, a cell's origin is `x = left_rail + margin.x + col * pitch` and `y = top_rail + margin.y + row * pitch` (`left_rail` and `top_rail` are the rail size when the rail is on that side, else 0), and a span of `n` cells is `n * cell + (n - 1) * gutter`. These are the formulas in `PanelGrid` with the constants taken out. The content area is the screen without the rail; the overview and the sheets sit in it, so they never cover the rail.

On **Alles**, device **Einstellungen** is not a view and must not share the overview card treatment (page miniatures). It is a separate control below those cards; see `docs/esp32-client.md` (Device settings).

| Id | Screen | Rail | Margin x / y | Cell | Gutter | Grid |
| --- | --- | --- | --- | --- | --- | --- |
| `wall-1280x800` | 1280×800 | 112 | 16 / 24 | 176 | 16 | 6×4 |
| `wall-1024x600` | 1024×600 | 88 | 16 / 32 | 168 | 16 | 5×3 |
| `wall-600x1024` | 600×1024 | 88, bottom | 32 / 16 | 168 | 16 | 3×5 |

The first row is the current panel. The second is the 7 inch ESP32 board, which is a wall panel: it keeps the rail, with the same pages and the overview item as the Android frame, and it needs its own home template written for 5×3. The cell stays close to the 176 px tile, so widgets keep their proportions and nothing shrinks to fit more.

The third is the same 7 inch board mounted in portrait, which is how it hangs on the wall (`docs/esp32-board-7b.md`). At 600 px wide a side rail would take 15 % of the width and shrink the cells to 144 px, so the rail runs along the bottom: 3×5 cells of the same 168 px, 15 cells like the landscape 5×3, and an exact fit. A rail across the screen lays its items out left to right, with the overview button at the right end; a left rail stacks them top to bottom with the overview at the bottom. `top` works the same way along the top edge; no profile uses it yet.

The room satellites get a profile with `rail.position: none` when their panel is chosen.

Adding a size: choose rail, gutter, and cell so that both equations hold with whole-unit margins of at least 16 px. Not every size has an exact fit. 1024×600 is 128 by 75 units, and 75 is odd, so only an odd-height content block gives whole-unit margins on both sides. With a gutter of 8 to 24 px, margins of 16 to 40 px and a rail of 64 to 128 px there are 15 combinations. A small tool, `fz profile <width> <height>`, should list the candidates so nobody does this by hand.

## Selection

1. The frame says what it is in `hello.screen`.
2. The hub picks the profile whose `width` and `height` match. For a size it does not know it logs that and uses `wall-1280x800`, the profile every frame had before profiles existed. The frame letterboxes, as the Android frame does today with `PanelSpace`.
3. The hub loads the template for that frame (see below), checks it against the profile, and sends `config` with `profile` and `template`.
4. The frame draws from the profile and the cells of the template. It has no geometry constants beyond a cached copy of the last profile it received.

The strict parsers matter here. The hub schema has `additionalProperties: false`, `ProtocolJson.kt` on the frame rejects unknown fields, and the hub closes the session when `protocol_version` is not the envelope `v`. A new field in `config` would break the Android frame, and a protocol v2 would lock it out. The way through stays inside v1:

- `hello` gains an optional `features` array. The hub accepts it first. A frame that lists `layout_profile` gets `config.profile`; a frame that does not gets exactly what it gets today.
- The Android frame learns the feature when `PanelGrid` becomes a class built from a profile. Until then it receives the `wall-1280x800` template unchanged.

## Templates

A template is written for one profile and one frame. The hub does not transform it: no reflow, no overflow page, no priority. A smaller screen gets a smaller template, written for it.

- `profile` is the id the `col`, `row`, `w` and `h` were written for. The default is `wall-1280x800`, so every existing template stays valid.
- At load the hub rejects a template that does not fit its profile: a widget outside the grid, overlapping widgets, a span its kind does not support, or a `profile` that is not the one of the frame it is for. The frame then keeps the template it cached, and the hub logs the reason.
- The hub loads templates by frame from a directory (`FERNANZEIGER_TEMPLATES`, one `<frame_id>.json` per frame, read at start) and falls back to `FERNANZEIGER_TEMPLATE` for a frame that has no file. Before this, one file went to every frame, so a room with its own content could not exist.

A room satellite has no rail. Its front page is the assistant tile and the controls of that room, and "Alles" is a small `nav` tile in the grid that opens `__overview`. Anything else is the agent's job, by voice or message. At most a few more pages sit behind "Alles". A room template is therefore short, and setting up a room is the work that has to be quick: a command that writes `<frame_id>.json` into that directory from a base template, and a check that runs the same validation offline. Both are follow-ups; the layout system only has to make a room template small and checkable.

## Widgets

A widget kind draws into a box measured in cells and units, never in screen px. The spans a template may use are a property of the profile: 1×1, 2×1, 2×2, 2×3 and 4×2 where they fit, and the full-width bars of one row, two rows, and the whole grid (6×1, 6×2, 6×4 on the 6×4 grid; 5×1, 5×2, 5×3 on the 5×3 grid). A registry of spans per widget kind comes when a kind needs a span the others do not. The satellites need one new kind, `nav`: a 1×1 tile that opens a page (`options.page`, `__overview` for "Alles"). It is a normal widget, so the layout system needs nothing else for navigation without a rail.

## Where it lives

| Part | Change |
| --- | --- |
| `protocol/profiles/` | New. Profile JSON and its schema. Source of truth. |
| `hub/crates/proto` | Template `profile`, spans per profile, validation against a profile. Tests: the equations for every profile, a valid and an invalid template per profile in `protocol/fixtures`. |
| `hub/crates/server` | Picks the profile on `hello`, loads the template for the `frame_id`, sends `config.profile` to frames that listed the feature. |
| `clients/android` | `PanelGrid` becomes a class built from a profile. The current constants become the `wall-1280x800` file. |
| ESP32 client | Draws from the profile. See `docs/esp32-client.md`. |

## Open questions

- The satellite panel and its profile. A profile is added when the hardware is chosen; `fz profile <width> <height>` lists the candidates.
- What the pages behind "Alles" contain on a satellite, and how many there are.
- The 1024×600 home template for the wall panel: which of the 24 tiles of `protocol/templates/home.json` fit on 5×3, and what moves to another page.
