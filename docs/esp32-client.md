# ESP32 client

Status: core and UI run on the host; board firmware draws the panel and can join Wi-Fi / the hub via `fz_net` (see `clients/esp32/README.md`). The step-by-step plan is `docs/esp32-plan.md`; the repository layout and the client contract in `docs/clients.md`; the facts about the 7 inch board in `docs/esp32-board-7b.md`.

The base for all ESP32 clients is the ESP32-P4-WIFI6 7 inch touch display board: ESP32-P4 with an ESP32-C6-MINI for Wi-Fi 6 and Bluetooth 5, a 1024×600 IPS panel on MIPI-DSI with 5-point capacitive touch, 32 MB PSRAM in the package, 32 MB NOR flash, two microphones with echo cancellation, a speaker header, an SD card slot, and RS485, CAN, I2C and UART headers with 17 free GPIOs. Smaller room satellites (a 4 inch panel, for example) follow later and reuse the firmware and the profiles in `docs/layout-system.md`.

The client has three roles:

- A panel. It draws the template and sends taps and commands, like the Android frame.
- An agent target. It is a frame like any other, so `list_frames`, `send_message` and `set_assistant` over `/api/v1` and MCP reach it with no new tool.
- A voice endpoint. The microphone goes to the hub, and the hub's answer comes back through the speaker.

## Decisions

- The hub owns the voice pipeline. The device streams audio and plays audio.
- The firmware is C++17 on ESP-IDF with LVGL (reasons in `docs/esp32-plan.md`).
- Geometry comes from a screen profile sent by the hub, not from constants in the firmware.
- The client speaks protocol v1 on `/frame` and finds the hub through `_fernanzeiger._tcp`, as the Android frame does.

## Firmware

| Layer | Content |
| --- | --- |
| board | Display, touch, audio codec, backlight. |
| net | Wi-Fi through the C6 (SDIO, esp-hosted), mDNS browse, WebSocket client. A manual URL in NVS overrides discovery. |
| proto | Parse and build v1 messages, the `seq` gate, backoff. |
| model | Entities, template, profile, and a flash copy of the last template and profile. |
| ui | One LVGL builder per widget kind, from a box in cells. |
| assistant | The rig, driven by `assistant-motion.json`. |
| audio | Capture, front end, playback, `/audio` socket. |

Points that decide the shape:

- The framebuffer is 1024×600, about 1.2 MB at RGB565 and 1.8 MB at RGB888. 32 MB PSRAM leaves room for double buffering and for caches.
- The offline behaviour matches Android: draw the cached template and profile, toggle optimistically, roll back on an error `ack`, reconnect with backoff, show the status dot.
- The C++ parser runs the golden files in `protocol/fixtures` in a host test. That is how the strictness stays the same on both clients.
- Fonts are the Android families (Gravitas One, Libre Franklin, Source Code Pro, all OFL): **bitmap fonts on ESP** (baked at build from `design/fonts`), Tiny TTF on the host for look tests. Icons are Lucide.
- The assistant rig is the largest port. `RigRuntime.kt` draws it from the JSON; the firmware needs the same runtime in C++. The eyes are drawn by a small rasterizer of our own and composited by LVGL; step S in `docs/esp32-plan.md` measures it on the board before the rest is built.

Checks before the first line of firmware (`docs/esp32-bringup.md` is the list to run on the board):

- The chip revision of the board and the ESP-IDF version that supports it. P4 revisions differ in what ESP-IDF supports, and this has not been verified here.
- Whether the C6 ships with the esp-hosted slave firmware, or has to be flashed.
- Which codec and amplifier the board uses, and which driver ESP-IDF or the vendor's BSP has for them.

## Layout

