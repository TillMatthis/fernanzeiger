# ESP32 client: implementation plan

> Internal documentation, not a setup guide for third parties.

Status: plan. The portable core (`fz_core`) is built and tested on the host; nothing that needs the board is. What exists is listed under "Done without the board" below. The design is `docs/esp32-client.md`; the board checks and their results are `docs/esp32-bringup.md`; the repository layout and the client contract are `docs/clients.md`.

The first board is the ESP32-P4-WIFI6 7 inch panel. Every later ESP32 board, including the room satellites, is the same firmware with another board layer and another profile.

## Done without the board

`clients/esp32/components/fz_core`, with host tests (and an end-to-end check against a real hub) running in CI:

| Part | Plan step | State |
| --- | --- | --- |
| Strict JSON reader and writer | E2 | Done. |
| Protocol v1: every message, `SeqGate`, backoff; every file in `protocol/fixtures/` | E2 | Done. |
| Session: hello with features, snapshot, delta, config with profile and template, acks, cache | E2 | Done, including against a real hub. |
| Profiles (embedded) and the template with its validation | E2, E3 | Done. |
| Light and switch state with optimistic updates and rollback; the slider throttle | E3 | Done. |
| Assistant rig: loader, springs and tweens, idle, sequences, clock, taps | E4 | Done. Passes the shared conformance files. |
| Reference renderer for the eyes | S | Done as the readable version. Not yet measured on the board; that decides what gets optimised. |
| Scene, cover and climate state; weather, clock and calendar text and time; navigation, rail and overview geometry; the assistant controller with messages (ports of the Android logic, same tests) | E5 | Done. |
| The panel in LVGL (`fz_ui`): rail, pages, overview, every widget kind, the dimmer, heating and details sheets, the assistant tile with eyes, clock and messages, the takeover; touch; **bitmap fonts on ESP** (baked from `design/fonts` via `tools/gen_lv_fonts.py`); host still uses tiny_ttf for look tests; icons from `design/icons/lucide/icons.json` | E3, E4, E5 | Done on the host: image tests against pictures, behaviour tests through touches, `fz_shots`, and the simulator `fz_sim` against a real hub. Not yet on the board, so frame rate and touch feel are unknown (step S). |
| `design/widgets/`: one spec per widget kind | E3 | Done. |
| `hello.features` and `config.profile` in the hub (H1) | H1 | Done. |

First firmware (`clients/esp32/main`, built in CI): the ESP-IDF project for the board with the vendor BSP, `fz_ui` at 270° with the portrait template, and `fz_net` for Wi-Fi (C6 / esp-hosted), mDNS, and the `/frame` WebSocket into `fz::client::Session`. Without an SSID or when Wi-Fi/hub fails it keeps the embedded demo template. SNTP starts after association. Not yet on the board end-to-end: OTA slots, the assets partition, Improv provisioning, audio.

Not done, because it needs the board (or more firmware): confirming C6 / esp-hosted on hardware, OTA, assets, Improv, audio.

## Decisions

### Language: C++ on ESP-IDF

| Option | For | Against |
| --- | --- | --- |
| **C++17 on ESP-IDF** (chosen) | Espressif's own stack is C: the MIPI-DSI display driver, esp-hosted for the C6, the audio codec drivers, ESP-SR for echo cancellation and the wake word, OTA. C++ calls all of it directly. The rig runtime (`RigRuntime.kt`, `MotionLoader.kt`, about 1,500 lines of Kotlin) ports almost line by line into classes. The same code builds for the P4 and for an ESP32-S3 satellite. | Memory safety is on us: tests on the host and sanitizers there. |
| C | The same stack, the language of ESP-IDF itself. | The rig, the template model and the widget tree in plain C mean hand-written tagged unions and manual cleanup. More code for the same thing. |
| Rust (esp-idf-svc) | Same language as the hub; the `proto` crate could be shared. | The display, audio and speech parts are C components behind bindings, and support for the P4 in the Rust tooling is the part least likely to keep pace. The protocol is shared through `protocol/fixtures/` anyway, not through code. |
| Arduino, MicroPython, ESPHome | Fast start. | Arduino and MicroPython lag behind on the P4 and hide the parts we need (PSRAM placement, DSI, AFE). ESPHome owns the whole device and does not speak our protocol. |

Rules for the C++: C++17, no exceptions, no RTTI, no `iostream`. Errors are return values (`esp_err_t` or a small `Result`). Allocation goes through one allocator that puts large buffers in PSRAM. LVGL, ESP-IDF and JSON are used through their C APIs.

`docs/esp32-client.md` said "the C parser". With this decision it is the C++ parser; the doc is updated in the same change.

### Libraries

