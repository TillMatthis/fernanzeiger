// Internal DRAM / DMA budget for the P4 panel (docs/esp32-memory-architecture.md Phase E).
// Scarce axes: free INTERNAL bytes, and largest contiguous INTERNAL|DMA block.
#pragma once

#include <cstddef>

#include "esp_err.h"

namespace fz::net {

struct MemSnapshot {
  std::size_t free_internal = 0;
  std::size_t dma_largest = 0;
  std::size_t free_psram = 0;
};

MemSnapshot mem_snapshot();

// Log `fz_mem: <stage> | free internal N KB (DMA largest M), PSRAM P KB`.
void mem_log(const char* stage);

// Floors — keep in sync with docs/esp32-memory-architecture.md Phase E.
constexpr std::size_t kMinDmaAudioInit = 16 * 1024;     // before claiming I2S
constexpr std::size_t kMinDmaSteady = 4 * 1024;         // SDIO must keep working
constexpr std::size_t kMinFreeInternalSteady = 24 * 1024;
constexpr std::size_t kMinFreeInternalMdns = 64 * 1024;
constexpr std::size_t kMinDmaMdns = 8 * 1024;

bool mem_allows_audio_init();
bool mem_allows_hub_dial();
bool mem_allows_audio_dial();
bool mem_allows_mdns();

// True when free internal and DMA largest are at/above the steady floors.
bool mem_steady_ok();

}  // namespace fz::net
