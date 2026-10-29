# Phase F — Panel memory plan

Status: **in progress** — items 1–3 merged (#60–#62); item 4 blocked on BSP (docs on `cursor/hosted-spiram-sdio-mempool-3664`). Extends `docs/esp32-memory-architecture.md`.

The panel should hold a **live set for this frame**, not a copy of Home Assistant. INTERNAL DRAM stays for SDIO/I2S DMA and stacks. Protocol data goes in PSRAM. Hub sends only what this frame needs.

## The four items (do in this order)

| # | Item | What it means | Fixes idle hub crash? |
| --- | --- | --- | --- |
| **1** | Temporal isolation | No `/audio` until the first hub snapshot (and config) has finished settling | No — only stops tap-during-connect overload |
| **2** | Frame-scoped snapshot | Hub only sends entities this template needs (~15), not hundreds of sensors | **Yes — main fix** |
| **3** | PSRAM protocol arena | Parse/entity graph intentionally in PSRAM; drop retained `template_json_` DOM | Yes — structural |
| **4** | Hosted ≥2.12.8 + SPIRAM SDIO mempool | Separate BSP upgrade track | Helps headroom only |

Do **not** start with item 4. Do **not** treat item 1 as the full product fix.

---

## 1 — Temporal isolation

**Goal:** Do not open `/audio` while the first hub dump is still landing.

### Connect sequence

1. Boot: Wi‑Fi (SDIO) → codec (I2S) → display (already done in Phase E)
2. Dial `/frame`
3. Apply first Snapshot + Config
4. Wait until memory floors look OK briefly (`mem_steady_ok`)
5. Mark ready for voice
6. Only then: assistant tap → `/audio`

### Work

- Flag `live_set_ready` (or equivalent) after first Snapshot+Config
- Voice refuse listen until ready; clear log line
- Optional: UI ignores tap until ready
- Update `docs/voice-panel-test.md`

### Done when

Tap during hub hello does **not** open `/audio`. (Idle hub can still crash until item 2.)

### Implementation notes

- `Session::live_set_ready()` after first Snapshot + Config; cleared on `begin_connect` / disconnect
- `fz::voice::set_live_set_ready` / `request_listen` refuse until ready; listen also waits briefly for DRAM floors

---

## 2 — Frame-scoped snapshot

**Goal:** Hub hello/snapshot only includes entities this frame’s template needs.

### Work

- Spec allow-list: template entity ids (+ weather/climate the template uses)
- Hub: filter snapshot + deltas for that frame session
- Panel: log entity count on snapshot
- Tests: small template → small snapshot
- Board: idle after hub Connected ≥5 min; free internal ≥24 KB; DMA largest ≥4 KB; no `sdio_rx_get_buffer`

### Done when

Idle hub no longer drains INTERNAL and panics SDIO. UI still shows every tile the template defines.

### Implementation notes

- `FrameTemplate::live_set_entity_ids()` — widgets, `options.cover` / `options.climate`, calendars
- Hub `Session` keep `entity_allow` from the hello template; filter Snapshot + EntityDelta (empty allow-filtered delta is skipped)
- No template → legacy full catalog for that session
- Panel logs `hub: snapshot N entities (live set)` + `mem_log("after-snapshot")` on first Connected
- Test: `ha_frame::snapshot_and_delta_only_include_template_live_set` (4 HA entities → 1)

---

## 3 — PSRAM protocol arena

**Goal:** Remaining JSON/entity strings must not refill INTERNAL as tiny `malloc` crumbs.

### Work

- PSRAM allocator/arena for `fz::json` + entity strings
- Stop retaining full `template_json_` DOM (keep `FrameTemplate` only)
- Measure: snapshot apply should not drop ~100 KB INTERNAL

### Done when

After hub hello + one voice turn, free internal ≥24 KB and DMA largest ≥4 KB.

### Implementation notes

- `fz::PsramAllocator` / `fz::String` (`fz/psram_alloc.h`): on ESP, `heap_caps_*` with `MALLOC_CAP_SPIRAM`; host uses `malloc` so the same types build in `fz_tests`
- `json::Value` stores strings / arrays / objects with that allocator — parse DOMs and `dump_psram` land in PSRAM on the panel
- `proto::EntityState` lasting string fields (`id`, `name`, `state`, …) are `fz::String`
- `Session` no longer keeps `template_json_`; `export_cache()` rebuilds wire via `model::dump_template(FrameTemplate)`
- Host: `templates: dump_template round-trips without a retained DOM` + existing session cache test
- Board proof: after Connected, `fz_mem: after-snapshot` should not show a ~100 KB INTERNAL cliff; after one voice turn free internal ≥24 KB, DMA largest ≥4 KB

---

## 4 — Hosted ≥2.12.8 + SPIRAM SDIO mempool

**Goal:** Move C6 SDIO RX pool toward PSRAM (BSP permitting).

### Work

- Bump `esp_hosted` / `esp_wifi_remote` when Waveshare BSP allows
- `MEMPOOL_PREFER_SPIRAM` + L2 cache line 64B (not 128B)
- Separate PR; only after items 2 and 3 are green

### Done when

Wi‑Fi soak OK; no SDIO TX regression; measured INTERNAL headroom improved.

### Investigation (Oct 2026) — **blocked; no version bump in-tree**

| Pin today (`main/idf_component.yml`) | Registry tip (checked) | Notes |
| --- | --- | --- |
| `waveshare/esp32_p4_wifi6_touch_lcd_7b` **==3.0.1** | Still the bring-up pin; BSP deps do not list hosted | Board demos / C6 slave matched this stack |
| `espressif/esp_hosted` **1.4.*** | Latest registry line is **3.0.x** (`esp-hosted-mcu`) | Different product line than 1.4 / the old ≥2.12.8 mempool docs |
| `espressif/esp_wifi_remote` **==1.2.5** | Tip ~**1.6.x** | Needs a hosted pair that matches the C6 firmware |

**Why we do not invent a bump here**

1. `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM` is not on the 1.4.* pin we ship; enabling it without a hosted that defines the Kconfig is a no-op or a configure failure.
2. Jumping to hosted **3.0.x** is a co-processor firmware + host rewrite, not a patch on 1.4 — needs Waveshare/C6 flash procedure and a full Wi‑Fi soak on the 7B.
3. The documented intermediate path (hosted ≥ **2.12.8**, wifi_remote ≥ **1.3.1**, `CACHE_L2_CACHE_LINE_64B`) still requires a C6 image that matches; our bring-up used Waveshare’s **1.4.*** / **1.2.5** pair with **128 B** L2 lines (`sdkconfig.defaults`).

**Enable recipe (when board-proven)**

1. Pick a hosted + wifi_remote pair that Waveshare (or Espressif) documents for P4+C6 SDIO, with `MEMPOOL_PREFER_SPIRAM`.
2. In `sdkconfig` / `sdkconfig.defaults`: set `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y`, clear `CONFIG_CACHE_L2_CACHE_LINE_128B`, set `CONFIG_CACHE_L2_CACHE_LINE_64B=y`.
3. Flash matching C6 slave firmware; soak Wi‑Fi + hub + voice; confirm no SDIO TX hang and better INTERNAL after Connected.

Until then: keep 1.4.* / 1.2.5 / 128 B L2; rely on items 2–3 for the idle-hub DRAM fix.

---

## Delivery

| Slice | Ships | Board proof |
| --- | --- | --- |
| Item 1 | Voice gated until snapshot settled | Tap-during-hello does not open `/audio` |
| Item 2 | Frame-scoped hub snapshot | Idle hub ≥5 min, no SDIO assert |
| Item 3 | PSRAM protocol path | Snapshot INTERNAL delta bounded; voice soak |
| Item 4 | Hosted bump (optional) | Wi‑Fi stress + mempool on SPIRAM |

One PR per slice when possible. Do not bundle item 4 with item 2.

## Out of scope

- ESP-SR / wake word
- Growing `RESERVE_INTERNAL` as the main fix
- Lazy I2S init
- Keeping the full HA catalog on the panel