| Need | Library | Why |
| --- | --- | --- |
| Build, drivers, Wi-Fi, OTA | ESP-IDF, version pinned after bring-up | Vendor support for the P4. The version is whatever the vendor demo needs and the chip revision supports. |
| UI | LVGL 9 (9.2.2 on the host) through `esp_lvgl_port` | The standard on ESP32, runs on the host with SDL and headless for image tests. The panel draws itself through LVGL's draw API (`fz_ui/painter.h`), one object for the whole screen, so the Android drawing code ports line by line. |
| Fonts | Bitmap on ESP, TTF source in `design/fonts/` | On device: LVGL `lv_font_t` bitmaps from `clients/esp32/tools/gen_lv_fonts.py` (no runtime tiny_ttf — see `docs/esp32-memory-architecture.md`). Host look tests still use tiny_ttf from the same TTFs; LVGL 9.2's reader hides Libre Franklin's `GPOS` table there. |
| Wi-Fi on the P4 | `esp_wifi_remote` with esp-hosted (C6 over SDIO) | The P4 has no radio. |
| WebSocket | `esp_websocket_client` | IDF component, reconnect and ping built in. |
| Discovery | `mdns` component | Browses `_fernanzeiger._tcp` as Android does. |
| JSON | cJSON (ships with IDF) plus our own strict layer | cJSON parses; our layer rejects unknown fields, as the v1 contract requires. |
| Files | LittleFS on a data partition | Holds the motion file, fonts, icons and the template cache, replaceable without a new firmware. |
| Host tests | doctest, CMake | Header-only, quick, runs in CI without hardware. |

### Rendering the assistant

The eyes are drawn by our own anti-aliased rasterizer (a signed distance per shape: pill, oval, circle, half, bowl, crescent, tri, with rotation, squash, fill level, cut and outline) into a small ARGB buffer per eye, which LVGL then composites. Not with LVGL's vector API.

- It does not depend on the LVGL version or on a vector backend being enabled.
- It runs the same on the host, so the rig gets image tests against the Android output.
- An eye is at most about 60 × 160 px at 4×2, so the cost is small, and only the habitat box is redrawn.
- It works unchanged on a satellite without a 2D accelerator.

Whether this holds 20 fps on the P4 is measured before anything else is built on it (step S, below).

### Colour and buffers

RGB565 at first: the design is flat colour with no gradients, and it halves memory traffic against RGB888. Two partial draw buffers in internal RAM if they fit, else in PSRAM, plus the panel framebuffer in PSRAM. The bring-up benchmark (checklist section 7) can overturn this.

### Flash layout (32 MB)

| Partition | Size | Content |
| --- | --- | --- |
| `nvs` | 24 KB | Wi-Fi, hub URL, `frame_id`, device token |
| `otadata`, `phy_init` | 12 KB | IDF |
| `ota_0`, `ota_1` | 12 MB each | Two firmware slots. An update writes the other one; a failed boot falls back. |
| `assets` | ~7.9 MB | LittleFS: motion file, fonts, icons, cached template, profile and entities |
| `coredump` | 64 KB | Crash dump, sent to the hub after the next boot |
| free | rest | Sounds and audio prompts later |

Fixed in E6 (`clients/esp32/partitions.csv`): `ota_0` at 0x20000, `ota_1` at 0xC20000,
`assets` (LittleFS) at 0x1820000. Changing the table erases flash — boards flashed with the old
single-`factory` table must be reflashed once over USB.

### Tasks

| Task | Core | Owns |
| --- | --- | --- |
| `net` | 0 | Wi-Fi, mDNS, WebSocket, the protocol session. Parses on its own task. |
| `ui` | 1 | LVGL, the model (entities, template, profile), the rig. The only task that touches LVGL. |
| `audio` | 0 | Later for capture and `/audio`. One-shot UI/alert playback uses `fz_audio` (mixer ready on the host; codec out on the board still open). |

`net` and `ui` talk through two queues of parsed messages and intents, never through shared objects.

## Firmware layout

```
clients/esp32/
  CMakeLists.txt          ESP-IDF project
  sdkconfig.defaults
  partitions.csv
  main/                   app_main: wires the board, net and ui
  components/
    fz_core/              portable, no ESP-IDF, no LVGL
      proto/              envelope, messages, strict parser, SeqGate, backoff
      model/              entities, template, profile, cache format
      motion/             rig runtime: channels, springs, tweens, sequences, idle
      raster/             eye rasterizer
    fz_ui/                LVGL: grid from profile, rail, overview, one builder per widget kind, habitat
    fz_net/               Wi-Fi, mDNS, WebSocket, OTA, asset fetch
    fz_audio/             one-shot mixer + built-in samples (codec /audio later)
    boards/
      p4_wifi6_7in/       display, touch, backlight, codec for this board
      <satellite>/        later
  host/                   CMake build of fz_core and fz_ui for Linux and macOS
    tests/                fixtures, motion conformance, layout, image tests
    sim/                  SDL window: the real UI against a real hub, on a laptop
  tools/                  asset partition image
```

