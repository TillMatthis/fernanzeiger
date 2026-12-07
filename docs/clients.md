# Clients and repository layout

Status: the layout below is in place (steps R1 to R3). The Android client runs on the frame; `clients/esp32/` draws the same panel on the host and waits for its board (`docs/esp32-plan.md`).

The hub stands on its own. It serves every client the same way, and a client is added by implementing the shared contract for one piece of hardware, not by changing the hub's model. Today there is one client, the Android frame. The ESP32-P4 7 inch panel is the second, room satellites the third, and agents already reach the hub over `/api/v1` and `/mcp`.

## Three layers

| Layer | What | Changes when |
| --- | --- | --- |
| Hub | `hub/`. Entities, templates, messages, the assistant, the API, MCP, later voice. Knows clients only through the contract. | A feature exists for every client. |
| Contract | `protocol/` and `design/`. Messages, profiles, templates, tokens, motion, fonts, icons, widget rules. One source for every client. | A rule changes for every client. |
| Client | `clients/<name>/`. Draws the contract on one kind of hardware. Owns only what is specific to it. | That hardware needs something. |

A client may not invent a rule that belongs in the contract. If the ESP32 needs a tile padding, a colour or an easing that Android does not have, the value goes into `design/` and both clients read it. What stays in a client is how to draw, not what to draw.

## Repository layout

```
hub/                        server (Rust), unchanged
protocol/                   wire contract
  schema/                   v1, template, profile schemas
  fixtures/                 golden messages; every client parser runs them
  profiles/                 screen profiles (wall-1280x800, wall-1024x600, later satellites)
  templates/                one template per frame
design/                     look and behaviour contract
  PRINCIPLES.md             the rules below, in full
  tokens.json               colours (day, night, calendar, tints), font roles, type scale per profile type_scale, shape
  motion/
    assistant-motion.json
    conformance/            cases every rig runtime has to pass (primitives.json, rig.json)
  widgets/                  one short spec per widget kind: spans, anatomy in units, tap, long-press, optimistic state
  fonts/                    Gravitas One, Libre Franklin, Source Code Pro (OFL sources)
  icons/lucide/             icons.json (Lucide path data, stroke, default icon per kind) and the licence
clients/
  android/                  the Android frame
  esp32/                    firmware for every ESP32 board (see docs/esp32-plan.md)
docs/
deploy/
```

Every client build reads `protocol/` and `design/` from the repository. Nothing is copied by hand: Android gets the motion file and fonts through a Gradle copy task, the ESP32 build embeds the tokens and icons and reads the fonts and the motion file from its assets partition. A change to `design/motion/assistant-motion.json` therefore reaches both clients in the same pull request, and both conformance suites run on it.

## The client contract

What every client implements, whatever the hardware:

1. **Session.** Dial the hub on `/frame`, found through `_fernanzeiger._tcp` or a manual URL. Protocol v1, strict parser, `seq` gate, reconnect with backoff, stop after a version error. The parser passes every file in `protocol/fixtures/`.
2. **Identity.** `hello` carries `frame_id`, `app_version`, `protocol_version`, `screen`, and `features`.
3. **Layout.** Draw from the profile and the template. No geometry constants in the client except a cached copy of the last profile.
4. **Behaviour.** Optimistic change, rollback on an error `ack`, replacement on `entity_delta`. Idle returns to the template home page. The status dot shows `connecting`, `connected`, `disconnected`.
5. **Offline.** Keep the last template, profile and entities. Draw them and the local clock while the hub is away.
6. **Look.** Colours, type and spacing from `design/tokens.json`; widget anatomy from `design/widgets/`; the assistant from `design/motion/`.

### Features

A client says what it can do in `hello.features`. The hub sends a message type or a field only to clients that listed it; a client that lists nothing gets exactly what the Android frame gets today. This is how the hub serves different hardware without a protocol v2 (`docs/layout-system.md` explains why the strict parsers rule out new fields otherwise).

