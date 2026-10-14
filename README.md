# Fernanzeiger

Wall panels for a home, driven by a small hub on the local network.

The frame dials the hub. The hub does not connect to the panel. There is no login: run it on a trusted LAN or a Tailscale tailnet.

## Layout

| Path | What it is |
| --- | --- |
| `hub/` | Rust workspace. `core` holds entities, `proto` the JSON envelope, `ha` a Home Assistant client placeholder, `server` the axum binary. |
| `frame-app/` | Android app, minSdk 23. A fullscreen canvas shows the link state and entity count. OkHttp is the only network library. |
| `protocol/` | Version 1 messages: the README, a JSON Schema, and golden fixtures. |
| `deploy/` | Hub image and Compose file. Host networking is there for mDNS. |
| `docs/` | Architecture and how to contribute. |

## Hub

Requires Rust 1.83 or newer. `hyper-util` is pinned to 0.1.20 because 0.1.21 needs Rust 1.85.

```bash
cd hub
cargo run -p fernanzeiger-server
```

The process listens on `0.0.0.0:8787` (`FERNANZEIGER_BIND` overrides it). `GET /health` returns JSON, including `frames` (connected panels). `GET /frame` is the panel WebSocket. `/api`, `/mcp`, and mDNS are not implemented yet.

```bash
cargo fmt --check
cargo clippy --workspace --locked -- -D warnings
cargo test --workspace --locked
```

## Frame

JDK 21 runs Gradle. The app bytecode targets Java 17 so the DEX still runs on Android 6. Set `ANDROID_HOME` to an SDK with platform 35 and build-tools 34.0.0.

The frame dials `ws://10.0.0.1:8787/frame` (`HubSettings`). That constant is the stand-in until mDNS. Cleartext `ws://` is allowed because the hub is a LAN address; targetSdk 35 blocks it otherwise.

```bash
cd frame-app
./gradlew lint testDebugUnitTest assembleDebug
```

The debug APK is `app/build/outputs/apk/debug/app-debug.apk`. The target panel is 1280×800, landscape, 32-bit ARM.

## Deploy

```bash
docker compose -f deploy/compose.yaml up --build
```

`network_mode: host` lets a later mDNS advertisement reach the LAN. Port publishing does nothing in that mode.

## CI

`.github/workflows/ci.yml` runs the hub checks and the frame Gradle tasks, and uploads the debug APK. This repository is hosted on Origin, which runs that workflow only after Depot or Buildkite is connected.

## License

MIT. Copyright (c) 2026 Till Maessen.