`fz_core` is the part that matters most for the future: it has no hardware in it, it builds everywhere, and it is the same for every ESP32 board.

## How you get it onto the board

You do not need ESP-IDF on your computer for normal use.

1. **Build the firmware locally.** GitHub Actions currently runs the hub, the Android unit tests, and the ESP32 host tests. It does not upload an APK or a firmware image. The merged image is `fernanzeiger-esp32-p4_wifi6_7in.bin` from `idf.py build`.
2. **First flash, once, over USB-C.** Either in Chrome with a web flasher page (ESP Web Tools; whether it supports the P4 is checked in E1), or with `esptool` alone (`pip install esptool`, one command). The same page asks for the Wi-Fi name and password (Improv over serial), so nothing is compiled in.
3. **After that, over Wi-Fi.** The hub keeps the newest image per board. The device fetches it when the hub announces one (`ota` feature), writes the other slot, restarts, and falls back if the new one does not come up. The USB cable is then only for recovery.
4. **Content never needs flashing.** Templates, entities and messages come from the hub at runtime. The motion file, fonts and icons live in the `assets` partition and are fetched from the hub when they change (`assets` feature), so a new animation needs no firmware.

For development I build and test everything in CI and on the host simulator. Anything that needs the board (frame rate, touch, Wi-Fi stability, audio) you run, from a short checklist per step.

## Steps

Each step is one or a few pull requests, with green CI and a short on-device checklist where hardware is involved. "Done" is what has to be true to move on.

### R. Repository (hub side, parallel to B)

R1 to R3 from `docs/clients.md` are done: `design/`, `clients/android/`, motion conformance files. Left on the hub side:

- **H1.** The hub accepts `hello.features`. A frame that lists `layout_profile` gets `config.profile`. Fixtures and schema follow.
  Done: Android unchanged; a test frame with features gets the profile.

### B. Bring-up (you, on the board)

`docs/esp32-bringup.md`. Pins the ESP-IDF version, the C6 firmware, the codec, and gives the first frame-rate numbers.
Done: the results table is filled in.

### E1. Skeleton

- `clients/esp32/` as above, ESP-IDF pinned to the bring-up version.
- Board layer for the 7 inch: display, touch, backlight, from the vendor's BSP.
- Wi-Fi through the C6, credentials from Kconfig / NVS (Improv still open). Time from SNTP after join.
- Partition table still single-slot; OTA slots and the assets partition come with E6.
- CI: host build and tests, the ESP-IDF build in the official IDF container, the merged image as an artifact.
- The screen shows the panel (demo or hub template) with the clock in Gravitas and the status dot.
Done on the host/CI side for networking code; on-device: flash, set SSID in menuconfig, confirm `/api/v1/frames` lists the panel.

### S. Spike: the eyes at speed

Before anything else is built on the renderer:

- Port the rig runtime to `fz_core/motion` and the rasterizer to `fz_core/raster`, enough for `wach_neutral`, blink, saccade, wander and `freut_sich`.
- Run it in a 4×2 habitat on the board and log fps, as `FzAssistant` does on Android.

Done: at least 20 fps steady with the clock, no tearing. If not, the options in order: smaller dirty area, RGB565 everywhere, the P4's 2D unit (PPA) for compositing, 30 → 20 fps for loops. That decision is made here, not in E4.

Result (October 2026): the first firmware drew the eyes at 1–2 fps, 20–30 fps after the fixes, and a tap redrew the whole page. The measurements, what follows from them and the decision for a native LVGL renderer with budgets are in `docs/esp32-rendering.md`.

### E2. Session and model

- Strict v1 parser and builder in `fz_core/proto`; every file in `protocol/fixtures/` passes on the host.
- mDNS discovery, manual URL, `hello` with features (`layout_profile`, `rest`, `entity_units`), `snapshot`, `config`, `entity_delta`, `ack`, `error`, `SeqGate`, backoff, stop on version errors. Board transport is `fz_net` + the existing session.
- Cache of template, profile and entities in `assets` still open; boot draws the embedded demo until the hub answers.
Done on the host (session + `fz_e2e`); on the board: connect, appear under `/api/v1/frames`, survive hub/router restart (checklist).

### E3. Layout and the first widgets

- Grid, rail and overview from the profile; pages and idle from the template.
- `light`, `switch`, dimmer with the slider sheet and presets (one `brightness` every 150 ms at most, the final value on release), optimistic state and rollback.
- `design/widgets/` specs for these kinds, written from the Android frame.
- Image tests on the host: each widget at each span against a reference image.
Done: `wand-7zoll.json` with real entity ids works on the board: lights toggle and dim.

