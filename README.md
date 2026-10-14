# Fernanzeiger

Wall panels for a home, driven by a small hub on the local network.

The frame dials the hub. The hub does not connect to the panel. There is no login: run it on a trusted LAN or a Tailscale tailnet.

## Layout

| Path | What it is |
| --- | --- |
| `hub/` | Rust workspace. `core` holds entities, `proto` the JSON envelope, `ha` the Home Assistant WebSocket client, `server` the axum binary. |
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

The process listens on `0.0.0.0:8787` (`FERNANZEIGER_BIND` overrides it) and advertises `_fernanzeiger._tcp` on that port. `GET /health` returns JSON, including `frames` (connected panels) and `entities`. `GET /frame` is the panel WebSocket. `/api` and `/mcp` are not implemented yet.

`FERNANZEIGER_HA_URL` is the Home Assistant base URL (`http://192.168.178.10:8123` or an already-websocket `ws://` URL). `FERNANZEIGER_HA_TOKEN` is a long-lived access token. If either is unset, the hub still runs and `hello` gets an empty snapshot.

```bash
cargo fmt --check
cargo clippy --workspace --locked -- -D warnings
cargo test --workspace --locked
```

## Frame

JDK 21 runs Gradle. The app bytecode targets Java 17 so the DEX still runs on Android 6. Set `ANDROID_HOME` to an SDK with platform 35 and build-tools 34.0.0.

The frame discovers `_fernanzeiger._tcp` with `NsdManager` and dials `ws://<hub>:8787/frame`. A long-press on the panel saves a manual URL (for example `ws://192.168.178.20:8787/frame`) which overrides discovery. Cleartext `ws://` is allowed because the hub is a LAN address; targetSdk 35 blocks it otherwise.

```bash
cd frame-app
./gradlew lint testDebugUnitTest assembleDebug
```

The debug APK is `app/build/outputs/apk/debug/app-debug.apk`. The target panel is 1280×800, landscape, 32-bit ARM.

### Microphone check (debug APK)

Double-tap the canvas, or start the activity with the boolean extra `mic_test`. The panel records about 4 seconds at 16 kHz, PCM16. A double-tap uses `MIC` and one channel. Two more extras select the capture path:

- `mic_source`: `MIC`, `VOICE_RECOGNITION`, `CAMCORDER`, `VOICE_COMMUNICATION`, or `DEFAULT`. Anything else is logged and falls back to `MIC`.
- `mic_channels`: `1` or `2`.

The codec sits about 1–2% of full scale away from zero, so RMS and peak are computed after subtracting the DC mean. Logcat tag `FernMic` prints `mean`, `ac_rms`, `ac_peak`, and a per-500 ms `ac_peak` list, plus whether `AudioRecord` initialized. The canvas shows the short line (mean and the two AC levels). The raw samples, offset included, are written to the app external files directory. The log prints that path, typically `/sdcard/Android/data/de.tillmaessen.fernanzeiger/files/mic_test.wav`.

targetSdk 35 requires a runtime grant. The activity requests `RECORD_AUDIO`. On a device without a dialog, grant it from adb:

```bash
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell pm grant de.tillmaessen.fernanzeiger android.permission.RECORD_AUDIO
adb shell am start -n de.tillmaessen.fernanzeiger/.FrameActivity --ez mic_test true --es mic_source VOICE_RECOGNITION --ei mic_channels 1
adb logcat -s FernMic
adb pull /sdcard/Android/data/de.tillmaessen.fernanzeiger/files/mic_test.wav
```

The launch activity is `de.tillmaessen.fernanzeiger.FrameActivity`. A release build ignores the double-tap and the extras.

## Deploy

```bash
docker compose -f deploy/compose.yaml up --build
```

`network_mode: host` lets the mDNS advertisement reach the LAN. Port publishing does nothing in that mode. Set `FERNANZEIGER_HA_URL` and `FERNANZEIGER_HA_TOKEN` in the Compose environment when Home Assistant is on the LAN.

## CI

`.github/workflows/ci.yml` runs the hub checks and the frame Gradle tasks, and uploads the debug APK. This repository is hosted on Origin, which runs that workflow only after Depot or Buildkite is connected.

## License

MIT. Copyright (c) 2026 Till Maessen.
