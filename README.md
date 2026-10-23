# Fernanzeiger

Wall panels for a home, driven by a small hub on the local network.

The frame dials the hub. The hub does not connect to the panel. There is no login: run it on a trusted LAN or a Tailscale tailnet.

## Layout

| Path | What it is |
| --- | --- |
| `hub/` | Rust workspace. `core` holds entities, `proto` the JSON envelope, `ha` the Home Assistant WebSocket client, `server` the axum binary. |
| `clients/android/` | Android app, minSdk 23. A fullscreen canvas draws the template: rail, pages, lights, switches, and dimmers. OkHttp is the only network library. |
| `protocol/` | Version 1 messages: the README, a JSON Schema, and golden fixtures. |
| `deploy/` | Hub image and Compose file. Host networking is there for mDNS. |
| `design/` | The look and the motion every client draws: tokens, the assistant motion file, fonts, icons. See `docs/clients.md`. |
| `docs/` | Architecture and how to contribute. |

## Hub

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

`/mcp` is an MCP server on the same address and with the same bearer token as `/api/v1`, so it is off until `FERNANZEIGER_API_TOKEN` is set. It speaks Streamable HTTP, without sessions. The tools are `list_frames`, `get_state`, `set_assistant`, `send_message`, `list_messages`, `delete_message`, and `wait_for_events`. Each runs the function behind its `/api/v1` route. `FERNANZEIGER_MCP_ALLOWED_HOSTS` is an optional comma-separated list of `Host` values (`hub.local:8787,192.168.178.10:8787`); unset, any host passes and the token is the gate. A request with an `Origin` header (a browser page) is refused. The plan for the rest is `docs/system-api-plan.md`.

```bash
claude mcp add --transport http fernanzeiger http://<hub>:8787/mcp \
  --header "Authorization: Bearer $FERNANZEIGER_API_TOKEN"
```

`FERNANZEIGER_HA_URL` is the Home Assistant base URL (`http://192.168.178.10:8123` or an already-websocket `ws://` URL). `FERNANZEIGER_HA_TOKEN` is a long-lived access token. If either is unset, the hub still runs and `hello` gets an empty snapshot.

`FERNANZEIGER_TEMPLATES` is a directory with one `<frame_id>.json` per frame, so each room can have its own content. `FERNANZEIGER_TEMPLATE` is the template for every frame that has no file there (`pages`, `widgets`, `rail`, `idle`, `night`, optional `calendars`). `FERNANZEIGER_LAYOUT` is the same path when `TEMPLATE` is unset. A template is written for one screen profile (`profile`, default `wall-1280x800`; `protocol/profiles/` has the others) and is sent only to a frame whose screen has that profile. See `protocol/README.md` and `protocol/templates/kueche-flur.json`. If no template applies, or the file is invalid, the frame keeps whatever template it cached.

### Discovery (mDNS)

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

```bash
cargo fmt --check
cargo clippy --workspace --locked -- -D warnings
cargo test --workspace --locked
```

## Frame

JDK 21 runs Gradle. The app bytecode targets Java 17 so the DEX still runs on Android 6. Set `ANDROID_HOME` to an SDK with platform 35 and build-tools 34.0.0.

The frame discovers `_fernanzeiger._tcp` with `NsdManager` and dials `ws://<hub>:8787/frame`. A long-press on the panel saves a manual URL (for example `ws://192.168.178.20:8787/frame`) which overrides discovery. Cleartext `ws://` is allowed because the hub is a LAN address; targetSdk 35 blocks it otherwise.

The canvas is a 1280×800 landscape grid: 112 px rail, 16 px side margins, 24 px top and bottom, 176 px cells, 16 px gutters. Pages, the rail, and the All overview come from the template. A light or switch tile toggles on tap (`switch` calls `switch.turn_on` / `switch.turn_off`). A dimmer's value opens a fullscreen slider; presets and the slider send `brightness`, at most every 150 ms while the finger moves, plus the final value on release. The panel shows that change immediately, reverts it on an error `ack`, and replaces it when `entity_delta` arrives. Idle returns to the template's home page. A scene tile runs its scene on a tap and lights up for a moment; a scene bar has one pill per scene. A cover tile stops a moving cover and otherwise opens or closes it; a tile two cells wide has Auf, Stopp, and Zu buttons, and a cover group sends the call to every member. A long-press on a light or switch opens a short details sheet. A long-press on the empty rail sets the hub URL. Titles and the clock use Gravitas One (OFL, `design/fonts/gravitas-one/`). UI text uses Libre Franklin 400, 600, and 700 (OFL, `design/fonts/libre-franklin/`). Names and units are 600; labels, buttons, and the rail are 700 and uppercase. A 1×1 tile label is 13 px with 0.06 em tracking. Climate figures and calendar times use Source Code Pro (OFL, `design/fonts/source-code-pro/`). Icons are Lucide (ISC, `design/icons/lucide/`). Colors, type sizes and shapes are in `design/tokens.json`; `PanelTheme` is checked against it. The fonts and `assistant-motion.json` are packed from `design/` by the `syncDesignAssets` Gradle task.

```bash
cd clients/android
./gradlew lint testDebugUnitTest assembleDebug
```

The debug APK is `app/build/outputs/apk/debug/app-debug.apk`. The target panel is 1280×800, landscape, 32-bit ARM. The launch activity is `de.tillmaessen.fernanzeiger.FrameActivity`.

## Deploy

```bash
docker compose -f deploy/compose.yaml up --build
```

`network_mode: host` lets the mDNS advertisement reach the LAN on a Linux host. Docker Desktop on macOS or Windows cannot do that (see Discovery above). Port publishing does nothing in that mode. Set `FERNANZEIGER_HA_URL` and `FERNANZEIGER_HA_TOKEN` in the Compose environment when Home Assistant is on the LAN.

## CI

`.github/workflows/ci.yml` runs the hub checks and the frame Gradle tasks, and uploads the debug APK. This repository is hosted on Origin, which runs that workflow only after Depot or Buildkite is connected.

## License

MIT. Copyright (c) 2026 Till Maessen.
