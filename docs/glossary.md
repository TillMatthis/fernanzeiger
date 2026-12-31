# Glossary

Terms used across the docs, the protocol and the code. **Rule: when a change adds,
renames or removes a term, update this file in the same PR** (see `CONTRIBUTING.md`).

| Term | Meaning |
| --- | --- |
| **Hub** | The server (`hub/`, Rust). Serves the panel: firmware, assets, templates, voice pipeline, REST `/api/v1`, MCP. Runs on the LAN (Docker/host). |
| **Frame / Panel** | A wall display. Either the ESP32-P4 board (`clients/esp32`) or an Android tablet (`clients/android`). Dials out to the hub; the hub never connects in. |
| **Board** | Hardware identity of a frame, e.g. `esp32-p4`, `wand-7zoll-hochkant`. Selects firmware and asset bundle on the hub: `FERNANZEIGER_FIRMWARE_DIR/<board>.bin`, `FERNANZEIGER_ASSETS_DIR/<board>/`. |
| **Asset bundle** | Versioned content package for one board under `FERNANZEIGER_ASSETS_DIR/<board>/`: motion file, fonts, icons, per-frame template. Content changes need no firmware flash. |
| **Manifest** | `<board>/manifest.json` in an asset bundle: `{"version": "x.y.z", "files": [{"name", "size", "sha256", "url"}]}`. The frame polls it to decide whether to update. |
| **Assets partition** | SPIFFS partition `assets` in `clients/esp32/partitions.csv` (8 MB), mounted at `/assets`. `fz_assets` writes downloaded bundle files here. |
| **Firmware OTA** | Full app image update: frame polls `GET /api/v1/firmware/<board>`, flashes the image into the other OTA slot, reboots. Heavy, rare, rollback-safe. |
| **OTA slots (`ota_0`/`ota_1`)** | Two 12 MB app partitions in `partitions.csv`; an update writes the inactive one, a failed boot falls back. |
| **Coredump partition** | 64 KB `coredump` partition in `partitions.csv`; a panic writes the core dump there (binary format), `fz_crash` uploads it to the hub on next boot (`POST /api/v1/frames/:id/crash`, stored under `FERNANZEIGER_CRASH_DIR`, listed at `GET /api/v1/crashes`) and erases it. |
| **Settings overlay („Einstellungen“)** | On-device settings overlay (`fz_ui` `SettingsView`), opened from the „Einstellungen“ button below the overview cards (long-press on the rail stays as recovery): read-only frame id / hub URL, backlight slider (NVS `fz/bright`), Wi-Fi reset (clears NVS Wi-Fi keys, reboots), and the pairing keypad. |
| **Rest / idle dimming / night mode** | `fz::client::Rest` state machine: by day the panel dozes after `doze_s`, then day-sleeps after `sleep_s` with dimmed backlight (the assistant tile keeps its **day** colors during a day nap — `night_bg` is only for the real night face); in the quiet window (`template.night.quiet`, default 22:00–07:00 — the board has no light sensor) it shows the night face at `brightness` percent. Host-tested via `design/rest/conformance/rest.json`. |
| **Feature flag** | Entry in `hello.features` (e.g. `ota`, `assets`, `audio_out`, `layout_profile`). Tells the hub what the frame supports; constants in `hub/crates/proto/src/messages.rs` (`FEATURE_*`) and `clients/esp32/components/fz_core/include/fz/proto.h` (`kFeature*`). |
| **hello** | First protocol message on `/frame`: frame_id, app_version, screen, features, token, pair. Starts the session. |
| **snapshot / entity_delta** | Hub → frame entity state: full snapshot after hello, deltas afterwards. Drives lights, covers, climate on the panel. |
| **Template** | Per-frame layout description (JSON), served from `FERNANZEIGER_TEMPLATE`/`FERNANZEIGER_LAYOUT` or updated over the API; cached on the frame and drawn when the hub is unreachable. |
| **NVS** | ESP32 key-value store in flash (`nvs` partition). Used for Wi-Fi credentials, `fz/api_tok`, `fz/assets_ver` (applied asset version), pairing token. |
| **Pairing (TOFU)** | First-join trust: frame asks (`pair` in hello), hub admin approves, frame gets a token stored in NVS. Messages in protocol v1 (`pair_*`). |
| **`/frame`** | WebSocket, one per frame, text JSON messages (protocol v1, `protocol/README.md`). Session, entities, commands. |
| **`/audio`** | Second WebSocket per frame: binary PCM frames (16 kHz mono 16-bit) in, text JSON control (`start`, `end_of_speech`, `playback_start/done`) both ways. Mic up, TTS/announcements down. |
| **Whistle / Needle** | Local engines via the Cactus library: Whistle = STT (speech → text), Needle = router (text → tool call + confidence). The hub decides, never Needle alone. |
| **tinyasr** | Pure-Rust, dependency-free offline STT engine ([dkaraush/tinyasr](https://github.com/dkaraush/tinyasr), GPL-3.0-or-later). Runs as a **separate process** — the `tinyasr-wyoming` Wyoming ASR server in `services/tinyasr-wyoming/` (own Cargo project, needs Rust 1.89+ to build) — because the proprietary hub must not link GPL code. The hub talks to it only over Wyoming TCP (`FERNANZEIGER_WYOMING_ASR=tcp://127.0.0.1:10301`; Whistle weights must be unset, Whistle wins over Wyoming ASR). `.tzf` recognizer + Silero VAD `.onnx`. |
| **Transcript correction** | Deterministic fuzzy-match of the raw STT transcript against known HA names (areas, entity names, aliases) plus a fixed German command vocabulary, before intent handling, for every STT backend. Normalized Levenshtein with a confidence threshold; glued words are split („Jalousiebüro“ → „Jalousie Büro“). Exact words and German function words are never changed; a leading „Nicht“ only becomes „Licht“ in a switching command with a place right after („Nicht in der Küche einschalten.“). `FERNANZEIGER_STT_CORRECTION=off` disables. |
| **ChatBrain** | External chat LLM (OpenAI-compatible, default xAI Grok) for non-house phrases („Frag Grok“). Text only, no audio leaves. |
| **mDNS** | `_fernanzeiger._tcp` service; how frames find the hub on the LAN. Manual `ws://` URL overrides. |
| **MCP** | Agent interface on the hub (`/mcp`), same operations as `/api/v1`; both off until `FERNANZEIGER_API_TOKEN` is set. |
