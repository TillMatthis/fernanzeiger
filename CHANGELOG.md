# Changelog

Notable changes to Fernanzeiger are recorded here.

The format follows Keep a Changelog. Versions follow Semantic Versioning once the project ships.

## [Unreleased]

### Added

- `clients/esp32/components/fz_core`: the portable core of the ESP32 client, in C++17 with no ESP-IDF and no LVGL, with host tests (`clients/esp32/host`, run in CI with and without ASan and UBSan). A strict JSON reader and writer; protocol v1 with every message, `SeqGate` and the reconnect backoff, checked against every file in `protocol/fixtures/`; and the assistant rig (easing, springs, tweens, the shape swap, the habitat clock, idle, sequences, taps, the tolerant `assistant-motion.json` loader), checked against `design/motion/conformance/`, the same files the Android runtime passes; the optimistic light and switch state and the slider throttle (`fz/controls.h`), the transport-free session with the hub (`fz/session.h`), screen profiles and the frame template (`fz/model.h`: parse, validate against the profile, cell geometry; the profile files are embedded at build time); and a reference renderer for the eyes (`fz/raster.h`), checked by image tests that look at pixels, with a preset sheet as PNG. `clients/esp32/host/e2e/run.sh` starts a real hub and plays a 1024×600 panel against it; a CI job runs it.

- `fz_core`: the widget logic of the Android frame, ported with its tests. Scene, cover and climate boards (`fz/boards.h`), the session routes snapshots, deltas and acks to them and owns the last forecast and calendar; navigation and idle (`fz/nav.h`); the rail and overview geometry per profile and the tap decisions (`fz/panel.h`); the assistant controller with bubble, badge and takeover messages (`fz/assistant.h`); the German strings, Central European time and the calendar filters, week and event placement (`fz/text.h`, `fz/time.h`, `fz/calendar.h`).

- `hello.features` and `config.profile`. A client lists what it can do in `hello.features` (unique, non-empty strings, at most 32). The hub sends `config.profile`, the id of the screen profile it chose, only to a frame that listed `layout_profile`; every other frame gets the `config` it got before, because the frame parsers reject unknown fields. `GET /api/v1/frames` shows each frame's `features`. The Android frame parses both fields and still sends no features, so nothing changes for it. The `hello` and `config` fixtures carry the new fields.

- `design/`: the look and the motion every client draws. `tokens.json` (colours, type scale, shape), `PRINCIPLES.md`, and the files that used to be in the Android app: `motion/assistant-motion.json`, the fonts with their licences, and the Lucide licence. `DesignTokensTest` checks `PanelTheme`, `PanelType` and `PanelGrid` against `tokens.json`. See `docs/clients.md`.
- `design/motion/conformance/`: cases every runtime of the assistant has to pass (easing, springs, tweens, the shape swap, the blink curve, the random source, and eleven scenarios on the rig). `MotionConformanceTest` runs them on Android; the Android test task now declares `design/` and `protocol/` as inputs, so a change there reruns the tests.

