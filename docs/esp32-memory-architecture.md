# ESP32 memory & rendering architecture

Status: **Phases A–D implemented** (`cursor/esp32-memory-architecture-0e78`). **Phase E** shipped on the voice path (boot DMA ownership) but **does not** stop post-hub INTERNAL collapse — see board logs Oct 2026. **Phase F** is the live-set contract: sequenced plan in `docs/esp32-memory-phase-f.md`.

Related: `docs/esp32-memory-phase-f.md` (F0–F3 plan), `docs/esp32-rendering.md`, `docs/esp32-board-7b.md`, `docs/esp32-bringup.md`, `docs/voice-panel-test.md`.

## Problem (one sentence)

After C6 SDIO Wi‑Fi, internal DRAM is reserved for DMA; runtime TrueType + a full retained LVGL tree do not fit in the leftover DRAM, and pool-eviction patches cannot create capacity. Voice (I2S) is a second DMA owner and must claim at boot — hub traffic must not spend the freelist that SDIO and I2S need.

## Non-goals

- Dropping rooms, widget kinds, or design-token look from a metre away.
- Growing the LVGL DRAM freelist (128 KB already starved SDIO on-device).
- Another soft-fail / drip / evict-fonts treadmill.
- Tap-time “skip codec if thin” or bumping `RESERVE_INTERNAL` as the product fix.
- Lazy I2S init on first listen / reopening I2S for Piper sample rates.

## Goals

| Goal | Measure |
| --- | --- |
| Wi‑Fi + UI coexist | DMA largest ≥ 4 KB steady; no `sdio_rx_get_buffer` |
| Wi‑Fi + UI + hub + voice | Free internal ≥ 24 KB, DMA largest ≥ 4 KB after hub Connected; tap-to-talk works |
| Page switch feels instant | ≤ 60 ms to first useful paint (existing budget) |
| Complete current page | No blank labels / missing cards after switch settles |
| Dimmer / heat sheets open | Real sheet, not toggle-only fallback |
| Alles is static | Layout snapshot in PSRAM; no live mini-pages |
| Stop the fix loop | No new “largest free N KB” headroom knobs as the main lever |

## Target model

```
┌─────────────────────────────────────────────────────────────┐
│ PSRAM (plenty)                                              │
│  • LVGL heap (objects, styles, strings)                     │
│  • Framebuffers (BSP / adapter — already here)              │
│  • Overview / Alles snapshots                               │
│  • Icon rasters, hub JSON assemble, PCM scratch             │
│  • Protocol / entity strings above ALWAYSINTERNAL           │
└─────────────────────────────────────────────────────────────┘
┌─────────────────────────────────────────────────────────────┐
│ Internal DRAM (scarce)                                      │
│  • C6 SDIO DMA (owner A, claimed at Wi‑Fi bring-up)         │
│  • I2S TX+RX DMA (owner B, claimed after Wi‑Fi, before UI)  │
│  • FreeRTOS / stacks that must stay internal                │
│  • Tiny driver crumbs (ALWAYSINTERNAL)                      │
│  • Headroom: ≥24 KB free, DMA largest ≥4 KB steady          │
└─────────────────────────────────────────────────────────────┘
┌─────────────────────────────────────────────────────────────┐
│ Flash                                                       │
│  • Baked LVGL bitmap fonts (type ladder + DE glyphs)        │
│  • Firmware, assets                                         │
└─────────────────────────────────────────────────────────────┘
```

### 1. Fonts: bake bitmaps (decision)

Runtime `tiny_ttf` is **not required** on-device. It was chosen for asset flexibility; it forces DRAM lock-bearing cache headers and caused the freelist war.

**Do instead:**

- At **build time**, generate LVGL bitmap fonts from `design/fonts/` at the discrete sizes already used by `font_snap` / the type scale (rail, label, value, title, clock, body, …).
- Include German glyphs (ÄÖÜäöüß) and digits/punctuation the UI uses.
- Ship fonts as `.c` / flash-const `lv_font_t`; `Fonts::get` returns pointers into that table — **no `lv_tiny_ttf_create` on ESP**.
- Host / Android may keep TTF for design iteration; ESP matches Gestalt via the same source TTFs rendered once in CI/build.

