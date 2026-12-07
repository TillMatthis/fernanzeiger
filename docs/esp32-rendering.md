# ESP32 rendering

> Internal documentation, not a setup guide for third parties.

Status: decided, being built. How the ESP32 panel draws the screen: what the first firmware measured on the board, what follows from it, and the budgets every renderer change is measured against. The client design is `docs/esp32-client.md`, the plan `docs/esp32-plan.md`, the board `docs/esp32-board-7b.md`.

**Memory / Wi‑Fi capacity:** see `docs/esp32-memory-architecture.md` — bitmap fonts on ESP, LVGL heap in PSRAM, one hot page + static Alles (implemented; board soak still required).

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
5. **LVGL's heap goes to PSRAM** (`main/lv_mem_psram.cpp`). Runtime tiny_ttf (and its DRAM mutex locks) is gone on ESP — fonts are flash bitmaps — so the old ≤1 KB DRAM cage for font-cache locks is no longer the default. Internal DRAM stays reserved for C6 SDIO DMA.
6. **Measure on the board from the first slice of work**, with the same log in every build.

## Decisions

- **LVGL stays the engine.** The problems were in how it was used. No engine of our own, no driver repository: the vendor's board package is the driver layer.
- **A native LVGL renderer** (`clients/esp32/components/fz_lv`): retained LVGL objects, one class per widget kind, built from the template and styled from the tokens. LVGL tracks what changed. The app keeps its contract with the view (a picture in, intents out), so session, navigation, idle and the assistant stay as they are. The canvas renderer (`fz_ui`) stays buildable until the native one has every widget.
- **Transitions are instant.** A page switch shows the page; a sheet appears. A fade or slide comes only where the board shows it without a dropped frame.
- **Fonts** on ESP are LVGL bitmap fonts baked at build from `design/fonts` (`clients/esp32/tools/gen_lv_fonts.py`). The host may keep tiny_ttf for golden look tests against the same TTFs.
- **The eyes** stay our own rasterizer, drawn into their own rectangle and laid over the tile as an image. Next, in this order: half resolution scaled up by the 2D unit, then drawing on the second core.
- **The P4's 2D unit (PPA)** is switched on for LVGL and measured against software drawing.

## State of the native renderer

In `clients/esp32/components/fz_lv`, chosen with `Fernanzeiger > Renderer` in `idf.py menuconfig` (native is the default; canvas is the old one). It draws everything the canvas renderer draws for the portrait template:

- The rail, **one hot page** (cold page LVGL trees are torn down so internal RAM stays free for C6 SDIO), and every widget kind of the template: the assistant (eyes, date, clock, the message badge and bubble), light and switch tiles in every span (value, hint, bar, preset pills), cover, cover group and scene tiles, the scene bar, weather tiles in every span (with the forecast row and the indoor band), clock, title and climate tiles, and calendar tiles: today in every span, and the week with its filter pills, day headers, hour lines and events. Kinds the template does not use yet (such as `diag`) are the placeholder tile, as on the canvas. Rebuilding a page on switch stays inside the page-switch budget.
- Rows, events and day headers come from a pool per tile; an object is made the first time the data needs it and hidden when it does not, so a page never holds more objects than its fullest state. LVGL allocates from PSRAM (`CONFIG_LV_USE_CUSTOM_MALLOC`, `main/lv_mem_psram.cpp`); the week page is about 60 objects. ESP fonts are flash bitmaps (no boot prewarm); the host still prewarms tiny_ttf for look tests.
- The dimmer and heating sheets, the details sheet and the takeover, shown at once (no slide). Dragging a slider redraws the slider, the level and the tile behind the backdrop.
- The overview (**Alles**): static card layout; header and cards appear at once (tappable immediately). After enter, page pictures refresh in one pass — a **scratch** tree per card, RGB565 snapshot in PSRAM, shrink, tear down — then hold while browsing (no live mini-page remints). On the board a picture took about 115 ms in one tick with ARGB and blending (the first one delayed the overview itself to 151 ms); both halves are now logged separately. Dashed outlines (a hidden page, a TODO chip) are painted once into small pictures, since LVGL has no dashed rounded borders.
- The assistant tile follows the rig every tick (background, clock, date, message), through the same setters that touch nothing when nothing changed.
- The eyes are painted on the second core into a back buffer and shown on a later tick (`Fernanzeiger > Paint the eyes on the second core`), at half resolution and stretched back by LVGL (`Fernanzeiger > Paint the eyes at half resolution`, on): 10 ms a frame instead of 36 ms, with softer edges, judged acceptable on the panel.
- Host tests: every page of the portrait template, the sheets, messages, the takeover and the week's filters match the drawn panel to within 200 pixels (most to the pixel); the overview within 2 % (its pictures are the pages made small, the canvas draws them again small); a tap redraws only the tile it changes; redrawing only what changed leaves nothing behind, and the eyes follow every move of the rig.

## The second bench (native renderer complete, October 2026)