- Screen profiles and a template per frame. A profile (`protocol/profiles/`, `wall-1280x800` and `wall-1024x600`) is the geometry of one screen class on an 8 px lattice: rail, margins, and grid. Tests check the sums. The hub picks the profile of a frame from `hello.screen` (an exact size, else `wall-1280x800`), and checks a template against the grid of the profile it names with `profile`. Without `profile` a template is written for `wall-1280x800`, so existing templates and the Android frame change nothing. A template is sent only to a frame of its own profile. `FERNANZEIGER_TEMPLATES` is a directory with one `<frame_id>.json` per frame, so each room can have its own content; `FERNANZEIGER_TEMPLATE` stays the template for every other frame. Forecast and calendar polling follow every template.
- Scene and cover widgets on the frame. A `scene` tile calls `scene.turn_on` and lights up for 1.2 s, because a scene has no on/off state; an error `ack` puts the highlight out. A `scene_bar` has one pill per scene, named by Home Assistant. A `cover` tile shows open, closed, opening, or closing, and the position while it is partly open. A tap stops a moving cover and otherwise opens or closes it. A tile two cells wide has Auf / Stopp / Zu buttons (`options.buttons` picks and orders them). A `cover_group` sends the call to every member. A widget whose entity id still starts with `TODO` stays inert.
- The hub passes `scene`, `cover`, `fan`, and `todo` entities from Home Assistant to the frame, and a cover carries its `position` (0–100, from `current_position`). Commands needed no change: `scene.turn_on` and `cover.open_cover` already reach Home Assistant through `call_service`. The frame still draws these widgets as placeholders.
- MCP server on `/mcp` (Streamable HTTP, no sessions, official `rmcp` SDK), on the API address and behind the same bearer token. Tools: `list_frames`, `get_state`, `set_assistant`, `send_message`, `list_messages`, `delete_message`, `wait_for_events`. Each runs the same function as its `/api/v1` route and returns the same JSON. `FERNANZEIGER_MCP_ALLOWED_HOSTS` limits the accepted `Host` values; requests with an `Origin` header are refused.
- Message queue. `POST /api/v1/messages` accepts text, priority, TTL, sender, frame, and a dedupe key. The hub shows one bubble or takeover per frame, keeps info as a badge, and lets critical through quiet hours. The frame draws the bubble and the takeover and taps back `message_ack`. `fz msg` sends one.
- Phase 1 HTTP API on `/api/v1` when `FERNANZEIGER_API_TOKEN` is set: connected frames, the entity snapshot, an assistant cue (`preset`, `sequence`, `look`, `clock`), and a server-sent event stream. `hub/scripts/fz` calls it. The plan for the rest of the system API, the message queue, and sound is `docs/system-api-plan.md`.
- Protocol `assistant` (hub → frame) and `event` (frame → hub, a tap). The habitat tile applies the cue. A short tap on that tile plays `bounce_happy`; five taps in ten seconds play `wuetend`, then return to `wach_neutral`. The tap is published on the event stream. Long-press still opens the bench.
- Habitat clock from assistant-motion v5. It is anchored 24 px from the bottom-left, Gravitas at 40 px, and scales to 4× while the assistant sleeps. `options.clock` is `auto` (default), `small`, `large`, or `hidden`. `small` hides in 180 ms. Sleep uses `sleep_close`. Three staggered z glyphs drift up-right (opacity, position, and size only).
- Per-frame templates. The hub loads `FERNANZEIGER_TEMPLATE` (or `FERNANZEIGER_LAYOUT`, same format), checks the 6×4 grid, and sends the template in `config`. The frame caches it, draws the rail and the All overview, and updates live. `protocol/templates/kueche-flur.json` is the kitchen/hall fixture.
- Assistant eyes. `AssistantView` draws the flat rig from `app/src/main/assets/assistant-motion.json` (springs, tweens, idle, sequences). On `kueche-flur` Home the clock is a 4×2 assistant tile (weather stays 2×2 with the indoor line). A long-press on that tile, or on the link dot if no tile is present, opens the debug bench. Active motion follows vsync; a settled rig sleeps until the next idle event. `FzAssistant` logs fps once per second while the eyes are moving.
- Light, switch, and dimmer widgets at S/M/L. Switches call `switch.turn_on` / `switch.turn_off`. A dimmer value opens a slider sheet with presets. Idle returns to the template home page.
- Weather and calendar widgets. The hub polls `weather.get_forecasts` and `calendar.get_events` and pushes `forecast` and `calendar`. The week page filters by calendar. Home weather stays 2×2. `options.climate` adds `Innen 20,6° · Auto` along the bottom; the value is amber only while `hvac_action` is `heating`, and a tap on that band opens the heating sheet. A 2×1 weather tile shows the icon, the current temperature, and the day's high and low.
- A reusable climate widget kind. It is not placed on `kueche-flur`. The heating sheet is 15–25 °C in 0.5° steps, with Eco / Normal / Komfort and Auto / Heizen / Aus.
- Home Assistant WebSocket client: long-lived token auth, `subscribe_entities`, `call_service`, and reconnect backoff. Unset `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` leaves the snapshot empty.
- mDNS advertisement of `_fernanzeiger._tcp`, and frame discovery with `NsdManager`. A long-press on the empty rail saves a manual hub URL that overrides discovery.
- Hub WebSocket `/frame`: one session per panel, a bounded outbound queue, a snapshot of known entities on `hello`, and an `ack` for `call_service`. `/health` includes the connected frame count and entity count.
- Frame OkHttp client with `hello`, ping, reconnect backoff, and a cleartext network security config for LAN `ws://`.
- Protocol checks for `wrong_direction` and `seq_gap`, plus an `ack_ok` fixture.
- Rust hub workspace (`core`, `proto`, `ha`, `server`) and a `/health` route.
- Android frame placeholder that draws the app name and a not-connected state.
- Protocol notes, deploy files, and a CI workflow.
- Protocol v1 message types, JSON Schema, and golden fixtures, with Rust and Kotlin models.

### Changed

- The Android app moved from `frame-app/` to `clients/android/`. Nothing in it changed except the paths to `protocol/` and `design/`. CI, the README and the docs follow; the CI job is still called `frame-app`, so a required check keeps its name.
- The Android app no longer keeps the motion file and the fonts in `src/main/assets`. The `syncDesignAssets` Gradle task packs them from `design/` under the same asset paths, except that Gravitas One and Source Code Pro now sit in their own folders (`fonts/gravitas-one/`, `fonts/source-code-pro/`). `frame-app/third_party/` is gone; the licences moved next to the fonts.
- The hub image build copies `protocol/` next to `hub/`, because the hub embeds the profile files when it compiles. `protocol` is no longer in `.dockerignore`.
- The frame skips an entity whose `kind` it does not know instead of dropping the whole `snapshot` or `entity_delta`. Install this build before upgrading to a hub that sends the new kinds: an older frame drops any message that carries one.
- The mDNS advertisement follows the listen address: IPv4 only for `0.0.0.0`, both families for `[::]`, one address for a specific bind. It used to list every interface address, including a dozen link-local IPv6 addresses the hub does not answer on.
- The hub logs what the mDNS daemon does (`mdns announced ...`, address changes, name conflicts, errors). If no announcement goes out within 5 s it prints a warning with the likely causes, such as a missing macOS Local Network permission for the launching app. Registration used to print `mdns advertising` whether or not anything was sent.
- The hub stops on Ctrl-C and SIGTERM and withdraws its mDNS record with goodbye packets, so a stopped hub leaves the frame's and the browsers' lists at once instead of after 75 minutes. `docker stop` no longer waits for the SIGKILL.
- The hub needs Rust 1.88 or newer (it was 1.83). The Docker build image and the CI hub job use 1.88.0.
- Frame UI text uses bundled Libre Franklin (static 400, 600, and 700) instead of the system sans. Body and secondary text are 400, names and units are 600, and labels, buttons, and the rail are 700. 1×1 tile labels are 13 px with 0.06 em tracking. Gravitas One and Source Code Pro are unchanged.
- `config` no longer carries a `tiles` list. The old layout file is not read.
- `command` is forwarded to Home Assistant instead of being acked `not_implemented`.
- The frame no longer dials a fixed `10.0.0.1` address.
- Android application id and namespace are `de.tillmaessen.fernanzeiger`.

### Fixed

- `DELETE /api/v1/messages/<id>` now matches. The route used the axum 0.8 capture syntax on axum 0.7, so no real id ever reached the handler.
