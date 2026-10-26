// LVGL's memory (CONFIG_LV_USE_CUSTOM_MALLOC).
//
// Most LVGL traffic goes to the 32 MB PSRAM. The C6 SDIO RX path (esp-hosted) needs contiguous
// DMA-capable *internal* blocks (~4 KB); if every small LVGL object stays in DRAM, free internal
// falls to 0 KB after the panel comes up and `sdio_rx_get_buffer` / mDNS assert.
//
// Tiny pieces stay in internal RAM. LVGL's FreeRTOS OSAL keeps recursive mutex storage inside
// structures allocated here (font / tiny_ttf cache locks). FreeRTOS mutexes must not live in
// PSRAM: taking one asserts in xQueueTakeMutexRecursive (seen on the board while measuring
// calendar text such as "Friseur Till"). 256 B fits those locks; 1024 B was packing too many
// widget/style objects into DRAM. Matches CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL.
#include <cstddef>
#include <cstdint>

#include "esp_heap_caps.h"
#include "lvgl.h"

namespace {
constexpr std::uint32_t kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr std::uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
// Keep OSAL mutexes / cache lock objects in DRAM. Same cutoff as sdkconfig.defaults.
constexpr std::size_t kInternalMax = 256;
}  // namespace

extern "C" {

void lv_mem_init(void) {}

void lv_mem_deinit(void) {}

lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes) {
  LV_UNUSED(mem);
  LV_UNUSED(bytes);
  return nullptr;
}

void lv_mem_remove_pool(lv_mem_pool_t pool) { LV_UNUSED(pool); }

void* lv_malloc_core(size_t size) {
  if (size == 0) return nullptr;
  if (size <= kInternalMax) {
    void* p = heap_caps_malloc(size, kInternal);
    if (p != nullptr) return p;
    return heap_caps_malloc(size, kPsram);
  }
  return heap_caps_malloc_prefer(size, 2, kPsram, kInternal);
}

void* lv_realloc_core(void* p, size_t new_size) {
  if (p == nullptr) return lv_malloc_core(new_size);
  if (new_size == 0) {
    heap_caps_free(p);
    return nullptr;
  }
  if (new_size <= kInternalMax) {
    void* n = heap_caps_realloc(p, new_size, kInternal);
    if (n != nullptr) return n;
    return heap_caps_realloc_prefer(p, new_size, 2, kInternal, kPsram);
  }
  return heap_caps_realloc_prefer(p, new_size, 2, kPsram, kInternal);
}

void lv_free_core(void* p) { heap_caps_free(p); }

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) { LV_UNUSED(mon_p); }

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

}  // extern "C"
