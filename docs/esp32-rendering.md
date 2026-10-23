# ESP32 rendering

Status: decided, being built. How the ESP32 panel draws the screen: what the first firmware measured on the board, what follows from it, and the budgets every renderer change is measured against. The client design is `docs/esp32-client.md`, the plan `docs/esp32-plan.md`, the board `docs/esp32-board-7b.md`.

## What is shared and what is not

Every client draws the same thing and may draw it its own way.

Shared, the contract: the template and the profiles (`protocol/`), colour, type and shape (`design/tokens.json`), the anatomy and behaviour of each widget kind (`design/widgets/`), the assistant's motion (`design/motion/`, with the conformance cases), and on the ESP32 the logic in `fz_core` (session, navigation, boards, calendar, the assistant controller).

Per client, the drawing. Android draws with its Canvas and the GPU. The ESP32 draws with LVGL in software and the P4's 2D unit. The look has to be the same in Gestalt, from a metre away; a pixel of anti-aliasing or font rendering is not a difference.

## What the first firmware measured

The first firmware (`fz_ui`) ported the Android drawing line by line: one LVGL object whose draw callback paints every widget in the area to redraw, as Canvas does. On the board (ESP32-P4 rev 3.2 at 400 MHz, 32 MB PSRAM, 600 × 1024 at 270°, LVGL 9.5, ESP-IDF 5.5.5), October 2026:

| Measured | Value |
| --- | --- |
| LVGL renders a full screen in | 25 slices; the draw callback runs once per slice |
| A tap (redraws the page) | 1.15 s at first; 70–150 ms on Home and about 480 ms on a page full of text after the fixes in #22 |
| The eye rasterizer, per frame | 70 ms for the whole tile at first; 20–42 ms for the eyes' own rectangle |
| The eyes, frames per second | 1–2 at first; 20–30 now |
| Our draw calls (rectangles, text, icons), per slice | about 3 ms |
| Internal RAM, visiting four pages | 97 KB free → 12 KB, then an assert in `xQueueTakeMutexRecursive` and a reboot (font caches; fixed by `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=1024`) |
| LVGL's own benchmark on the same board | 48–60 fps (`docs/esp32-board-7b.md`) |

A PC is 30 to 50 times faster per thread than the P4, so host tests and host benchmarks say nothing about speed on the board.

## What follows

1. **Redraw only what changed.** A whole-page redraw is the expensive case on this chip. A tap redraws one widget, a moving eye its own rectangle.
2. **Anything run per slice is paid 25 times.** Work belongs to a change, not to a draw call.
3. **Prepare once.** Fonts at the sizes of the type scale, icon masks, styles: made at boot or at build time, never per frame.
4. **No object opacity for effects.** `style_opa` below 255 makes LVGL draw the object into a layer first. Press feedback changes colours.
5. **Large allocations go to the PSRAM**; the internal RAM is for stacks and DMA.
6. **Measure on the board from the first slice of work**, with the same log in every build.

## Decisions

- **LVGL stays the engine.** The problems were in how it was used. No engine of our own, no driver repository: the vendor's board package is the driver layer.
- **A native LVGL renderer** (`clients/esp32/components/fz_lv`): retained LVGL objects, one class per widget kind, built from the template and styled from the tokens. LVGL tracks what changed. The app keeps its contract with the view (a picture in, intents out), so session, navigation, idle and the assistant stay as they are. The canvas renderer (`fz_ui`) stays buildable until the native one has every widget.
- **Transitions are instant.** A page switch shows the page; a sheet appears. A fade or slide comes only where the board shows it without a dropped frame.
- **Fonts** start as TrueType rendered once per size at boot (tiny_ttf, a fixed set of sizes, an explicit glyph cache). If glyph rendering shows up in the measurements, they become bitmap fonts generated at build time.
- **The eyes** stay our own rasterizer, drawn into their own rectangle and laid over the tile as an image. Next, in this order: half resolution scaled up by the 2D unit, then drawing on the second core.
- **The P4's 2D unit (PPA)** is switched on for LVGL and measured against software drawing.

## State of the native renderer

First version, in `clients/esp32/components/fz_lv`, chosen with `Fernanzeiger > Renderer` in `idf.py menuconfig` (native is the default; canvas is the old one):

- Native: the rail, one container per page shown by hiding the others, and the assistant tile (eyes, date, clock), light and switch tiles in every span (value, hint, bar, preset pills), the weather tile of one row, and the scene bar.
- Every other kind is the placeholder tile (the header and `—`). The overview, the dimmer, heating and details sheets, messages and the takeover are not drawn yet; their touches still work as before, so a sheet can be open without showing.
- Host tests: the home page matches the drawn one within 0.5 % of its pixels; a tap on the light redraws only the light tile; redrawing only what changed leaves nothing behind, and the eyes follow every move of the rig.

## Budgets

Every change to the renderer is measured on the board against these.

| What | Budget |
| --- | --- |
| Tap to visible press feedback | 50 ms or less |
| Page switch, full render of Home | 60 ms or less |
| The eyes | 30 fps or more, 15 ms or less per eye frame |
| Internal RAM after visiting every page three times | 64 KB or more free, not falling |
| Look | the same Gestalt as Android, judged on the panel from a metre |

## Measuring

The firmware logs every second: frames, LVGL render time, eye time, the time per kind of draw call, and free memory. The bench build (`FZ_BENCH` in `idf.py menuconfig`, under Fernanzeiger) taps through every page by itself and prints one summary to compare with the budgets.