**Acceptance:** side-by-side Home (bitmap vs current TTF) from a metre — same Gestalt; serial shows no tiny_ttf create; DRAM pool for fonts ≈ 0.

Optional later: one Gravitas clock face as bitmap only (large, few glyphs).

### 2. Allocator: LVGL in PSRAM (best practice)

With no TTF cache mutexes in `lv_malloc` crumbs, follow esp-hosted / Waveshare-class practice:

- Route **LVGL heap to PSRAM** (`CONFIG_LV_USE_CUSTOM_MALLOC` → `MALLOC_CAP_SPIRAM`), same idea as other P4 + SDIO projects.
- Keep `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL` for SDIO DMA.
- Keep Wi‑Fi **before** display.
- Delete or shrink the 64 KB BSS freelist to a last-resort path only if a remaining OSAL lock still requires DRAM (measure; do not assume).

**Acceptance:** after Home + tab walk + sheet open, internal free and DMA largest stay healthy; UI does not blank from PSRAM mutex issues (TTF gone).

### 3. Live set: only what is on screen now

Product density unchanged; **simultaneous** LVGL objects bounded.

| Surface | Rule |
| --- | --- |
| Pages | One hot page. On tab: free old tree, build new. Budget ≤ 60 ms to first paint. |
| Build order | Assistant / chrome first, then tiles; no font eviction treadmill. |
| Alles | **Static** card layout + PSRAM snapshot (or flat preview). No live updating page trees under Alles. |
| Sheets | One reusable sheet layer; open only when object heap allows; no ghost overlay. |
| Icons | Keep mask cache in PSRAM; unchanged concept. |

**Acceptance:** tab switch never leaves empty scaffolding; Alles does not mint scratch pages while browsing cards unless explicitly refreshing a snapshot offline.

### 4. What we stop doing

- Font eviction / remint as a memory strategy.
- Tuning `kLvSheetHeadroom` / drip floors as the primary fix.
- PSRAM spill for “small” TTF locks.
- Growing the DRAM freelist to fit the old TTF model.

## Implementation phases

Do in order; each phase must be flash-verified on the 7B board before the next.

### Phase A — Bitmap font pipeline (unblocks allocator)

1. Add a build script (e.g. `lv_font_conv` or project-owned converter) from `design/fonts` + size ladder + glyph set → generated C fonts under `clients/esp32/`.
2. Wire `fz_ui` `Fonts` on `ESP_PLATFORM` to the table; leave host on TTF if needed for look tests, or generate the same bitmaps for host parity.
3. Remove ESP prewarm / tiny_ttf create path; drop glyph-cache DRAM assumptions from comments and soft-fail gates that exist only for TTF.
4. Host: extend or keep golden looks; board: visual Gestalt check.

### Phase B — PSRAM LVGL heap

1. Change `lv_mem_psram.cpp` to allocate LVGL from PSRAM by default (or CLIB + SPIRAM policy once safe).
2. Remove the 64 KB freelist (or gate behind a compile flag for A/B).
3. Confirm Wi‑Fi + SDIO still have DMA headroom after long soak.
4. Delete eviction / overlay-font-reclaim paths that exist only for the freelist.

### Phase C — Live-set hygiene

1. Enforce free-before-build on tab (already intended); remove remint races.
2. Alles: static representation only; snapshot refresh as an explicit/background step, never N live trees.
3. Sheet: single recycled layer; fail closed without toggle storms.
4. Revisit drip: with PSRAM heap, prefer one-shot page build if ≤ 60 ms; keep staging only if measured over budget.

### Phase D — Docs & cleanup

1. Update `docs/esp32-rendering.md` and `docs/esp32-plan.md` fonts row to “bitmap on ESP, TTF source in design/”.
2. Close or supersede DRAM-harden PR tips that only move freelist headroom.
3. Changelog: architecture change, not another “freeze drip at N KB”.

