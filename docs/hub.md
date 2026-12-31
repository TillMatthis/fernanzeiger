# Hub

Hub reference (ports, env, discovery, API/MCP). **Install on your LAN:**
[getting-started.md](getting-started.md). Cactus weights:
[cactus-weights.md](cactus-weights.md).

The hub is a Rust service that sits between Home Assistant and the panels. How it fits together is `docs/architecture.md`.

Requires Rust 1.88 or newer. `hyper-util` stays pinned to 0.1.20 so `Cargo.lock` does not move. The Rust version no longer needs the pin.

```bash
cd hub
cargo run -p fernanzeiger-server
```

The process listens on `0.0.0.0:8787` (`FERNANZEIGER_BIND` overrides it) and advertises `_fernanzeiger._tcp` on that port. `GET /health` returns JSON, including `frames` (panels that have completed `hello`) and `entities`. `GET /frame` is the panel WebSocket.

`FERNANZEIGER_API_TOKEN` turns on `/api/v1`. If it is unset, the routes are not mounted and the log says the API is disabled. `FERNANZEIGER_API_BIND` serves that API on its own address; otherwise it shares the hub port. Send `Authorization: Bearer <token>`.

```bash
curl -s -H "Authorization: Bearer $FERNANZEIGER_API_TOKEN" http://127.0.0.1:8787/api/v1/frames
curl -s -H "Authorization: Bearer $FERNANZEIGER_API_TOKEN" -H 'Content-Type: application/json' \
  -d '{"preset":"freut_sich"}' http://127.0.0.1:8787/api/v1/assistant
hub/scripts/fz frames
hub/scripts/fz assistant freut_sich
hub/scripts/fz msg "The doorbell rang" --prio normal
```

`GET /api/v1/events` is a server-sent stream of connect, disconnect, tap, and ack.

`/mcp` is an MCP server on the same address and with the same bearer token as `/api/v1`, so it is off until `FERNANZEIGER_API_TOKEN` is set. It speaks Streamable HTTP, without sessions. The tools are `list_frames`, `get_state`, `set_assistant`, `send_message`, `list_messages`, `delete_message`, `call_service`, `list_templates`, `get_template`, `set_template`, `delete_template`, `wait_for_message`, `play_sound`, `speak`, and `wait_for_events`. Each runs the function behind its `/api/v1` route. `FERNANZEIGER_MCP_ALLOWED_HOSTS` is an optional comma-separated list of `Host` values (`hub.local:8787,192.0.2.10:8787`); unset, any host passes and the token is the gate. A request with an `Origin` header (a browser page) is refused. The plan for the rest is `docs/system-api-plan.md`.

```bash
claude mcp add --transport http fernanzeiger http://<hub>:8787/mcp \
  --header "Authorization: Bearer $FERNANZEIGER_API_TOKEN"
```

`FERNANZEIGER_BACKEND` selects the home-automation upstream (default `ha`; the hub speaks the `Backend` trait in `fernanzeiger-core`, and `fernanzeiger-ha` is the HA adapter — ioBroker/KNX plug in here later). `FERNANZEIGER_HA_URL` is the Home Assistant base URL (`http://192.0.2.10:8123` or an already-websocket `ws://` URL). `FERNANZEIGER_HA_TOKEN` is a long-lived access token. If either is unset, the hub still runs and `hello` gets an empty snapshot.

`FERNANZEIGER_TEMPLATES` is a directory with one `<frame_id>.json` per frame, so each room can have its own content. `FERNANZEIGER_TEMPLATE` is the template for every frame that has no file there (`pages`, `widgets`, `rail`, `idle`, `night`, optional `calendars`). `FERNANZEIGER_LAYOUT` is the same path when `TEMPLATE` is unset. A template is written for one screen profile (`profile`, default `wall-1280x800`; `protocol/profiles/` has the others) and is sent only to a frame whose screen has that profile. See `protocol/README.md` and `protocol/templates/kueche-flur.json`. If no template applies, or the file is invalid, the frame keeps whatever template it cached.

## Voice (`/audio`)

