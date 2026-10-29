# Phase F — Panel live-set memory contract

Status: **plan** (not started). Extends `docs/esp32-memory-architecture.md` after Phase E.

Related: voice panel path (`docs/voice-panel-test.md`), hub session/catalog, `fz_net/mem_budget`.

## Problem (one sentence)

After hub hello the panel still builds a large INTERNAL DRAM string/JSON graph from the full HA panel-domain catalog; contiguous DMA for C6 SDIO collapses and `sdio_rx_get_buffer` asserts — with or without voice.

## Product contract

The panel holds a **live set for this frame**, not a copy of Home Assistant.

| In the live set | Not in the live set |
| --- | --- |
| Entities referenced by the frame template | Unreferenced `sensor` / `binary_sensor` catalog rows |
| Entities needed for open sheets / climate / weather bands the template uses | Agent/full-catalog APIs (separate hub endpoints if needed later) |
| Protocol parse scratch in **PSRAM** | Default `new`/`malloc` tiny crumbs in INTERNAL |
| DMA owners claimed at boot (SDIO, I2S) | Late DMA claims; `/audio` during first snapshot |

## Why this order

Do **4 → 1 → 2 → 3**. Cheapest safety first, biggest DRAM win next, structural placement after the payload shrinks, BSP/hosted upgrade last (highest external risk).

```
F0  Temporal isolation          ← stop tap/listen during first hub dump
F1  Frame-scoped snapshot       ← hub sends less; idle hub survives
F2  PSRAM protocol arena        ← remaining protocol cannot refill INTERNAL
F3  Hosted SPIRAM SDIO mempool  ← move Wi‑Fi RX tax off INTERNAL (BSP track)
```

Do **not** start with F3: it fights the Waveshare pin and does not remove the parse storm. Do **not** treat F0 as the product fix: it only orders work.

---

## F0 — Temporal isolation (boot / connect sequence)

**Goal:** Never run `/audio` (or other INTERNAL-heavy extras) while the first snapshot + config are still landing.

### Connect sequence (runtime)

1. Wi‑Fi up (DMA owner A already claimed at boot)
2. Codec claimed (DMA owner B) — already Phase E
3. Display + UI
4. Dial `/frame`
5. Wait until: `session hello` handled, first **Snapshot** applied, first **Config** applied, and `mem_steady_ok()` true for a short settle (e.g. 1–2 s of fps lines above floor)
6. Mark panel `voice_ready` / `live_set_ready`
7. Only then: accept assistant tap → dial `/audio`

### Work items

| # | Task | Where |
| --- | --- | --- |
| F0.1 | Session (or net) flag: `live_set_ready` after first Snapshot+Config | `fz_core` / `main` pump |
| F0.2 | `fz::voice::request_listen` / `run_listen_turn` refuse until ready; log clearly | `voice_task.cpp` |
| F0.3 | Optional UI: ignore or queue tap with short feedback | `fz_ui` / App |
| F0.4 | Document sequence in `voice-panel-test.md` | docs |

### Acceptance

- Tap during hub hello: log `voice not ready` (or equivalent); **no** second WebSocket; no crash from overlap alone.
- After ready: tap still works when F1/F2 are done.
- **Does not** by itself keep free internal ≥24 KB after idle hub snapshot.

---

## F1 — Frame-scoped snapshot (highest leverage)

**Goal:** Hub hello/snapshot only includes entities this frame needs.

### Design

- Derive allow-list from the frame template entity ids (+ explicit extras the panel always needs: weather/climate sources the template references).
- Snapshot and subsequent deltas for that session are filtered to the allow-list.
- Full catalog remains a hub/server concern (API for agents later if needed) — **not** pushed over `/frame` to the P4.

### Work items

| # | Task | Where |
| --- | --- | --- |
| F1.1 | Spec: which ids enter the allow-list (template walk + known bands) | `docs/` + hub protocol note |
| F1.2 | Hub: build allow-list when binding a frame; filter `Catalog::snapshot_parts` / session hello | `hub/crates/…` |
| F1.3 | Hub: filter entity deltas the same way for that session | hub session |
| F1.4 | Panel: assert/log entity count on snapshot; soft metric | `fz_core` session |
| F1.5 | Host tests: small template → small snapshot; id outside template absent | hub +/or host tests |
| F1.6 | Board soak: idle after hub Connected ≥5 min; free internal ≥24 KB, DMA ≥4 KB | on-device |

