// LVGL's memory (CONFIG_LV_USE_CUSTOM_MALLOC): from the PSRAM first, internal RAM only when the PSRAM
// is full. LVGL allocates objects, styles, label texts and font glyphs in small pieces; through the C
// library's malloc they went to the internal RAM (only pieces of CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL
// bytes and more go to the PSRAM), about 50 KB per page, until FreeRTOS could not make a mutex and
// the board reset after three pages. The internal RAM is for stacks, DMA and FreeRTOS.
#include <cstddef>
#include <cstdint>

#include "esp_heap_caps.h"
#include "lvgl.h"

namespace {
constexpr std::uint32_t kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr std::uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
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

void* lv_malloc_core(size_t size) { return heap_caps_malloc_prefer(size, 2, kPsram, kInternal); }

void* lv_realloc_core(void* p, size_t new_size) { return heap_caps_realloc_prefer(p, new_size, 2, kPsram, kInternal); }

void lv_free_core(void* p) { heap_caps_free(p); }

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) { LV_UNUSED(mon_p); }

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

}  // extern "C"
