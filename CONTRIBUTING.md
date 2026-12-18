# Contributing

## Documentation rule (binding)

Every change that touches **structure, APIs, endpoints, env vars, partitions or terms** must update
the docs in the **same PR**:

1. **`docs/glossary.md`** — new, renamed or removed terms go into the glossary table.
2. **`docs/architecture.md`** — the mermaid diagram ("Update and content flow") must match the
   current structure; update it when endpoints, components, partitions or update flows change.
3. **`docs/esp32-plan.md`** — mark plan items done/open as they change.

Reviewers check this; a PR that changes behavior without touching the matching doc is sent back.

## Tests

- Hub: `cargo test` in `hub/` (voice engine features off if the Cactus download is unavailable:
  `--no-default-features`).
- ESP32 host build: `cmake -S clients/esp32/host -B clients/esp32/host/build && cmake --build clients/esp32/host/build`,
  then run `fz_tests` and `fz_ui_tests` from the build dir.
- Device firmware builds only on a machine with ESP-IDF: `idf.py build` in `clients/esp32`.