### Acceptance

- Idle hub (no tap): no `sdio_rx_get_buffer`; fps line stays above Phase E floors.
- UI still shows all tiles the template defines (no blank lights that are on the frame).
- Snapshot entity count roughly O(template refs), not O(HA sensors).

### Dependency

Ship after or with F0 so voice does not race the (now smaller) first dump. F1 alone is what makes **idle** stable.

---

## F2 — PSRAM protocol arena

**Goal:** Even a moderately sized live set cannot refill INTERNAL via JSON/`std::string` crumbs.

### Design

- Parse hub text from the existing PSRAM assemble buffer into **SPIRAM-backed** structures (custom allocator or arena for `fz::json` + `EntityState` strings).
- Stop retaining full `template_json_` DOM if only `FrameTemplate` is needed at runtime.
- Board maps should reference live-set data without duplicating every string into INTERNAL maps where avoidable.

### Work items

| # | Task | Where |
| --- | --- | --- |
| F2.1 | Spike: PSRAM allocator for protocol strings; measure INTERNAL delta on one snapshot | `fz_core` / `fz_net` |
| F2.2 | Route `json::parse` node storage through PSRAM arena | `json.cpp` |
| F2.3 | EntityState / board string storage in PSRAM (or views into arena) | `proto` / boards |
| F2.4 | Drop or SPIRAM-blob `template_json_` retain path | `session.cpp` |
| F2.5 | Host tests + board: snapshot apply INTERNAL free drop ≪ today’s ~100 KB | tests + soak |

### Acceptance

- Applying a frame-scoped snapshot changes free internal by a small, bounded amount (target: single-digit KB steady, not ~100 KB).
- DMA largest stays ≥4 KB through hello + tab walk + one voice turn.

### Dependency

Best after F1 (smaller payloads). Can start the spike in parallel with F1.2–F1.3.

---

## F3 — Hosted SPIRAM SDIO mempool (BSP track)

**Goal:** Reduce the architectural INTERNAL tax of C6 SDIO RX so DMA headroom is less fragile.

### Design

- Bump `esp_hosted` ≥ 2.12.8 and `esp_wifi_remote` ≥ 1.3.1 (BSP permitting).
- Enable `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM`.
- Switch L2 cache line to **64B** (required with SPIRAM mempool; 128B breaks SDIO TX).

### Work items

| # | Task | Where |
| --- | --- | --- |
| F3.1 | Spike on a branch: component bumps vs Waveshare BSP 3.0.1 | `idf_component.yml` |
| F3.2 | sdkconfig: SPIRAM mempool + L2 64B; document conflict with 128B | `sdkconfig.defaults` |
| F3.3 | Wi‑Fi soak + SDIO TX/RX stress; no error 258 | on-device |
| F3.4 | Merge only if F1+F2 already green (do not use F3 to hide parse storms) | process |

### Acceptance

- Wi‑Fi + hub + voice soak without SDIO TX regression.
- INTERNAL free/DMA headroom improved vs F1+F2 alone (measure, don’t assume).

### Dependency

**Last.** Independent risk from F0–F2; never block voice/live-set work on it.

---

## Board gates (unchanged floors)

Keep `fz/net/mem_budget.h` floors. After F1+F2:

| Moment | Free internal | DMA largest |
| --- | --- | --- |
| After hub Connected (idle 30 s) | ≥ 24 KB | ≥ 4 KB |
| During / after one voice turn | ≥ 24 KB | ≥ 4 KB |
| Tab walk + Alles | ≥ 24 KB | ≥ 4 KB |

Log `fz_mem:` stages through F0 settle and first snapshot.

---

## Suggested delivery slices

| Slice | Ships | Board proof |
| --- | --- | --- |
| **F0** | Connect sequence + voice gated | Tap-during-hello does not open `/audio` |
| **F1** | Frame-scoped hub snapshot | Idle hub ≥5 min, no SDIO assert |
| **F2** | PSRAM protocol path | Snapshot INTERNAL delta bounded; voice soak |
| **F3** | Hosted bump (optional) | Wi‑Fi stress + mempool on SPIRAM |

Each slice gets its own PR when possible; do not bundle F3 with F1.

## Out of scope for Phase F

- ESP-SR / wake word
- Growing `RESERVE_INTERNAL` as the main fix
- Lazy I2S init
- Keeping full HA catalog on the panel “just in case”
