#include "voice_task.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "board_audio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "fz/audio/voice_ctrl.h"
#include "fz/net/audio_link.h"
#include "fz/net/net.h"

namespace fz::voice {
namespace {

const char* const TAG = "fz_voice";

enum class Cmd : std::uint8_t { Listen };

Config g_cfg{};
QueueHandle_t g_cmd = nullptr;
bool g_started = false;

constexpr int kStereoBytesPerMs = 16000 * 2 * 2 / 1000;  // 16 kHz, 2 ch, s16
constexpr int kChunkMs = 100;
constexpr int kChunkStereoBytes = kStereoBytesPerMs * kChunkMs;

bool wait_open(fz::net::AudioLink& link, int timeout_ms) {
  const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
  while (xTaskGetTickCount() < deadline) {
    for (fz::net::AudioLink::Heard& h : link.take()) {
      if (h.kind == fz::net::AudioLink::Heard::Kind::Opened) return true;
      if (h.kind == fz::net::AudioLink::Heard::Kind::Closed) return false;
    }
    if (link.connected()) return true;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return link.connected();
}

void write_mono_pcm(const std::uint8_t* bytes, std::size_t len) {
  if (bytes == nullptr || len < 2) return;
  const std::size_t mono_samples = len / 2;
  std::vector<std::int16_t> stereo(mono_samples * 2);
  fz::audio::mono_to_stereo(reinterpret_cast<const std::int16_t*>(bytes), mono_samples, stereo.data());
  (void)fz::board::audio_write(stereo.data(), stereo.size() * sizeof(std::int16_t));
}

void play_reply(fz::net::AudioLink& link) {
  std::uint32_t rate = 16000;
  bool started = false;
  const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(20000);
  while (xTaskGetTickCount() < deadline) {
    bool saw = false;
    for (fz::net::AudioLink::Heard& h : link.take()) {
      saw = true;
      if (h.kind == fz::net::AudioLink::Heard::Kind::Text) {
        fz::audio::CtrlMessage ctrl;
        if (!fz::audio::parse_ctrl(h.text, &ctrl)) continue;
        if (ctrl.kind == fz::audio::CtrlKind::PlaybackStart) {
          started = true;
          if (ctrl.rate > 0) rate = ctrl.rate;
          ESP_LOGI(TAG, "playback_start rate=%u text=%s", static_cast<unsigned>(rate),
                   ctrl.text.c_str());
          (void)fz::board::audio_set_playback_rate(static_cast<int>(rate));
        } else if (ctrl.kind == fz::audio::CtrlKind::PlaybackDone) {
          link.send_text(fz::audio::make_playback_done());
          (void)fz::board::audio_set_playback_rate(16000);
          return;
        } else if (ctrl.kind == fz::audio::CtrlKind::Error) {
          ESP_LOGW(TAG, "hub audio error: %s", ctrl.text.c_str());
          return;
        }
      } else if (h.kind == fz::net::AudioLink::Heard::Kind::Binary) {
        if (!started) {
          started = true;
          (void)fz::board::audio_set_playback_rate(static_cast<int>(rate));
        }
        write_mono_pcm(h.bytes.data(), h.bytes.size());
      } else if (h.kind == fz::net::AudioLink::Heard::Kind::Closed) {
        ESP_LOGW(TAG, "audio socket closed during playback");
        return;
      }
    }
    if (!saw) vTaskDelay(pdMS_TO_TICKS(20));
  }
  ESP_LOGW(TAG, "playback timed out");
}

void run_listen_turn() {
  auto frame_url = fz::net::hub_url();
  if (!frame_url) {
    ESP_LOGW(TAG, "no hub url yet");
    return;
  }
  auto audio_url = fz::audio::audio_websocket_url(*frame_url, g_cfg.audio_token, g_cfg.frame_id);
  if (!audio_url) {
    ESP_LOGW(TAG, "cannot build /audio url");
    return;
  }
  if (!fz::board::audio_ready()) {
    if (fz::board::audio_init() != ESP_OK) {
      ESP_LOGE(TAG, "codec init failed");
      return;
    }
  }

  fz::net::AudioLink link;
  if (link.dial(*audio_url) != ESP_OK || !wait_open(link, 5000)) {
    ESP_LOGE(TAG, "dial /audio failed");
    return;
  }

  link.send_text(fz::audio::make_start("tap"));
  ESP_LOGI(TAG, "listening %d ms", g_cfg.listen_ms);

  std::vector<std::uint8_t> stereo(kChunkStereoBytes);
  std::vector<std::int16_t> mono(kChunkStereoBytes / 4);
  const int chunks = std::max(1, g_cfg.listen_ms / kChunkMs);
  for (int i = 0; i < chunks; ++i) {
    int n = fz::board::audio_read(stereo.data(), stereo.size());
    if (n <= 0) {
      ESP_LOGW(TAG, "mic read failed at chunk %d", i);
      break;
    }
    const std::size_t stereo_samples = static_cast<std::size_t>(n) / sizeof(std::int16_t);
    fz::audio::stereo_to_mono(reinterpret_cast<const std::int16_t*>(stereo.data()), stereo_samples,
                              mono.data());
    const std::size_t mono_bytes = (stereo_samples / 2) * sizeof(std::int16_t);
    link.send_binary(mono.data(), mono_bytes);
  }

  link.send_text(fz::audio::make_end_of_speech());
  ESP_LOGI(TAG, "end_of_speech sent; waiting for reply");
  play_reply(link);
  link.hang_up();
}

void voice_task(void*) {
  ESP_LOGI(TAG, "voice task up (listen_ms=%d)", g_cfg.listen_ms);
  for (;;) {
    Cmd cmd = Cmd::Listen;
    if (xQueueReceive(g_cmd, &cmd, portMAX_DELAY) != pdTRUE) continue;
    if (cmd == Cmd::Listen) run_listen_turn();
  }
}

}  // namespace

void start(const Config& config) {
  if (config.audio_token.empty()) {
    ESP_LOGI(TAG, "audio token empty; voice off");
    return;
  }
  if (g_started) return;
  g_cfg = config;
  if (g_cfg.listen_ms < 500) g_cfg.listen_ms = 500;
  if (g_cfg.listen_ms > 15000) g_cfg.listen_ms = 15000;
  g_cmd = xQueueCreate(4, sizeof(Cmd));
  if (g_cmd == nullptr) {
    ESP_LOGE(TAG, "cmd queue failed");
    return;
  }
  BaseType_t ok = xTaskCreatePinnedToCore(voice_task, "fz_voice", 8192, nullptr, 5, nullptr, 0);
  if (ok != pdPASS) {
    ESP_LOGE(TAG, "voice task create failed");
    return;
  }
  g_started = true;
  ESP_LOGI(TAG, "voice enabled for frame %s", g_cfg.frame_id.c_str());
}

void request_listen() {
  if (!g_started || g_cmd == nullptr) return;
  Cmd cmd = Cmd::Listen;
  if (xQueueSend(g_cmd, &cmd, 0) != pdTRUE) {
    ESP_LOGW(TAG, "listen already queued");
  }
}

bool enabled() { return g_started; }

}  // namespace fz::voice