| Measured | Value |
| --- | --- |
| Press feedback on a light | 4.8 ms avg, 6.2 ms max |
| Tap to page shown | 20–40 ms avg, 53 ms max; page render 16–34 ms avg, 41 ms max |
| Internal RAM | 193 KB at start, 174 KB after every page three times, flat (LVGL in the PSRAM) |
| The eyes at full resolution, painted on core 1 | 36 ms per frame |
| The eyes at half resolution | 9.9 ms per frame, 44 fps |
| Overview | 151 ms to show; 115 ms per page picture (fixed since, see above) |

## The display freeze (October 2026)

**What the board did.** After a tap on the assistant, or when `night_mode` changed, the screen stopped. Five seconds later the task watchdog restarted the chip, and the log said `UI task stopped; the last stage was: lvgl:render`, with both cores in their idle tasks. So the UI task was not looping: it was blocked inside LVGL's render, nine times in one session, with the same register dump each time. On the earlier firmware the same freeze was the "lock up" of the bench after about 35 s.

**Why.** The adapter (`espressif/esp_lvgl_adapter`) rotates every part LVGL renders into the frame buffer with the PPA, the chip's pixel accelerator, and waits for the transaction. The firmware has exactly the combination its README names: ESP32-P4, `TRIPLE_PARTIAL` tear avoidance, rotation (270°). The PPA driver of ESP-IDF 5.5.5 (`esp_driver_ppa/src/ppa_srm.c`) has a workaround for a hardware bug ("DIG-734") that picks the macroblock order from the size of the region. For some region sizes the transaction never finishes, so the flush never returns. Which sizes appear depends on what moved: the eyes after a tap, the whole tile when the night face comes or goes. Espressif's fix is to take the workaround out and always set `bypass_mb_order`.

**The fix.** `clients/esp32/patches/idf-v5.5.5-ppa-srm-hang.patch` is that fix for ESP-IDF 5.5.5 (Espressif's own patch is for 6.0 and does not apply). `patches/apply-idf-patches.sh` applies it, CI runs it before the build, and the project's `CMakeLists.txt` refuses to configure with an ESP-IDF that does not have it. The firmware also now records `lvgl:flush` and `lvgl:flush-wait` while LVGL hands a part to the display: if the freeze comes back with `lvgl:render` it is in drawing, with `lvgl:flush` it is in the adapter.

**Not changed:** `CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=2`. The adapter advises one draw unit when the PPA is used for blending; the BSP turns that off, so only rotation uses it.

## Budgets

Every change to the renderer is measured on the board against these.

| What | Budget |
| --- | --- |
| Tap to visible press feedback | 50 ms or less |
| Page switch, full render of Home | 60 ms or less |
| The eyes | 30 fps or more, 15 ms or less per eye frame |
| Internal RAM after visiting every page three times | 64 KB or more free, not falling |
| Internal RAM after Wi-Fi + Home (C6 SDIO up) | 64 KB or more free; largest DMA block ≥ 4 KB |
| Look | the same Gestalt as Android, judged on the panel from a metre |

## RAM and PSRAM (Wi-Fi on the C6)

Internal DRAM is scarce once esp-hosted SDIO is up. The rules the firmware follows (see `docs/esp32-memory-architecture.md` Phase E):

1. **DMA owners at boot** (`main/main.cpp`): Wi‑Fi/C6 SDIO first, then I2S codec (if voice token set), then display. Never claim I2S on tap.
2. **`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=131072`** and **`ALWAYSINTERNAL=256`** so SDIO keeps a DMA pool and medium hub/session strings prefer PSRAM.
3. **LVGL heap in PSRAM** (`main/lv_mem_psram.cpp`); bitmap fonts in flash — no tiny_ttf DRAM freelist. Optional `-DFZ_LV_DRAM_POOL=1` only for A/B if an OSAL lock still needs DRAM.
4. **One hot page** and **static Alles snapshots** (`fz_lv`): cold trees are not kept; overview refreshes once after enter.
5. **Hub URL skips mDNS** when configured; after a one-shot discovery, `mdns_free()` tears the stack down so its RX buffers do not fight SDIO. Dial gates in `fz/net/mem_budget.h`.
6. **Hosted SPIRAM mempool** (`CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM`) needs a hosted build that defines that Kconfig (historically ≥ 2.12.8 / wifi_remote ≥ 1.3.1) and `CONFIG_CACHE_L2_CACHE_LINE_64B` (128 B L2 + SPIRAM mempool breaks SDIO TX). We still ship Waveshare’s **1.4.*** / **1.2.5** pair with **128 B** L2 — registry tip hosted **3.0.x** is a co-processor rewrite, not an in-place bump. Details and enable recipe: `docs/esp32-memory-phase-f.md` §4.

## Measuring

The firmware logs every second: frames, LVGL render time, eye time, the time per kind of draw call (canvas), the overview's page pictures (native), and free memory. The bench build (`FZ_BENCH` in `idf.py menuconfig`, under Fernanzeiger; off by default) taps through every page by itself and prints one summary to compare with the budgets.
