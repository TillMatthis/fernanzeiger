# Fernanzeiger

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/F5R52C3SFM)

Fernanzeiger is a wall panel for a Home Assistant house. A small hub on the local network feeds one or more panels: a 7 inch ESP32-P4 board, or an Android tablet down to Android 6. The panel has a face, speaks and listens for house commands on the LAN, and an agent can put a message on the wall.

It is for someone who already runs Home Assistant and wants that panel in the house: lights, covers, climate and a calendar on the glass, with speech that stays local unless a chat phrase is used on purpose.

<p align="center"><img src="docs/media/hero.gif" alt="The assistant on the home page of the panel" width="280"></p>
<p align="center"><sub>The assistant, drawn by the panel. The demo screens are in German.</sub></p>

## Architecture

The panel dials the hub. The hub does not open a connection to the panel. One WebSocket at `/frame` carries the session: a `hello`, a snapshot of the entities the template uses, then live updates. Taps on the glass become Home Assistant service calls. The hub advertises `_fernanzeiger._tcp` so a panel can find it; a saved `ws://` URL overrides that.

Home Assistant is upstream of the hub. The hub subscribes to entity state and forwards `call_service`. If the Home Assistant URL or token is unset, the hub still runs and the snapshot is empty. Domains kept for the panel are light, switch, sensor, binary_sensor, climate, scene, cover, fan and todo.

Speech is tap-to-talk on the ESP32 panel. The microphone stream is 16 kHz mono PCM to the hub. Recognition is local: Whistle through the Cactus library when its weights are configured, otherwise a Wyoming speech-to-phrase engine over TCP (`FERNANZEIGER_WYOMING_ASR`) — for example the separate `services/tinyasr-wyoming/` service (tinyasr, GPL-3.0-or-later, runs as its own process so the proprietary hub never links it). Before intent handling, the transcript is corrected against the known Home Assistant names (rooms, devices, aliases). A short command goes to Home Assistant `conversation/process`. The spoken reply is Piper over Wyoming, resampled to 16 kHz and played on the panel. Audio does not leave the house on that path.

"Frag Grok" is the default chat keyword (Ask Grok). It can be changed. ChatBrain is an OpenAI-compatible client; the default base URL and model are xAI Grok (`grok-3`). The hub sends the recognized text, not the audio. Needle, the local router, can also hand a turn to ChatBrain with `ask_chat` when the house tools do not apply.

Needle only proposes a tool call and a confidence. The hub decides. A lock, alarm, garage or vehicle call always asks for a spoken confirmation before anything runs. A medium-confidence or ungrounded call asks once. A high-confidence call that matches the Home Assistant catalog runs. There is no on-device wake word in this tree; that is step 10 of the voice plan, and it is not built.

Agents use the same hub. `/api/v1` and `/mcp` stay off until a bearer token is set. With the token, an agent can list frames, set the eyes, show or clear a message, and wait for a tap. The frame socket itself has no login. It is meant for a trusted LAN.

```mermaid
flowchart TB
  subgraph lan [On the local network]
    Panel["Panel\nESP32-P4 or Android"]
    Hub["Hub"]
    HA["Home Assistant"]
    Panel -->|"dials /frame"| Hub
    Panel -->|"tap-to-talk PCM"| Hub
    Hub -->|"service calls and conversation"| HA
    Hub -->|"Piper, 16 kHz"| Panel
  end
  Chat["ChatBrain\ntext only"]
  Agent["Agent\nMCP or REST"]
  Hub -->|"Frag Grok or ask_chat"| Chat
  Agent --> Hub
```

The eyes, type, colours and motion live in `design/` and are checked so the Android frame and the ESP32 panel play the same file. Protocol v1 is in `protocol/`.

<p align="center"><img src="docs/media/screens.png" alt="Home, lights, climate and overview pages of the 7 inch portrait panel" width="100%"></p>

<p align="center">
<img src="docs/media/teaser-face.png" alt="Four poses of the assistant face" width="48%">
<img src="docs/media/teaser-agent.png" alt="A message from an agent on the panel" width="48%">
</p>

## Status and next steps

**Try it on your LAN:** [docs/getting-started.md](docs/getting-started.md) (Linux host, Docker, Home Assistant, Cactus weights, panel, optional API/MCP). Weights pins: [docs/cactus-weights.md](docs/cactus-weights.md). Terms and the update flow: [docs/glossary.md](docs/glossary.md), [docs/architecture.md](docs/architecture.md). Changing structure or APIs? [CONTRIBUTING.md](CONTRIBUTING.md) — docs and diagram go in the same PR.

What is in this tree:

| Part | State |
| --- | --- |
| Hub | Runs. Home Assistant bridge, mDNS, a template per frame, REST, MCP, and voice steps 1–5: resampler, STT (Whistle in-process or any Wyoming ASR server, e.g. the separate tinyasr-wyoming service) with transcript correction, Home Assistant answers, Piper, Needle, ChatBrain, and a per-frame session. |
| Android frame | The 1280×800 landscape client. It discovers the hub and draws the template. |
| ESP32-P4 panel | Draws the portrait panel and joins Wi-Fi and the hub. Tap-to-talk streams the microphone and plays the reply. |
| Wall case | Parametric model for the 7 inch board, with fit checks and a hook-clip join. STL kits are under `hardware/`. |
| Voice measurement | Step 6, a timed run of real sentences on the hub host, is not done. |
| Wake word | Not in the firmware. Listening starts with a tap. |
| ESP32 operation | Firmware OTA and asset bundle updates (`assets` feature) are in; Improv provisioning is open (hosted Wi-Fi target). See `docs/architecture.md` and `docs/glossary.md`. |
| System API | Frames, state, the assistant, messages and MCP are in. Replies and sound on that API are specified and not built. |

## License

Source-available, for evaluation. Beta access or any use only on request via nachricht@tillmaessen.de.

### Code and documentation

Copyright Till Maessen. All rights reserved. Viewing the source for evaluation is permitted. Any use, copying, modification or distribution requires prior written permission.

This covers everything except the 3D print files under `hardware/`. See [LICENSE](LICENSE).

### 3D print files

The case and print files under `hardware/` may be printed for private, non-commercial personal use. Redistribution, selling, re-uploading, and publishing modified versions are not allowed. See [hardware/LICENSE](hardware/LICENSE).

Fonts, icons and other third-party parts keep their own licences. They are listed in [NOTICE](NOTICE).