The 7 inch board is a wall panel. It is mounted in portrait (decided after the rotation benchmark in `docs/esp32-board-7b.md`), so it runs the `wall-600x1024` profile: 3×5 cells of 168 px with the rail along the bottom (see `docs/layout-system.md`). The landscape `wall-1024x600` profile, 5×3 cells with the side rail, stays for a board mounted the other way. The client asks for nothing else: `hello.screen` is the logical size after rotation, 600×1024, and the hub answers with `config.profile` and the template written for this frame. That template is the home template for 3×5, with the same pages and overview as the Android frame; `clients/esp32/host/ui/demo-hochkant.json` is a first version for the host renderer. The room satellites come later with their own profile: no rail, one front page with the assistant tile and the room's controls, and "Alles" as a small tile.

### Device settings (Einstellungen)

Entry is on **Alles**, not a rail destination and not a template page. **Einstellungen is not a view:** it must not appear as another overview card (no page miniature). On Alles it sits visually apart from the screen cards — a separate control under them — and opens a device sheet (Wi‑Fi, hub URL, `frame_id`, brightness, Wi‑Fi reset). Long-press may remain as recovery only.

## Voice

The path is device, hub, device:

1. Start: a tap on the assistant tile at first, a wake word later. Preset `zuhoeren`.
2. Capture: microphone through the audio front end (echo cancellation, noise suppression, voice detection), streamed to the hub until the end of speech.
3. Hub: speech to text, an agent, text to speech. The engines and the agent bridge are not chosen. Preset `denkt_laedt`.
4. Playback: audio back to the speaker. Preset `spricht`.

Those three presets are already in `assistant-motion.json`, and the hub drives them with the existing `assistant` message, so the screen needs nothing new for the states.

Transport: a second socket, `/audio`, one per frame, not binary frames on `/frame`. `/frame` has a bounded outbound queue and closes on `seq_gap`, so audio on it would either starve the control messages or end the session. The v1 parsers on both sides also know only text frames. On `/audio`, binary frames carry audio and text frames carry small JSON control messages (`start`, `end_of_speech`, `playback_done`). The first format is PCM, 16 kHz, mono, 16 bit, both ways, about 256 kbit/s. That is fine on a LAN. Opus is the step if a tailnet link needs it.

Device side: ESP-SR for the front end and later the wake word. Whether the chosen ESP-IDF and ESP-SR versions support the P4 has to be checked.

The engines, the agent bridge, the wake word and the voice are in `docs/voice-concept.md`.

Security: `/frame` has no login by design, and `/audio` carries the microphone of a room. `/audio` therefore needs a per-device token from the start. That is the first piece of the per-client tokens that `docs/system-api-plan.md` lists as open. The microphone streams only between a start and an end, and the screen shows a mark while it does.

Sound from `docs/system-api-plan.md` (UI ticks, alert stingers, announcements) uses the same speaker. Ticks and stingers are the built-in samples in `design/sounds/` played by `fz_audio` (host-tested; codec out on the board still open); announcements are the downstream of `/audio`.

## The headers

RS485, CAN, I2C and the free GPIOs are not part of the first phases. They could make the board a sensor or bus bridge for agents later. That needs its own design, because it is a new kind of entity source and not a panel feature.

## Order

| Step | What |
| --- | --- |
| M0 | Bring-up: display, touch, LVGL, Wi-Fi through the C6, flash layout. |
| M1 | Layout system in the hub and the schema, in parallel to M0. Profile files, template validation, per-frame template files, fixtures. |
| M2 | Frame client: `hello`, `snapshot`, `config`, light, switch and dimmer widgets, template and profile cache. |
| M3 | Widget parity: scene, cover, climate, clock, weather, calendar, messages, takeover. |
| M4 | Assistant rig. |
| M5 | Voice: `/audio`, token, front end, hub pipeline, playback. |
| M6 | Satellite profile and the smaller board. |

M1 comes first on the hub side because Android and ESP32 both depend on it.

## Open questions

- STT and TTS engines, the agent bridge and the wake word: answered in `docs/voice-concept.md`.
- The satellite hardware.
