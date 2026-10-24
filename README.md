<p align="center"><img src="docs/media/banner.png" alt="Fernanzeiger: the wall panel with eyes" width="100%"></p>

**Fernanzeiger** is a source-available wall panel for Home Assistant, free for non-commercial use. A small hub on your network feeds one or more panels: a 7 inch ESP32-P4 board, or an Android tablet down to Android 6. The panel has a face, needs no login and no cloud account, and your agents can talk to it.

<p align="center"><img src="docs/media/hero.gif" alt="The assistant looks around, smiles, winks and thinks, then shows a message from Claude" width="280"></p>
<p align="center"><sub>The assistant, rendered by the panel's own code. The demo screens are in German.</sub></p>

## What it does

<table>
  <tr>
    <td width="50%"><img src="docs/media/teaser-face.png" alt="It has a face"><br><b>It has a face.</b> 24 moods and 11 sequences, kept in one JSON file (<code>design/motion/assistant-motion.json</code>). Every client plays it, and a conformance suite checks that they play it the same way.</td>
    <td width="50%"><img src="docs/media/teaser-agent.png" alt="Agents can ping the wall"><br><b>Agents can ping the wall.</b> The hub is an MCP server and a REST API. Claude, Grok or a shell script can show a message, set the mood of the eyes, or wait for a tap.</td>
  </tr>
  <tr>
    <td><img src="docs/media/teaser-sleep.png" alt="It goes to sleep"><br><b>It goes to sleep.</b> The assistant dozes, and in quiet hours the panel shows a dark face at 10 % backlight. The first touch only wakes it; a message that arrived meanwhile waits as a badge.</td>
    <td><img src="docs/media/teaser-design.png" alt="One design, every screen"><br><b>One design, every screen.</b> Tokens, type, icons and motion live in <code>design/</code>. The Android frame and the ESP32 panel are tested against the same files.</td>
  </tr>
  <tr>
    <td><img src="docs/media/teaser-local.png" alt="It stays at home"><br><b>It stays at home.</b> The panel dials the hub and the hub dials Home Assistant. Run it on your LAN or a Tailscale tailnet. There is no login, so keep it off the open internet.</td>
    <td><img src="docs/media/teaser-voice.png" alt="It will listen"><br><b>It will listen (planned).</b> House commands stay local, Grok is reached only when you ask. The concept is in <code>docs/voice-concept.md</code>; nothing of it is built yet.</td>
  </tr>
</table>

<p align="center"><img src="docs/media/screens.png" alt="Home, lights, climate and overview pages of the 7 inch portrait panel" width="100%"></p>

## Status

| Part | State |
| --- | --- |
| Hub (`hub/`) | Runs. Home Assistant bridge, mDNS discovery, templates per frame, REST API, MCP server. |
| Android frame (`clients/android/`) | Runs on the target 1280×800 Android 6 panel. |
| ESP32-P4 panel (`clients/esp32/`) | Draws the portrait panel on the 7 inch board, with demo data. Wi-Fi and the link to the hub come next (`docs/esp32-plan.md`). |
| Wall case (`hardware/wall-case-7b/`) | A parametric model with fit checks. Not printed yet. |
| Voice | A concept (`docs/voice-concept.md`). |

## Quick start

Run the hub. It needs Rust 1.88 or newer:

```bash
cd hub
FERNANZEIGER_HA_URL=http://homeassistant.local:8123 \
FERNANZEIGER_HA_TOKEN=<long-lived access token> \
FERNANZEIGER_API_TOKEN=<a token you choose> \
cargo run -p fernanzeiger-server
```

Or with Docker on a Linux host: `docker compose -f deploy/compose.yaml up --build`. The panel finds the hub by mDNS (`_fernanzeiger._tcp`), or you give it the URL.

Talk to the panel from a terminal or an agent:

```bash
hub/scripts/fz assistant freut_sich
hub/scripts/fz msg "The doorbell rang" --prio normal

claude mcp add --transport http fernanzeiger http://<hub>:8787/mcp \
  --header "Authorization: Bearer $FERNANZEIGER_API_TOKEN"
```

No hardware yet? The panel runs in a window on your computer (CMake, a C++17 compiler, zlib and SDL2):

```bash
cmake -S clients/esp32/host -B build/esp32-host
cmake --build build/esp32-host --target fz_sim --parallel
build/esp32-host/fz_sim --demo
```

Every setting of the hub, the API, MCP and mDNS is in [`docs/hub.md`](docs/hub.md). The Android build is in [`docs/android-frame.md`](docs/android-frame.md), the ESP32 firmware in [`clients/esp32/README.md`](clients/esp32/README.md).

## Layout

| Path | What it is |
| --- | --- |
| `hub/` | Rust workspace. `core` holds entities, `proto` the JSON envelope, `ha` the Home Assistant WebSocket client, `server` the axum binary. |
| `clients/android/` | Android app, minSdk 23. A fullscreen canvas draws the template: rail, pages, lights, switches, and dimmers. OkHttp is the only network library. |
| `clients/esp32/` | ESP32 firmware and the host build: a portable C++ core, the panel in LVGL, tests, and the simulator. |
| `protocol/` | Version 1 messages: the README, a JSON Schema, and golden fixtures. |
| `deploy/` | Hub image and Compose file. Host networking is there for mDNS. |
| `design/` | The look and the motion every client draws: tokens, the assistant motion file, fonts, icons. See `docs/clients.md`. |
| `hardware/` | The wall case for the 7 inch panel. |
| `docs/` | Architecture, plans and how to contribute. `docs/media/` builds the pictures of this page. |

## Documentation

[Architecture](docs/architecture.md) · [Clients and layout](docs/clients.md) · [Layout system](docs/layout-system.md) · [Hub](docs/hub.md) · [Android frame](docs/android-frame.md) · [ESP32 plan](docs/esp32-plan.md) · [Voice](docs/voice-concept.md) · [System API plan](docs/system-api-plan.md) · [Contributing](docs/contributing.md)

## CI

`.github/workflows/ci.yml` runs the hub checks and the frame Gradle tasks, and uploads the debug APK. This repository is hosted on Origin, which runs that workflow only after Depot or Buildkite is connected.

## License

Free for non-commercial use, with attribution. Commercial use needs a separate licence from the author.

- **Code** (hub, clients, protocol, design tokens and motion, deploy, docs): [PolyForm Noncommercial 1.0.0](LICENSE). Personal, hobby, research, education and charity use is allowed. Read the licence for the exact terms.
- **Pictures and the wall case** (`docs/media/`, `hardware/`): [CC BY-NC-SA 4.0](LICENSE-CC-BY-NC-SA-4.0.txt). Credit the author, stay non-commercial, and share changes under the same licence.
- **Fonts, icons and other third-party parts** keep their own licences. They are listed in [NOTICE](NOTICE).

Required Notice: Copyright (c) 2026 Till Maessen (https://github.com/TillMatthis/fernanzeiger)

Want to use it commercially? Open an issue or write to the author through https://github.com/TillMatthis. Versions published before this change were under the MIT License. Whoever received them keeps the rights MIT gave them for those versions.
