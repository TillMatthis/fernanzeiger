#include "fz/net/mem_budget.h"

#include "esp_heap_caps.h"
#include "esp_log.h"

namespace fz::net {
namespace {

const char* const TAG = "fz_mem";

}  // namespace

MemSnapshot mem_snapshot() {
  MemSnapshot s;
  s.free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  s.dma_largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  s.free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  return s;
}

void mem_log(const char* stage) {
  const MemSnapshot s = mem_snapshot();
  ESP_LOGI(TAG, "%s | free internal %u KB (DMA largest %u), PSRAM %u KB", stage != nullptr ? stage : "?",
           static_cast<unsigned>(s.free_internal / 1024), static_cast<unsigned>(s.dma_largest),
           static_cast<unsigned>(s.free_psram / 1024));
}

bool mem_allows_audio_init() {
  return mem_snapshot().dma_largest >= kMinDmaAudioInit;
}

bool mem_allows_hub_dial() {
  const MemSnapshot s = mem_snapshot();
  return s.free_internal >= kMinFreeInternalSteady && s.dma_largest >= kMinDmaSteady;
}

bool mem_allows_audio_dial() {
  return mem_allows_hub_dial();
}

bool mem_allows_mdns() {
  const MemSnapshot s = mem_snapshot();
  return s.free_internal >= kMinFreeInternalMdns && s.dma_largest >= kMinDmaMdns;
}

bool mem_steady_ok() {
  return mem_allows_hub_dial();
}

}  // namespace fz::net