### Phase E — DMA ownership & hub DRAM diet

A–D fixed LVGL vs SDIO. Hub WebSocket + session strings + lazy I2S broke the same budgets again (Oct 2026: free internal ~117 KB at panel-up → ~0–5 KB after hub hello; `sdio_rx_get_buffer` assert; tap → `i2s_alloc_dma_desc` / BSP abort).

#### DMA owners

| Owner | Claim stage | Hold | Symbols |
| --- | --- | --- | --- |
| A — C6 SDIO | Early Wi‑Fi, before display | Forever while linked | `fz::net::wifi_start_sta` |
| B — I2S codec | After Wi‑Fi, before display (if `FZ_AUDIO_TOKEN` set) | Panel lifetime | `fz::board::audio_init` |
| (temporary) mDNS | Only if floors allow; always `mdns_free()` | One-shot | `discover_hub` |

Hub `/frame` and `/audio` WebSockets are **not** DMA owners. They dial only when floors allow (`fz::net::mem_budget`).

#### Boot order

`NVS` → Wi‑Fi (A) → codec (B) → display/LVGL → UI/voice task → settle → `fz::net::start` (mDNS optional, hub dial).

#### Floors (`fz/net/mem_budget.h`)

| Gate | Free internal | DMA largest |
| --- | --- | --- |
| Before `audio_init` | — | ≥ 16 KB |
| Hub /audio dial, steady fps | ≥ 24 KB | ≥ 4 KB |
| mDNS | ≥ 64 KB | ≥ 8 KB |

#### Hub DRAM diet

- `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=256` (was 1024) so medium protocol strings prefer PSRAM.
- WebSocket `buffer_size` 4 KB (assemble stays in `PsramAssemble`).
- Audio binary path: `take_bytes()` — no `std::string` bounce.
- PCM capture/resample buffers: `MALLOC_CAP_SPIRAM`.
- Playback rate: hub wire is 16 kHz; never reopen I2S after boot (panel fallback-resamples only if a non-16 kHz rate arrives).

#### Acceptance (board)

- Boot log: `fz_mem: post-wifi`, `fz_codec: codec ready`, `fz_mem: panel-up` **before** hub hello.
- After hub Connected + one voice turn: free internal ≥ 24 KB, DMA largest ≥ 4 KB; no SDIO assert; no I2S `NO_MEM`.
- Prefer configured Hub URL; mDNS one-shot only when floors allow.

## Success criteria (board)

Flash tip after Phase B at minimum:

- `App version` matches tip; boot: Wi‑Fi then panel.
- Home: clock + RÄUME + room tiles visible; no blank rail.
- Tab × all pages: complete content within a few hundred ms; no WDT.
- Dimmer: sheet with slider (not “pool thin; toggle instead”).
- Alles: cards visible; pool/DMA stats stable over minutes.
- Log: no tiny_ttf; no freelist “exhausted”; DMA largest stays kilobytes-scale.

After Phase E: Wi‑Fi → codec → panel before hub (DMA owners OK). **Idle/hub DRAM survival and safe voice need Phase F** (`docs/esp32-memory-phase-f.md`).

### Phase F — Live-set contract (in progress)

Four items, in order: (1) temporal isolation, (2) frame-scoped snapshot, (3) PSRAM protocol arena, (4) hosted SPIRAM SDIO mempool. Details: `docs/esp32-memory-phase-f.md`. Item 2 scopes hub Snapshot/EntityDelta to the template live set. Item 3 puts `fz::json` + entity strings on `fz::PsramAllocator` and drops the retained `template_json_` DOM.

## Why this ends the loop

The previous loop optimized **which** 64 KB crumbs to free. A–E remove TTF locks, put LVGL in PSRAM, and claim DMA at boot. Phase F removes the remaining cage: **full HA catalogs and INTERNAL protocol crumbs after hub hello**. Responsiveness stays on the ≤ 60 ms page-switch budget; the panel holds a frame live set in PSRAM; DMA owners stay claimed once at boot.
