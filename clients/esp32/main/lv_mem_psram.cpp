// LVGL's memory (CONFIG_LV_USE_CUSTOM_MALLOC).
//
// docs/esp32-memory-architecture.md: with runtime TTF gone, the LVGL heap lives in PSRAM.
// Internal DRAM stays for C6 SDIO + I2S DMA (Phase E) and FreeRTOS — see
// docs/esp32-memory-architecture.md.
//
// Optional last-resort DRAM freelist: compile with -DFZ_LV_DRAM_POOL=1 only for A/B. Default off.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"

#if defined(FZ_LV_DRAM_POOL) && FZ_LV_DRAM_POOL
#include <mutex>
#endif

namespace {
constexpr std::uint32_t kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr std::uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
const char* const TAG = "fz_lv_mem";

#if defined(FZ_LV_DRAM_POOL) && FZ_LV_DRAM_POOL
// Last-resort path if a remaining OSAL lock still requires DRAM (measure before enabling).
constexpr std::size_t kInternalMax = 1024;
constexpr std::size_t kSmallPoolBytes = 16 * 1024;
constexpr std::size_t kAlign = 8;

alignas(kAlign) std::uint8_t g_small_pool[kSmallPoolBytes];

struct FreeNode {
  FreeNode* next;
  std::size_t size;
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
  ESP_LOGI(TAG, "optional LVGL DRAM pool %u KB (FZ_LV_DRAM_POOL)", static_cast<unsigned>(kSmallPoolBytes / 1024));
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
    ESP_LOGW(TAG, "optional LVGL DRAM pool exhausted (used ~%u KB)", static_cast<unsigned>(g_pool_used / 1024));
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
#endif

}  // namespace

extern "C" {

void lv_mem_init(void) {
#if defined(FZ_LV_DRAM_POOL) && FZ_LV_DRAM_POOL
  pool_init();
#else
  ESP_LOGI(TAG, "LVGL heap → PSRAM (bitmap fonts; no DRAM freelist)");
#endif
}

void lv_mem_deinit(void) {}

lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes) {
  LV_UNUSED(mem);
  LV_UNUSED(bytes);
  return nullptr;
}

void lv_mem_remove_pool(lv_mem_pool_t pool) { LV_UNUSED(pool); }

void* lv_malloc_core(size_t size) {
  if (size == 0) return nullptr;
#if defined(FZ_LV_DRAM_POOL) && FZ_LV_DRAM_POOL
  if (size <= kInternalMax) {
    void* p = pool_alloc(size);
    if (p != nullptr) return p;
    return heap_caps_malloc(size, kInternal);
  }
#endif
  // Prefer PSRAM; fall back to internal only if PSRAM is exhausted.
  void* p = heap_caps_malloc(size, kPsram);
  if (p != nullptr) return p;
  return heap_caps_malloc(size, kInternal);
}

void* lv_realloc_core(void* p, size_t new_size) {
  if (p == nullptr) return lv_malloc_core(new_size);
  if (new_size == 0) {
    lv_free_core(p);
    return nullptr;
  }
#if defined(FZ_LV_DRAM_POOL) && FZ_LV_DRAM_POOL
  if (pool_owns(p)) {
    FreeNode* old = reinterpret_cast<FreeNode*>(static_cast<std::uint8_t*>(p) - sizeof(FreeNode));
    const std::size_t old_size = old->size;
    void* n = lv_malloc_core(new_size);
    if (n == nullptr) return nullptr;
    std::memcpy(n, p, old_size < new_size ? old_size : new_size);
    pool_free(p);
    return n;
  }
#endif
  void* n = heap_caps_realloc(p, new_size, kPsram);
  if (n != nullptr) return n;
  n = lv_malloc_core(new_size);
  if (n == nullptr) return nullptr;
  const std::size_t old_size = heap_caps_get_allocated_size(p);
  std::memcpy(n, p, old_size < new_size ? old_size : new_size);
  heap_caps_free(p);
  return n;
}

void lv_free_core(void* p) {
  if (p == nullptr) return;
#if defined(FZ_LV_DRAM_POOL) && FZ_LV_DRAM_POOL
  if (pool_owns(p)) {
    pool_free(p);
    return;
  }
#endif
  heap_caps_free(p);
}

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) { LV_UNUSED(mon_p); }

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

}  // extern "C"
