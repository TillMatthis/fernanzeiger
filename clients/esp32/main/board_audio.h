// ES8311 speaker + ES7210 mics via the Waveshare BSP (bsp_audio_codec_*).
// DMA owner B in docs/esp32-memory-architecture.md Phase E: claim once at boot (after C6 SDIO,
// before display / hub). Never init from a tap or after hub traffic.
#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

namespace fz::board {

struct AudioConfig {
  int sample_rate = 16000;
  int channels = 2;  // BSP example uses stereo I2S
  int bits = 16;
  int out_volume = 70;   // 0–100
  float in_gain_db = 36; // mic gain (raised for Speech-to-Phrase on quiet rooms)
};

esp_err_t audio_init(const AudioConfig& cfg = {});
void audio_deinit();

bool audio_ready();

// Read interleaved s16le frames (channels * samples). Returns bytes read or negative on error.
int audio_read(void* dest, std::size_t bytes);
int audio_write(const void* src, std::size_t bytes);

// No-op for rate changes after init (keeps capture rate). Voice path resamples in software.
esp_err_t audio_set_playback_rate(int sample_rate);

int audio_capture_rate();

}  // namespace fz::board
