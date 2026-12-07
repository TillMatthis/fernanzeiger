# ESP32 client

> Internal documentation, not a setup guide for third parties.

Firmware for the ESP32 panels. The design is `docs/esp32-client.md`, the plan `docs/esp32-plan.md`.

Nothing here needs a board yet. `components/fz_core/` is portable C++17 with no ESP-IDF and no LVGL, `components/fz_ui/` draws the panel with LVGL, and `host/` builds and tests both on a computer:

```bash
cmake -S clients/esp32/host -B build/esp32-host              # add -DFZ_SANITIZE=ON for ASan and UBSan
cmake --build build/esp32-host --parallel
ctest --test-dir build/esp32-host --output-on-failure
```

The first configure fetches LVGL 9.2.2 (git). `-DFZ_UI=OFF` leaves LVGL and everything that draws out. The host needs CMake, a C++17 compiler and zlib; the simulator also needs SDL2.

| Path | What |
| --- | --- |
| `components/fz_core/` | Portable core. One `CMakeLists.txt` serves the host build and the ESP-IDF component build. Includes `fz/hub_address.h` (URL / mDNS helpers). |
| `components/fz_audio/` | Portable one-shot mixer and built-in UI/alert samples from `design/sounds/` (PCM 16 kHz). Codec playback and `/audio` come later. |
| `components/fz_net/` | ESP-IDF only: Wi-Fi (C6), mDNS, WebSocket to `/frame`, NVS config. |
| `components/fz_ui/` | The panel in LVGL: `App` (the wiring, port of `FrameActivity.kt`), `PanelView` (state, touch and drawing, port of `FrameView.kt`, `FramePainter.kt`, `FeedPainter.kt`), `Painter` (Canvas-like drawing over LVGL's draw API), `Fonts` (bitmap on ESP from `generated/fonts/`, tiny_ttf on the host). |
| `host/` | Host build and tests (doctest, vendored in `host/third_party/`). The tests read `protocol/` and `design/` from the repository. |
| `host/ui/` | The demo hub and the 7 inch demo template, the headless display, `fz_shots`, the image tests (`ui/tests/`) and their pictures (`ui/golden/`). |
| `host/sim/` | `fz_sim`, the panel in a window. |

## The firmware (the board)

`CMakeLists.txt`, `main/`, `sdkconfig.defaults` and `partitions.csv` here are the ESP-IDF project for the ESP32-P4 7 inch board, pinned to ESP-IDF v5.5.5, the vendor BSP `waveshare/esp32_p4_wifi6_touch_lcd_7b` 3.0.1 and LVGL 9.5.0 (`main/idf_component.yml`). `fz_core` and `fz_ui` are the same sources the host build compiles. `fz_net` joins Wi-Fi through the on-board C6 (`esp_wifi_remote` / `esp-hosted`) and opens `/frame` to the hub. With no SSID (or if Wi-Fi/hub fails) the panel keeps the embedded demo template so it still boots.

```bash
cd clients/esp32
. ~/esp/esp-idf/export.sh                  # once per terminal
patches/apply-idf-patches.sh               # once per ESP-IDF checkout: the display freezes without it
idf.py set-target esp32p4                  # once
idf.py menuconfig                          # Fernanzeiger > Network: SSID, password, optional hub URL
# If you already had an sdkconfig from before Wi-Fi, force the DMA reserve (defaults do not override):
sed -i '' 's/^CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=.*/CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=131072/' sdkconfig
sed -i '' 's/^CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=.*/CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=256/' sdkconfig
grep -q '^CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y' sdkconfig || echo 'CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y' >> sdkconfig
idf.py -p /dev/cu.usbmodemXXXX build flash monitor
```

Boot must log `Reserving pool of 128K of internal memory` (not 32K). **Set a manual Hub URL** in menuconfig (`ws://<hub-lan-ip>:8787/frame`) while bringing Wi-Fi up — after the panel is up, free internal is often too thin for mDNS (the firmware skips discovery and stays on the demo template if so). LVGL allocates from PSRAM; fonts are baked bitmaps (regenerate with `python3 clients/esp32/tools/gen_lv_fonts.py`). The native renderer keeps only the hot page’s LVGL tree and refreshes Alles snapshots after enter (see `docs/esp32-memory-architecture.md`, `docs/esp32-rendering.md`).

### Wi-Fi and hub (first bring-up)

1. In `idf.py menuconfig` → **Fernanzeiger → Network (Wi-Fi and hub)**:
   - **WiFi SSID** / **WiFi password**: your 2.4 GHz network (the C6 has no 5 GHz).
   - **Hub WebSocket URL**: leave empty to browse `_fernanzeiger._tcp`, or set e.g. `ws://192.0.2.20:8787/frame`.
   - **Frame id**: default `wand-7zoll-hochkant` (must match a hub template).
2. Flash through the "USB TO UART" port. NVS keys under namespace `fz` (`wifi_ssid`, `wifi_pass`, `hub_url`, `frame_id`) override Kconfig after you write them; empty SSID → demo only.
3. On the hub host: run the hub so `/health` answers and mDNS announces (or use a manual URL). Confirm the frame under `GET /api/v1/frames`.

Monitor lines to expect:

- `fz_mem: pre-wifi` / `post-wifi`, then (if audio token set) `fz_codec: codec ready` **before** the panel UI. Bringing C6 or I2S up after MIPI/hub starves DMA and reboots (`sdio_rx_get_buffer` / `i2s_alloc_dma_desc`). See `docs/esp32-memory-architecture.md` Phase E.
- `panel up: wand-7zoll-hochkant on wall-600x1024, …` then `fz_mem: net-start` (or `demo-only` if no SSID).
- Then either `fz_mdns: found hub at ws://…` or `using configured hub …`.
- `fz_ws: connected to …` and `hub: session hello`.
- Every second: `NN.N fps, …`. Leave the monitor with `Ctrl+T`, `Ctrl+X`.

If Wi-Fi or the hub is missing, the log says it is staying on the demo template; the Home page of the embedded `wand-7zoll-hochkant` JSON still runs. What to look at on the board:

- Against a hub: live entities for that frame; the hub lists the panel in `/api/v1/frames` with features `layout_profile`, `rest`, `entity_units`.
- Demo fallback: eyes moving, clock, rail along the bottom.
- Touch: tap a rail item, then the light tile. Each point is logged as `touch x y (down|up)` in the 600 × 1024 picture. If it lands elsewhere, change `Fernanzeiger > Touch` in `idf.py menuconfig` (swap, mirror x, mirror y; the defaults are swap and mirror x, as measured on the board at 270°).

**The renderer.** `Fernanzeiger > Renderer` in `idf.py menuconfig` picks how the panel is drawn: native (LVGL objects per tile, `components/fz_lv`, the default) or canvas (one object that draws everything, `components/fz_ui`). What the native one covers so far is in `docs/esp32-rendering.md`.

**The bench.** While the renderer is being built (`docs/esp32-rendering.md`) the firmware runs a bench about 4 s after boot: it taps every rail item three times and the light on the home page by itself, then logs one block starting `---- bench:` with the time from tap to shown screen, the render times per page, the eye frames and the internal RAM, each against its budget. It ends with twelve seconds on the home page, the eyes first at full and then at half resolution. Copy that block. After `bench done` the panel is yours. `Fernanzeiger > Bench` in `idf.py menuconfig` switches it off.

GitHub Actions does not build this IDF project. `.github/workflows/ci.yml` runs the host tests (`clients/esp32/host`) only. Build and flash the board locally: `idf.py build` then `esptool.py --chip esp32p4 write_flash 0x0 build/fernanzeiger-esp32-p4_wifi6_7in.bin` (the merged image, at offset 0x0).

## The panel on your computer

```bash
# macOS: brew install cmake ninja sdl2      Debian/Ubuntu: sudo apt install cmake ninja-build g++ libsdl2-dev zlib1g-dev
cmake -S clients/esp32/host -B build/esp32-host -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/esp32-host --target fz_sim

build/esp32-host/fz_sim --demo                                   # no hub needed: demo template and data
build/esp32-host/fz_sim --hub 192.0.2.20:8787                  # your hub, as the frame "wand-7zoll"
build/esp32-host/fz_sim --hub fernanzeiger.local:8787 --frame kueche-flur --profile wall-1280x800
```

The mouse is the finger; a long press is holding the button. `--zoom 2` doubles the window. Against a hub, the simulator says `hello` like the board will (`layout_profile`, `rest`, `entity_units`), gets the template the hub has for its `frame_id`, and shows up in `/api/v1/frames`; agents can drive it through the API.

`fz_shots <dir>` writes a picture of every scene (each page, the sheets, a message, an alarm, the 10 inch template) without a window. CI uploads them as the `esp32-screens` artifact. `fz_shots <dir> --pages <template.json> <frame_id> <profile> <prefix> [native]` shoots every page of one template (the rail pages and the overview), for looking at a real template on a profile.

## Image tests

`fz_ui_tests` renders the panel headless and compares each widget at each span, the rail and the sheets with `host/ui/golden/*.png`, and drives the app with touches (toggle, dimmer drag, scenes, covers, heating, navigation, idle, messages). After a deliberate change to how something looks, write the pictures anew and look at the diff before committing:

```bash
FZ_UPDATE_GOLDEN=1 build/esp32-host/fz_ui_tests
```

A failing comparison writes the picture it got to `FZ_RENDER_DIR` (CI uploads it as `esp32-ui-diff-*`).

What is in `fz_core`:

| Part | What |
| --- | --- |
| `fz/json.h` | A strict JSON reader and writer. |
| `fz/proto.h` | Protocol v1: every message, parse and build, `SeqGate`, `ReconnectBackoff`. Runs every file in `protocol/fixtures/`. |
| `fz/motion_primitives.h` | Easing, springs and tweens, the shape swap, the blink curve, the seeded random source. |
| `fz/motion_doc.h` | `assistant-motion.json` as typed data, with the rig defaults; the tolerant loader. |
| `fz/rig.h` | The rig simulation: the habitat clock, idle (blink, saccade, wander), sequences, `RigRuntime`. Passes `design/motion/conformance/`. |
| `fz/taps.h` | Tap reactions and the frame pacing rule. |
| `fz/model.h` | Screen profiles (embedded from `protocol/profiles/` at build time) and the frame template: parse, validate against a profile, cell geometry. Runs every file in `protocol/templates/`. |
| `fz/controls.h` | Optimistic state for lights and switches (`TileBoard`) and the dimmer slider throttle. |
| `fz/session.h` | The conversation with the hub with no socket in it: hello, snapshot, delta, config, acks, the sequence gates, the version errors, the backoff, the cached template. The transport feeds in events and carries out the actions it returns. |
| `fz/boards.h` | Scenes (the 1.2 s highlight), covers (motion, group aggregate, tap operation), climate (optimistic setpoint and mode, drag). |
| `fz/panel.h` | Decisions and geometry the panels share: what a tap on a tile does, dimmer presets, pills, the rail, the overview cards and the sheets for a profile, the week calendar, the panel's ease. |
| `fz/nav.h` | Page, overview, overlay and details navigation, and the idle timeout. |
| `fz/assistant.h` | The tile's controller: cues, messages (bubble, badge, takeover), the clock layout, taps. |
| `fz/text.h`, `fz/time.h`, `fz/calendar.h` | The German strings (climate, weather, clock face, labels), calendar time with the Central European DST rule, and the calendar filters, week and event placement. Ports of the Android widget logic with the same tests. |
| `fz/theme.h` | `design/tokens.json` (embedded at build time): colours, tints, the calendar palette, font files, the type scale, the shape constants. |
| `fz/icons.h` | `design/icons/lucide/icons.json` (embedded): the SVG path subset Lucide uses, and a stroke rasterizer to an anti-aliased mask. |
| `fz/raster.h` | The reference renderer for the eyes: anti-aliased, no GPU, every shape, the rounded fill, the ring. Set `FZ_RENDER_DIR` and run the tests to get `presets.png`, all 24 presets on a sheet. |

What is in `fz_audio`:

| Part | What |
| --- | --- |
| `fz/audio/sound.h` | Sound ids (`tick`, `listen`, `soft`, `chime`, `alarm`), message-priority defaults, and the embedded PCM samples from `design/sounds/`. |
| `fz/audio/mixer.h` | One-shot mixer: volume, quiet hours (mute all but `alarm`), priority preemption, pull `render()` into a PCM buffer. |

Code rules (`docs/esp32-plan.md`): C++17, no exceptions, no RTTI, no `iostream`. Errors are return values.

End to end, against a real hub:

```bash
cmake --build build/esp32-host --target fz_e2e
clients/esp32/host/e2e/run.sh build/esp32-host/fz_e2e      # builds the hub with cargo if no binary is given
```

`fz_e2e` plays a 1024×600 panel named `wand-7zoll` with a small WebSocket client (`host/e2e/net.h`, host only). It checks the greeting, the profile and template, the features the hub lists, and that an assistant cue and a message sent through `/api/v1` reach the session.

**Rest and night.** The assistant dozes after five minutes without a touch; in quiet hours (22:00 to 07:00 by default) or with `night_mode` on, the panel shows the night face and dims its backlight, and the first touch only wakes it (`design/widgets/assistant.md`, "Rest and night"). The firmware has no hub and no network time yet, so it starts at the demo clock (11:07) and never reaches quiet hours by itself: a long press on the rail background plays the hub's part and cycles `night_mode` on, off, auto (the log shows which).

**A freeze restarts the panel.** The UI task is watched (5 s): if it stops ticking, the chip prints `UI task stopped; the last stage was: <stage>` (`overview:snapshot`, `native:draw-eyes`, `lvgl:render`, ...) and restarts. Paste that line when it happens.