| Feature | The hub then sends | First client |
| --- | --- | --- |
| `layout_profile` | `config.profile` | ESP32 7 inch, then Android |
| `rest` | `template.idle.doze_s`, `.sleep_s`, `.sleep_brightness`, `template.night.quiet`, `.brightness`, `.wake_brightness` | ESP32 7 inch and Android |
| `entity_units` | `unit` and `device_class` on `sensor` and `binary_sensor` entities | ESP32 7 inch and Android |
| `assistant` | `assistant` cues (today sent to every frame) | all with a habitat tile |
| `messages` | `message_show`, `message_clear` | all with a screen |
| `audio_out` | announcements and sounds on `/audio` | ESP32 |
| `audio_in` | accepts a microphone stream on `/audio` | ESP32 |
| `assets` | `asset` notices: a newer motion file, tokens or fonts to fetch | ESP32 |
| `ota` | `firmware` notices: a newer image for this board to fetch | ESP32 |

The hub accepts `features` and sends `config.profile` to a client that lists `layout_profile` (`protocol/README.md`). Unknown strings are ignored, so a client can list a feature before the hub knows it. Each other feature lands with its first client.

### Client classes

| Class | Screen | Rail | Example | Profile |
| --- | --- | --- | --- | --- |
| Wall panel | 7 to 10 inch, landscape | side | Android frame, ESP32-P4 7 inch | `wall-*` |
| Room satellite | 3 to 5 inch | none | small ESP32 panel, not chosen | `room-*`, later |
| Voice puck | none | none | a speaker with microphones | none, later |
| Agent | none | none | Claude, Home Assistant, scripts | not a frame; uses `/api/v1` and `/mcp` |

A voice puck needs `hello.screen` to become optional for a client without a screen. That is a schema change for later; nothing before it depends on it.

## Shared principles

The rules every client follows. `design/PRINCIPLES.md` holds them in full; this is the summary.

- **Lattice.** 8 px units. Every length in a profile, a tile and a widget spec is whole units. Text sizes are not on the lattice; their line boxes are.
- **Templates are written, not computed.** A template is for one profile and one frame. A smaller screen gets its own template. No reflow (`docs/layout-system.md`).
- **Widgets draw into cells.** A widget spec describes the tile in units relative to its box and names its variants by span (1×1, 2×1, 2×2 …). A client implements the spec; it does not redesign the tile.
- **Type.** Gravitas One for titles and the clock only. Libre Franklin 400, 600, 700 for the UI. Source Code Pro for figures and times. Sizes come from the profile's `type_scale`.
- **Motion.** The assistant is data. Springs and tweens are sampled by wall time, never by frame count; every pose a viewer must see is held at least 60 ms; 20 fps is the floor every client must hold. A client implements the runtime; it does not author motion.
- **Hub owns state.** A client shows state and sends intent. It never decides a Home Assistant state on its own beyond the optimistic step.
- **Same words.** Labels, preset names and widget kinds are the same strings on every client.

## How it got here

Three small steps, none of which changed behaviour.

| Step | What |
| --- | --- |
| R1 | `design/`: the motion file, the fonts and the Lucide licence moved out of `frame-app/`. `tokens.json` was written from `PanelTheme.kt`, and `DesignTokensTest` keeps the two equal. A Gradle task (`syncDesignAssets`) packs the files into the app. |
| R2 | `frame-app/` moved to `clients/android/`. CI, README and docs follow. |
| R3 | `design/motion/conformance/`: cases taken from `MotionTests.kt`, with expected values from the Android runtime, run by `MotionConformanceTest`. The ESP32 runtime runs the same files later. |

`design/widgets/` has one spec per widget kind, written from the Android frame when the ESP32 panel implemented the kinds.

## Open questions

- `PanelTheme.kt` names `tokens.json` and `TOKENS.md` from the design handoff. They are not in this repository, so `design/tokens.json` was built from `PanelTheme.kt`. If the originals have more (night values, a compact type scale), they go into `tokens.json`.
- Whether the voice puck is a real class or the satellite without a screen.
