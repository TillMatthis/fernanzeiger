# Android frame

> Internal documentation, not a setup guide for third parties.

The Android client of the wall panel. The ESP32 client is `clients/esp32/README.md`; both draw the contract in `design/` and `protocol/` (`docs/clients.md`).

JDK 21 runs Gradle. The app bytecode targets Java 17 so the DEX still runs on Android 6. Set `ANDROID_HOME` to an SDK with platform 35 and build-tools 34.0.0.

The frame discovers `_fernanzeiger._tcp` with `NsdManager` and dials `ws://<hub>:8787/frame`. A long-press on the panel saves a manual URL (for example `ws://192.0.2.20:8787/frame`) which overrides discovery. Cleartext `ws://` is allowed because the hub is a LAN address; targetSdk 35 blocks it otherwise.

The canvas is a 1280×800 landscape grid: 112 px rail, 16 px side margins, 24 px top and bottom, 176 px cells, 16 px gutters. Pages, the rail, and the All overview come from the template. A light or switch tile toggles on tap (`switch` calls `switch.turn_on` / `switch.turn_off`). A dimmer's value opens a fullscreen slider; presets and the slider send `brightness`, at most every 150 ms while the finger moves, plus the final value on release. The panel shows that change immediately, reverts it on an error `ack`, and replaces it when `entity_delta` arrives. Idle returns to the template's home page. A scene tile runs its scene on a tap and lights up for a moment; a scene bar has one pill per scene. A cover tile stops a moving cover and otherwise opens or closes it; a tile two cells wide has Auf, Stopp, and Zu buttons, and a cover group sends the call to every member. A long-press on a light or switch opens a short details sheet. A long-press on the empty rail sets the hub URL. Titles and the clock use Gravitas One (OFL, `design/fonts/gravitas-one/`). UI text uses Libre Franklin 400, 600, and 700 (OFL, `design/fonts/libre-franklin/`). Names and units are 600; labels, buttons, and the rail are 700 and uppercase. A 1×1 tile label is 13 px with 0.06 em tracking. Climate figures and calendar times use Source Code Pro (OFL, `design/fonts/source-code-pro/`). Icons are Lucide (ISC, `design/icons/lucide/`). Colors, type sizes and shapes are in `design/tokens.json`; `PanelTheme` is checked against it. The fonts and `assistant-motion.json` are packed from `design/` by the `syncDesignAssets` Gradle task.

```bash
cd clients/android
./gradlew lint testDebugUnitTest assembleDebug
```

The debug APK is `app/build/outputs/apk/debug/app-debug.apk`. The target panel is 1280×800, landscape, 32-bit ARM. The launch activity is `de.tillmaessen.fernanzeiger.FrameActivity`.