### E4. The assistant, complete

- Every preset and sequence, the idle layer, the habitat clock (small, large, hidden), sleep with `z`, `assistant` cues from the hub, tap and five-tap.
- The ESP32 runtime passes `design/motion/conformance/`, the same files as Android.
Done: `fz assistant <preset>` and every sequence look the same on both panels side by side.

### E5. Widget parity

- `scene`, `scene_bar`, `cover`, `cover_group`, climate sheet, weather, calendar.
- Messages: badge, bubble with the `message` sequence, takeover, `message_ack`; alerts.
- Quiet hours and night colours as far as Android has them.
Done: everything `kueche-flur` uses works on a 5×3 template.

### E6. Operation

- OTA from the hub (`ota` feature): done — hub serves `GET /api/v1/firmware/<board>`(+`/bin`) from
  `FERNANZEIGER_FIRMWARE_DIR`, the frame polls it (fz_ota) and flashes the other slot
  (`partitions.csv` has `ota_0`/`ota_1`). Asset updates (`assets` feature): done — the hub serves
  `GET /api/v1/assets/<board>` (manifest) and `…/file/<name>` from `FERNANZEIGER_ASSETS_DIR`, the
  frame polls the manifest and writes sha256-verified files into the `assets` SPIFFS partition
  (`fz_assets`, version tracked in NVS `fz/assets_ver`).
- Crash dump and the last log lines sent to the hub after a crash; done — `coredump` partition
  (64 KB) + `fz_crash` upload to `POST /api/v1/frames/:id/crash`, stored under
  `FERNANZEIGER_CRASH_DIR`, listed at `GET /api/v1/crashes` and as `last_crash` in `/api/v1/frames`.
- On-device settings: done — „Einstellungen“ button below the overview screen cards (long-press on the rail stays as recovery) opens the settings overlay: read-only hub URL / `frame_id`, backlight slider (NVS `fz/bright`), Wi-Fi reset, pairing keypad. Hub URL / `frame_id` stay read-only for now.
- Night mode: done via the clock — the board has no light sensor (docs/esp32-bringup.md), so
  `fz::client::Rest` uses the `template.night.quiet` window (default 22:00–07:00) for the night face
  plus dimmed backlight, and doze/day-sleep idle dimming by day (`doze_s`/`sleep_s`). A Home
  Assistant sensor override is still open.
Done: a firmware and a motion change reach the board without a cable.

### E7. Voice

Hub first, device second, as in `docs/esp32-client.md`. The concept, the engines and the finer steps (V0 to V6) are in `docs/voice-concept.md`:

- Hub: `/audio`, the per-device token, start and end, STT, the agent bridge, TTS. Engines spike first: `deploy/voice/` (V0).
- Device: codec in and out, the ESP-SR front end (echo cancellation, noise suppression, voice detection), tap to talk on the assistant tile, presets `zuhoeren`, `denkt_laedt`, `spricht`, the microphone mark.
- Then sounds and announcements (`audio_out`), then the wake word.
Done: tap, speak, the answer plays on the panel, and an agent can make the panel speak.

### E8. Satellite

- Choose the board. Prefer one with an ESP32-P4 or ESP32-S3 and a microphone and speaker, so the same firmware and voice path apply.
- Its board layer, a `room-*` profile without rail, the `nav` widget, a room template.
Done: one room runs a satellite next to the wall panel on the same hub.

## Order and what runs in parallel

```
H1  ───────────────────────┐
B (you)  ──┬─ E1 ── S ── E2 ── E3 ── E4 ── E5 ── E6 ── E7 ── E8
           └─ (versions pinned)
```

H1 does not need the board and can start now. E1 waits for the bring-up results, because the ESP-IDF version and the board layer come from them. S comes right after E1 on purpose: if the eyes are too slow, the renderer changes before the rest depends on it.

## Risks

| Risk | Where it shows | Answer |
| --- | --- | --- |
| P4 revision not supported by the vendor's ESP-IDF | B | Use the version the demo uses; wait for a fix before E1. |
| esp-hosted on the C6 mismatched or unstable | B, E2 | Pin both sides; esp-hosted can update the C6 from the P4. |
| Eyes below 20 fps | S | The fallbacks listed in S. |
| Web flasher without P4 support | E1 | `esptool` from the command line. |
| Audio has no hardware echo reference | B, E7 | Software reference in ESP-SR; else half duplex (no listening while speaking). |
| Two clients drift apart | always | Fixtures, motion conformance and widget specs in `protocol/` and `design/`, run by both. |

## Open questions

- The ESP-IDF version and the chip revision: from the bring-up.
- STT, TTS and the agent bridge: proposed in `docs/voice-concept.md`, confirmed by its spike V0.
- The satellite hardware: at the start of E8.