Voice turns on when `FERNANZEIGER_AUDIO_TOKEN` and `FERNANZEIGER_WYOMING_TTS` are set plus one STT backend: `FERNANZEIGER_WHISTLE_WEIGHTS` (in-process Whistle FFI) or `FERNANZEIGER_WYOMING_ASR` (any Wyoming ASR server over TCP). When Whistle weights are set the hub prefers Whistle over Wyoming ASR; leave `FERNANZEIGER_WHISTLE_WEIGHTS` empty to use a Wyoming ASR server. The panel streams 16 kHz mono PCM s16le to `/audio`; the hub transcribes, routes the text (HouseBrain / Needle / ChatBrain), and plays the Piper reply. The active backend is logged at startup (`voice /audio enabled (stt …)`).

### tinyasr via the separate tinyasr-wyoming service

[tinyasr](https://github.com/dkaraush/tinyasr) is a dependency-free Rust STT engine (**GPL-3.0-or-later**). The hub is proprietary, so it does **not** link tinyasr: tinyasr runs as a **separate process**, the small Wyoming ASR server in [`services/tinyasr-wyoming/`](../services/tinyasr-wyoming/README.md) (own Cargo project, own lock file, GPL-3.0-or-later, needs Rust ≥ 1.89 to build — the hub itself stays on 1.88). The two programs communicate only over the Wyoming TCP protocol.

Point the hub at the service and leave Whistle unset:

```bash
FERNANZEIGER_WYOMING_ASR=tcp://127.0.0.1:10301   # tinyasr-wyoming default bind
FERNANZEIGER_WHISTLE_WEIGHTS=                     # empty: Whistle would win over Wyoming ASR
```

The service is configured through its own env vars / CLI args (`TINYASR_MODEL`, `TINYASR_VAD`, `TINYASR_THREADS`, `TINYASR_LANG`, `TINYASR_BIND`; defaults: bind `127.0.0.1:10301`, VAD `silero_vad.onnx` next to the model, threads `1`, lang `de`) — see its README. `deploy/compose.yaml` runs it next to the hub with `network_mode: host` (so `127.0.0.1:10301` reaches it) and the model dir mounted read-only. Each utterance logs `tinyasr-wyoming: decode=Nms … transcript="…"` on the service side.

Model download (host paths; compose mounts `/var/lib/fernanzeiger/tinyasr` read-only into the service container):

```bash
tmp=$(mktemp -d) && cd "$tmp"
curl -fLO https://huggingface.co/TelegramMessenger/TinyASR/resolve/main/models/fr-de.tzf.gz
echo "bad824503ae2250abab9004e36e863746e540209e01200a2294314e185a6b226  fr-de.tzf.gz" | sha256sum -c -
gunzip -k fr-de.tzf.gz
curl -fLO https://huggingface.co/TelegramMessenger/TinyASR/resolve/main/models/silero_vad.onnx.gz
echo "4f4fd094f7d05a852d037c5c190c91fd2c0b87047f4f788da63ad7322e7fbc13  silero_vad.onnx.gz" | sha256sum -c -
gunzip -k silero_vad.onnx.gz
sudo install -d -m 755 /var/lib/fernanzeiger/tinyasr
sudo install -m 644 fr-de.tzf silero_vad.onnx /var/lib/fernanzeiger/tinyasr/
cd -
rm -rf "$tmp"
```

Then set `TINYASR_MODEL=/var/lib/fernanzeiger/tinyasr/fr-de.tzf` for the service (compose does this already) and `FERNANZEIGER_WYOMING_ASR=tcp://127.0.0.1:10301` for the hub in `deploy/.env`.

### Transcript correction

Before intent handling, the raw transcript is corrected against the known HA names (area labels, entity friendly names, aliases from the catalog, refreshed like the Whistle keyword bag but for every STT backend) plus a small fixed German command vocabulary (`Licht`, `Jalousie`, `einschalten`, …). Deterministic, no ML: normalized Levenshtein distance (lowercase, ä→ae, ö→oe, ü→ue, ß→ss, punctuation stripped) with a confidence threshold, plus glued-word splitting („Jalousiebüro“ → „Jalousie Büro“). Exact vocabulary words, common German function words, and a small list of protected correct German words (verb inflections like „schalte“, comparatives like „kälter“, synonyms/plurals like „Rollladen“, compounds like „Küchenlicht“) are never changed. A leading „nicht“ only becomes „Licht“ when the utterance is a switching command without an explicit light word **and** a place follows right after — a location phrase („Nicht in der Küche einschalten.“ → „Licht in der Küche einschalten.“, „Nicht im Büro ausschalten“ → „Licht im Büro ausschalten“) or a known room/entity name directly; real negations stay („Nicht einschalten“, „Nicht stören“, „Nicht die Küche“, „Nicht im Büro“). Glued splits must be near-exact with parts of at least 3 chars. Corrections are logged (`voice STT correction: "…" -> "…"`). `FERNANZEIGER_STT_CORRECTION=off` disables it. The logic is a pure function in `fernanzeiger-voice` (`correction.rs`) with unit tests. End-to-end checks against the real clips: `services/tinyasr-wyoming/tests/wyoming_clips.rs` (Wyoming protocol, in-process server) and `hub/crates/voice/tests/wyoming_tinyasr_e2e.rs` (hub client → running service → correction; set `TINYASR_WYOMING_BIN` to the built service binary) — both skip gracefully when models/clips are absent (`TINYASR_TEST_MODEL` / `TINYASR_TEST_VAD` / `TINYASR_TEST_CLIPS_DIR` override the default `/workspace/stt-bench` paths).

## Discovery (mDNS)

The hub announces `_fernanzeiger._tcp` (TXT `path=/frame`) from the address it listens on: `0.0.0.0` announces its IPv4 addresses, `[::]` both families, and a specific address only itself. It logs `mdns announced ...` once a packet has gone out on an interface. If nothing is announced within 5 s it logs `mdns announced nothing in 5 s` with the usual causes. The hub keeps running, so set a manual URL on the frame in that case. Stopping the hub with Ctrl-C or SIGTERM sends goodbye packets; a hub that is killed is listed by browsers for up to 75 minutes.

Check it from another machine or the same Mac:

```bash
dns-sd -B _fernanzeiger._tcp local
dns-sd -L Fernanzeiger _fernanzeiger._tcp local
dns-sd -G v4 fernanzeiger.local
```

Limits that are not bugs:

- macOS limits LAN multicast and connections per app (Local Network privacy). If the app that launched the hub was denied, the hub cannot send, and the mDNS daemon drops the interface without an error, so the hub's own `announced nothing` warning is the only sign. Allow the launching app under System Settings > Privacy & Security > Local Network, then restart the hub. `dns-sd -R` registers through the system's mDNSResponder instead, which is why it can work when the hub's own announcement does not.
- Docker Desktop on macOS or Windows runs containers in a VM, so `network_mode: host` is the VM's network and the announcement never reaches the LAN. Use a Linux host for the container, or run the binary natively, or set a manual URL.
- Two hubs on one LAN use the same instance name. The second announces `Fernanzeiger (2)` and logs `mdns name conflict`. The frame takes whichever it resolves first.
- The Android 6 frame lists the service as lost and found again about every 20 s while it is browsing. The frame uses the first resolved address, so this is harmless.

## Checks

```bash
cargo fmt --check
cargo clippy --workspace --locked -- -D warnings
cargo test --workspace --locked
```

## Deploy

For the full outsider path (weights, Piper, panels, API/MCP smoke, report-back),
follow [getting-started.md](getting-started.md). Short form on a Linux host with Docker:

```bash
cp deploy/.env.example deploy/.env   # once: HA URL/token, audio token, Wyoming, weights
# edit deploy/.env — see docs/cactus-weights.md for FERNANZEIGER_*_WEIGHTS
sudo ./scripts/fetch-cactus-weights.sh
docker compose -f deploy/compose.yaml up --build -d
```

`deploy/compose.yaml` always mounts `protocol/templates` as `FERNANZEIGER_TEMPLATES` so each frame gets a live-set snapshot (not the full HA catalog). Secrets stay in `deploy/.env` (gitignored). After code updates: `git pull` then the same `up --build -d`.

`network_mode: host` lets the mDNS advertisement reach the LAN. Docker Desktop on macOS or Windows cannot do that (see Discovery above). Port publishing does nothing in that mode.

On hub start you should see templates loaded from `/etc/fernanzeiger/templates`. When a panel connects: `live-set snapshot scoped to N entities` for that frame’s template.
