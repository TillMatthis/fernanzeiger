# ESP32 memory & rendering architecture

Status: **implemented** (Phases A–D on `cursor/esp32-memory-architecture-0e78`; board flash verification still required). Replaces the DRAM freelist / font-eviction fix loop on `cursor/esp32-dram-pool-harden-0b05` with a principled model.

Related: `docs/esp32-rendering.md` (budgets, native renderer), `docs/esp32-board-7b.md` (hardware), `docs/esp32-bringup.md` (Wi‑Fi before display).

## Problem (one sentence)

After C6 SDIO Wi‑Fi, internal DRAM is reserved for DMA; runtime TrueType + a full retained LVGL tree do not fit in the leftover DRAM, and pool-eviction patches cannot create capacity.

## Non-goals

- Dropping rooms, widget kinds, or design-token look from a metre away.
- Growing the LVGL DRAM freelist (128 KB already starved SDIO on-device).
- Another soft-fail / drip / evict-fonts treadmill.

## Goals

| Goal | Measure |
| --- | --- |
| Wi‑Fi + UI coexist | DMA largest ≥ 4 KB steady; no `sdio_rx_get_buffer` |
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
│  • Icon rasters, hub JSON                                   │
└─────────────────────────────────────────────────────────────┘
┌─────────────────────────────────────────────────────────────┐
│ Internal DRAM (scarce)                                      │
│  • C6 SDIO DMA (+ SPIRAM malloc reserve)                    │
│  • FreeRTOS / stacks that must stay internal                │
│  • No runtime TTF lock tables                               │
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

## Success criteria (board)

Flash tip after Phase B at minimum:

- `App version` matches tip; boot: Wi‑Fi then panel.
- Home: clock + RÄUME + room tiles visible; no blank rail.
- Tab × all pages: complete content within a few hundred ms; no WDT.
- Dimmer: sheet with slider (not “pool thin; toggle instead”).
- Alles: cards visible; pool/DMA stats stable over minutes.
- Log: no tiny_ttf; no freelist “exhausted”; DMA largest stays kilobytes-scale.

## Why this ends the loop

The previous loop optimized **which** 64 KB crumbs to free. This plan removes the two loads that made 64 KB necessary as a cage: **runtime TTF locks** and **fighting Wi‑Fi for DRAM for the LVGL heap**. Responsiveness stays on the existing ≤ 60 ms page-switch budget; capacity comes from PSRAM and flash, which is how this class of P4 panel apps is meant to run.
