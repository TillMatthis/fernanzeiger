#include "board_audio.h"

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "fz/net/mem_budget.h"

namespace fz::board {
namespace {

const char* const TAG = "fz_codec";

esp_codec_dev_handle_t speaker = nullptr;
esp_codec_dev_handle_t mic = nullptr;
AudioConfig active{};
bool ready = false;
bool init_attempted = false;

esp_codec_dev_sample_info_t sample_info(int rate, int channels, int bits) {
  esp_codec_dev_sample_info_t info = {};
  info.sample_rate = rate;
  info.channel = channels;
  info.bits_per_sample = bits;
  return info;
}

}  // namespace

esp_err_t audio_init(const AudioConfig& cfg) {
  if (ready) return ESP_OK;
  if (init_attempted) return ESP_ERR_INVALID_STATE;
  init_attempted = true;
  active = cfg;

  // DMA owner B (docs/esp32-memory-architecture.md Phase E). Claim once at boot — never after
  // hub traffic. The Waveshare BSP aborts via ESP_ERROR_CHECK if I2S DMA alloc fails, so refuse
  // before entering BSP when the contiguous DMA block is too small.
  if (!fz::net::mem_allows_audio_init()) {
    const auto s = fz::net::mem_snapshot();
    ESP_LOGE(TAG, "refuse codec init: DMA largest %u (need >=%u); free internal %u KB",
             static_cast<unsigned>(s.dma_largest), static_cast<unsigned>(fz::net::kMinDmaAudioInit),
             static_cast<unsigned>(s.free_internal / 1024));
    return ESP_ERR_NO_MEM;
  }
  fz::net::mem_log("codec-init");

  speaker = bsp_audio_codec_speaker_init();
  if (speaker == nullptr) {
    ESP_LOGE(TAG, "bsp_audio_codec_speaker_init failed");
    return ESP_FAIL;
  }
  mic = bsp_audio_codec_microphone_init();
  if (mic == nullptr) {
    ESP_LOGE(TAG, "bsp_audio_codec_microphone_init failed");
    return ESP_FAIL;
  }

  esp_codec_dev_sample_info_t info = sample_info(cfg.sample_rate, cfg.channels, cfg.bits);
  esp_err_t err = esp_codec_dev_open(speaker, &info);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "speaker open: %s", esp_err_to_name(err));
    return err;
  }
  err = esp_codec_dev_set_out_vol(speaker, cfg.out_volume);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "speaker volume: %s", esp_err_to_name(err));
  }

  err = esp_codec_dev_open(mic, &info);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "mic open: %s", esp_err_to_name(err));
    return err;
  }
  err = esp_codec_dev_set_in_gain(mic, cfg.in_gain_db);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "mic gain: %s", esp_err_to_name(err));
  }

  ready = true;
  fz::net::mem_log("codec-ready");
  ESP_LOGI(TAG, "codec ready %d Hz %d ch", cfg.sample_rate, cfg.channels);
  return ESP_OK;
}

void audio_deinit() {
  if (speaker != nullptr) {
    esp_codec_dev_close(speaker);
    speaker = nullptr;
  }
  if (mic != nullptr) {
    esp_codec_dev_close(mic);
    mic = nullptr;
  }
  ready = false;
  // Keep init_attempted: never re-enter BSP after hub has spent the DMA freelist.
}

bool audio_ready() { return ready; }

int audio_read(void* dest, std::size_t bytes) {
  if (!ready || mic == nullptr || dest == nullptr) return -1;
  esp_err_t err = esp_codec_dev_read(mic, dest, static_cast<int>(bytes));
  return err == ESP_OK ? static_cast<int>(bytes) : -1;
}

int audio_write(const void* src, std::size_t bytes) {
  if (!ready || speaker == nullptr || src == nullptr) return -1;
  esp_err_t err = esp_codec_dev_write(speaker, const_cast<void*>(src), static_cast<int>(bytes));
  return err == ESP_OK ? static_cast<int>(bytes) : -1;
}

esp_err_t audio_set_playback_rate(int sample_rate) {
  // I2S stays at the capture rate for the panel lifetime (Phase E). Hub wire contract is 16 kHz;
  // voice_task falls back to linear resample only if a non-matching rate arrives.
  if (!ready || speaker == nullptr) return ESP_ERR_INVALID_STATE;
  if (sample_rate <= 0) return ESP_ERR_INVALID_ARG;
  if (sample_rate == active.sample_rate) return ESP_OK;
  ESP_LOGW(TAG, "playback stays at %d Hz (hub asked %d; unexpected — fallback resample)",
           active.sample_rate, sample_rate);
  return ESP_OK;
}

int audio_capture_rate() { return active.sample_rate > 0 ? active.sample_rate : 16000; }

}  // namespace fz::board
