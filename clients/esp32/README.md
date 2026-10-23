# ESP32 client

Firmware for the ESP32 panels. The design is `docs/esp32-client.md`, the plan `docs/esp32-plan.md`.

Nothing here needs a board yet. `components/fz_core/` is portable C++17 with no ESP-IDF and no LVGL, and `host/` builds and tests it on a computer:

```bash
cmake -S clients/esp32/host -B build/esp32-host              # add -DFZ_SANITIZE=ON for ASan and UBSan
cmake --build build/esp32-host --parallel
ctest --test-dir build/esp32-host --output-on-failure
```

| Path | What |
| --- | --- |
| `components/fz_core/` | Portable core. One `CMakeLists.txt` serves the host build and, later, the ESP-IDF component build. |
| `host/` | Host build and tests (doctest, vendored in `host/third_party/`). The tests read `protocol/` and `design/` from the repository. |

What is in `fz_core`:

| Part | What |
| --- | --- |
| `fz/json.h` | A strict JSON reader and writer. |
| `fz/proto.h` | Protocol v1: every message, parse and build, `SeqGate`, `ReconnectBackoff`. Runs every file in `protocol/fixtures/`. |
| `fz/motion_primitives.h` | Easing, springs and tweens, the shape swap, the blink curve, the seeded random source. |
| `fz/motion_doc.h` | `assistant-motion.json` as typed data, with the rig defaults; the tolerant loader. |
| `fz/rig.h` | The rig simulation: the habitat clock, idle (blink, saccade, wander), sequences, `RigRuntime`. Passes `design/motion/conformance/`. |
| `fz/taps.h` | Tap reactions and the frame pacing rule. |
| `fz/model.h` | Screen profiles (embedded from `protocol/profiles/` at build time) and the frame template: parse, validate against a profile, cell geometry. Runs every file in `protocol/templates/`. |
| `fz/controls.h` | Optimistic state for lights and switches (`TileBoard`) and the dimmer slider throttle. |
| `fz/session.h` | The conversation with the hub with no socket in it: hello, snapshot, delta, config, acks, the sequence gates, the version errors, the backoff, the cached template. The transport feeds in events and carries out the actions it returns. |
| `fz/boards.h` | Scenes (the 1.2 s highlight), covers (motion, group aggregate, tap operation), climate (optimistic setpoint and mode, drag). |
| `fz/panel.h` | Decisions the panels share: what a tap on a scene or cover does, dimmer presets, the rail and the overview cards for a profile. |
| `fz/nav.h` | Page, overview, overlay and details navigation, and the idle timeout. |
| `fz/assistant.h` | The tile's controller: cues, messages (bubble, badge, takeover), the clock layout, taps. |
| `fz/text.h`, `fz/time.h`, `fz/calendar.h` | The German strings (climate, weather, clock face, labels), calendar time with the Central European DST rule, and the calendar filters, week and event placement. Ports of the Android widget logic with the same tests. |
| `fz/raster.h` | The reference renderer for the eyes: anti-aliased, no GPU, every shape, the rounded fill, the ring. Set `FZ_RENDER_DIR` and run the tests to get `presets.png`, all 24 presets on a sheet. |

Code rules (`docs/esp32-plan.md`): C++17, no exceptions, no RTTI, no `iostream`. Errors are return values.

End to end, against a real hub:

```bash
cmake --build build/esp32-host --target fz_e2e
clients/esp32/host/e2e/run.sh build/esp32-host/fz_e2e      # builds the hub with cargo if no binary is given
```

`fz_e2e` plays a 1024×600 panel named `wand-7zoll` with a small WebSocket client (`host/e2e/net.h`, host only). It checks the greeting, the profile and template, the features the hub lists, and that an assistant cue and a message sent through `/api/v1` reach the session.
