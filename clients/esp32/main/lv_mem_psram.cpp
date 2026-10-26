// LVGL's memory (CONFIG_LV_USE_CUSTOM_MALLOC).
//
// Large pieces (glyph bitmaps, snapshot buffers, long labels) prefer the 32 MB PSRAM.
//
// Pieces ≤1 KB must stay in internal RAM: LVGL's FreeRTOS OSAL keeps recursive mutex storage
// inside structures allocated here (font / tiny_ttf cache locks). FreeRTOS mutexes must not live
// in PSRAM on this chip.
//
// After Wi-Fi + MIPI the shared internal heap is often <50 KB and fragmented (C6 SDIO DMA). A
// dedicated BSS pool for small LVGL allocs keeps those locks off that contested heap.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"

namespace {
constexpr std::uint32_t kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr std::uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr std::size_t kInternalMax = 1024;
// Enough for one hot page's objects + a handful of tiny_ttf cache headers (mutexes).
constexpr std::size_t kSmallPoolBytes = 48 * 1024;
constexpr std::size_t kAlign = 8;

const char* const TAG = "fz_lv_mem";

alignas(kAlign) std::uint8_t g_small_pool[kSmallPoolBytes];

struct FreeNode {
  FreeNode* next;
  std::size_t size;  // payload bytes after the header
};

std::mutex g_pool_mu;
FreeNode* g_free = nullptr;
bool g_pool_ready = false;
std::size_t g_pool_used = 0;
bool g_logged_exhausted = false;

std::size_t align_up(std::size_t n) { return (n + (kAlign - 1)) & ~(kAlign - 1); }

void pool_init() {
  if (g_pool_ready) return;
  auto* node = reinterpret_cast<FreeNode*>(g_small_pool);
  node->next = nullptr;
  node->size = kSmallPoolBytes - sizeof(FreeNode);
  g_free = node;
  g_pool_ready = true;
  ESP_LOGI(TAG, "small LVGL pool %u KB in DRAM (mutex-safe)", static_cast<unsigned>(kSmallPoolBytes / 1024));
}

void* pool_alloc(std::size_t size) {
  std::lock_guard<std::mutex> lock(g_pool_mu);
  pool_init();
  const std::size_t need = align_up(size);
  FreeNode* prev = nullptr;
  for (FreeNode* n = g_free; n != nullptr; prev = n, n = n->next) {
    if (n->size < need) continue;
    const std::size_t remain = n->size - need;
    std::uint8_t* base = reinterpret_cast<std::uint8_t*>(n);
    if (remain >= sizeof(FreeNode) + kAlign) {
      auto* split = reinterpret_cast<FreeNode*>(base + sizeof(FreeNode) + need);
      split->next = n->next;
      split->size = remain - sizeof(FreeNode);
      if (prev) prev->next = split;
      else g_free = split;
      n->size = need;
    } else {
      if (prev) prev->next = n->next;
      else g_free = n->next;
    }
    g_pool_used += n->size;
    return base + sizeof(FreeNode);
  }
  if (!g_logged_exhausted) {
    g_logged_exhausted = true;
    ESP_LOGW(TAG, "small LVGL DRAM pool exhausted (used ~%u KB); label/font alloc may fail",
             static_cast<unsigned>(g_pool_used / 1024));
  }
  return nullptr;
}

bool pool_owns(const void* p) {
  auto* u = static_cast<const std::uint8_t*>(p);
  return u >= g_small_pool + sizeof(FreeNode) && u < g_small_pool + kSmallPoolBytes;
}

void pool_free(void* p) {
  if (p == nullptr) return;
  std::lock_guard<std::mutex> lock(g_pool_mu);
  auto* node = reinterpret_cast<FreeNode*>(static_cast<std::uint8_t*>(p) - sizeof(FreeNode));
  if (g_pool_used >= node->size) g_pool_used -= node->size;
  else g_pool_used = 0;
  node->next = g_free;
  g_free = node;
}

}  // namespace

extern "C" {

void lv_mem_init(void) { pool_init(); }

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
    void* p = pool_alloc(size);
    if (p != nullptr) return p;
    // Last resort: shared internal heap (may be starved by SDIO). Never PSRAM — mutexes.
    return heap_caps_malloc(size, kInternal);
  }
  return heap_caps_malloc_prefer(size, 2, kPsram, kInternal);
}

void* lv_realloc_core(void* p, size_t new_size) {
  if (p == nullptr) return lv_malloc_core(new_size);
  if (new_size == 0) {
    lv_free_core(p);
    return nullptr;
  }
  if (pool_owns(p)) {
    FreeNode* old = reinterpret_cast<FreeNode*>(static_cast<std::uint8_t*>(p) - sizeof(FreeNode));
    const std::size_t old_size = old->size;
    void* n = lv_malloc_core(new_size);
    if (n == nullptr) return nullptr;
    std::memcpy(n, p, old_size < new_size ? old_size : new_size);
    pool_free(p);
    return n;
  }
  if (new_size <= kInternalMax) {
    void* n = lv_malloc_core(new_size);
    if (n == nullptr) return nullptr;
    std::memcpy(n, p, new_size);
    heap_caps_free(p);
    return n;
  }
  return heap_caps_realloc_prefer(p, new_size, 2, kPsram, kInternal);
}

void lv_free_core(void* p) {
  if (p == nullptr) return;
  if (pool_owns(p)) {
    pool_free(p);
    return;
  }
  heap_caps_free(p);
}

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) { LV_UNUSED(mon_p); }

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

}  // extern "C"
