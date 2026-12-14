#include "voice_task.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "board_audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "fz/audio/voice_ctrl.h"
#include "fz/net/audio_link.h"
#include "fz/net/mem_budget.h"
#include "fz/net/net.h"

namespace fz::voice {
namespace {

const char* const TAG = "fz_voice";

struct Cmd {
  enum class Kind : std::uint8_t { Listen, SpeakBegin, SpeakPcm, SpeakEnd } kind = Kind::Listen;
  std::vector<std::uint8_t> pcm;  // SpeakPcm only
};

// Hub speak announcements stream s16le 16 kHz mono PCM between speak_start and speak_done.
constexpr std::uint32_t kSpeakRate = 16000;

Config g_cfg{};
QueueHandle_t g_cmd = nullptr;
bool g_started = false;
volatile bool g_live_set_ready = false;
// Blocks stacking Listen cmds while capture/playback runs (ghost EmptyTranscript turns).
volatile bool g_turn_busy = false;
volatile bool g_speaking = false;
std::function<void(bool)> g_speak_listener;

constexpr int kStereoBytesPerMs = 16000 * 2 * 2 / 1000;  // 16 kHz, 2 ch, s16
constexpr int kChunkMs = 100;
constexpr int kChunkStereoBytes = kStereoBytesPerMs * kChunkMs;

template <typename T>
T* psram_alloc(std::size_t count) {
  return static_cast<T*>(heap_caps_malloc(count * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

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

std::optional<std::string> wait_hub_url(int timeout_ms) {
  const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
  for (;;) {
    auto url = fz::net::hub_url();
    if (url) return url;
    if (xTaskGetTickCount() >= deadline) return std::nullopt;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// Convert hub mono PCM to codec stereo in one PSRAM buffer, then feed I2S in tight slices
// (no per-slice alloc/convert — that caused underruns between chunks).
void play_mono_buffer(const std::uint8_t* bytes, std::size_t len, std::uint32_t src_rate) {
  if (bytes == nullptr || len < 2) return;
  const int dst_rate = fz::board::audio_capture_rate();
  if (src_rate == 0) src_rate = static_cast<std::uint32_t>(dst_rate);

  const std::size_t src_samples = len / 2;
  const auto* src = reinterpret_cast<const std::int16_t*>(bytes);

  std::int16_t* stereo = nullptr;
  std::size_t stereo_samples = 0;

  if (static_cast<int>(src_rate) == dst_rate) {
    stereo_samples = src_samples * 2;
    stereo = psram_alloc<std::int16_t>(stereo_samples);
    if (stereo == nullptr) return;
    fz::audio::mono_to_stereo(src, src_samples, stereo);
  } else {
    const std::size_t dst_samples =
        static_cast<std::size_t>((static_cast<std::uint64_t>(src_samples) * static_cast<std::uint32_t>(dst_rate)) /
                                 src_rate);
    if (dst_samples == 0) return;
    auto* mono = psram_alloc<std::int16_t>(dst_samples);
    stereo = psram_alloc<std::int16_t>(dst_samples * 2);
    if (mono == nullptr || stereo == nullptr) {
      heap_caps_free(mono);
      heap_caps_free(stereo);
      return;
    }
    const std::uint32_t dst_u = static_cast<std::uint32_t>(dst_rate);
    for (std::size_t i = 0; i < dst_samples; ++i) {
      const std::uint64_t numer = static_cast<std::uint64_t>(i) * src_rate;
      const std::size_t j = static_cast<std::size_t>(numer / dst_u);
      const std::uint32_t frac = static_cast<std::uint32_t>(numer % dst_u);
      const std::size_t j0 = std::min(j, src_samples - 1);
      const std::size_t j1 = std::min(j + 1, src_samples - 1);
      const std::int32_t a = src[j0];
      const std::int32_t b = src[j1];
      const std::int32_t mixed =
          (j0 == j1 || frac == 0)
              ? a
              : (a + ((b - a) * static_cast<std::int32_t>(frac)) / static_cast<std::int32_t>(dst_u));
      mono[i] = static_cast<std::int16_t>(std::max(std::int32_t{-32768}, std::min(std::int32_t{32767}, mixed)));
    }
    fz::audio::mono_to_stereo(mono, dst_samples, stereo);
    heap_caps_free(mono);
    stereo_samples = dst_samples * 2;
  }

  constexpr std::size_t kStereoSliceSamples = 2048;  // 1024 frames
  const auto* p = reinterpret_cast<const std::uint8_t*>(stereo);
  std::size_t bytes_left = stereo_samples * sizeof(std::int16_t);
  std::size_t off = 0;
  while (bytes_left > 0) {
    const std::size_t n = std::min(kStereoSliceSamples * sizeof(std::int16_t), bytes_left);
    (void)fz::board::audio_write(p + off, n);
    off += n;
    bytes_left -= n;
  }
  heap_caps_free(stereo);
}

void play_reply(fz::net::AudioLink& link) {
  // Binary PCM is staged in AudioLink (not the 8-slot control queue). Wait for
  // playback_done, then write continuously — avoids underruns and dropped chunks.
  std::uint32_t rate = static_cast<std::uint32_t>(fz::board::audio_capture_rate());
  const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(20000);
  while (xTaskGetTickCount() < deadline) {
    bool saw = false;
    for (fz::net::AudioLink::Heard& h : link.take()) {
      saw = true;
      if (h.kind == fz::net::AudioLink::Heard::Kind::Text) {
        fz::audio::CtrlMessage ctrl;
        if (!fz::audio::parse_ctrl(h.text, &ctrl)) continue;
        if (ctrl.kind == fz::audio::CtrlKind::PlaybackStart) {
          if (ctrl.rate > 0) rate = ctrl.rate;
          ESP_LOGI(TAG, "playback_start rate=%u text=%s", static_cast<unsigned>(rate),
                   ctrl.text.c_str());
          (void)fz::board::audio_set_playback_rate(static_cast<int>(rate));
        } else if (ctrl.kind == fz::audio::CtrlKind::PlaybackDone) {
          std::vector<std::uint8_t> pcm = link.take_pcm();
          ESP_LOGI(TAG, "playback pcm %u bytes @ %u Hz", static_cast<unsigned>(pcm.size()),
                   static_cast<unsigned>(rate));
          play_mono_buffer(pcm.data(), pcm.size(), rate);
          // Blocking write filled the codec; short DMA tail before ACK/hang_up.
          vTaskDelay(pdMS_TO_TICKS(120));
          link.send_text(fz::audio::make_playback_done());
          return;
        } else if (ctrl.kind == fz::audio::CtrlKind::Error) {
          ESP_LOGW(TAG, "hub audio error: %s", ctrl.text.c_str());
          (void)link.take_pcm();
          return;
        }
      } else if (h.kind == fz::net::AudioLink::Heard::Kind::Closed) {
        ESP_LOGW(TAG, "audio socket closed during playback");
        (void)link.take_pcm();
        return;
      }
    }
    if (!saw) vTaskDelay(pdMS_TO_TICKS(20));
  }
  ESP_LOGW(TAG, "playback timed out");
  (void)link.take_pcm();
}

void run_listen_turn() {
  struct BusyGuard {
    BusyGuard() { g_turn_busy = true; }
    ~BusyGuard() { g_turn_busy = false; }
  } busy;

  // Item 1 (temporal isolation): do not open /audio until Snapshot+Config settled.
  if (!g_live_set_ready) {
    ESP_LOGW(TAG, "hub live set not ready; skip /audio");
    return;
  }
  // Codec is DMA owner B — claimed at boot. Never call audio_init here.
  if (!fz::board::audio_ready()) {
    ESP_LOGE(TAG, "codec not ready (boot claim missing)");
    return;
  }

  auto frame_url = wait_hub_url(8000);
  if (!frame_url) {
    ESP_LOGW(TAG, "no hub url yet");
    return;
  }
  auto audio_url = fz::audio::audio_websocket_url(*frame_url, g_cfg.audio_token, g_cfg.frame_id,
                                                    g_cfg.frame_token);
  if (!audio_url) {
    ESP_LOGW(TAG, "cannot build /audio url");
    return;
  }
  // Wait briefly for DRAM floors after the snapshot dump (still item 1, not item 2).
  {
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
    while (!fz::net::mem_allows_audio_dial() && xTaskGetTickCount() < deadline) {
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
  if (!fz::net::mem_allows_audio_dial()) {
    fz::net::mem_log("listen-refuse");
    ESP_LOGW(TAG, "skip listen: DRAM/DMA below floor after live set");
    return;
  }

  fz::net::AudioLink link;
  if (link.dial(*audio_url) != ESP_OK || !wait_open(link, 5000)) {
    ESP_LOGE(TAG, "dial /audio failed");
    return;
  }

  if (!g_cfg.frame_token.empty()) {
    // Paired hub: authenticate in-band before any control message.
    link.send_text(fz::audio::make_auth(g_cfg.frame_token));
  }
  link.send_text(fz::audio::make_start("tap"));
  ESP_LOGI(TAG, "listening %d ms", g_cfg.listen_ms);

  auto* stereo = psram_alloc<std::uint8_t>(static_cast<std::size_t>(kChunkStereoBytes));
  auto* mono = psram_alloc<std::int16_t>(static_cast<std::size_t>(kChunkStereoBytes / 4));
  if (stereo == nullptr || mono == nullptr) {
    ESP_LOGE(TAG, "PSRAM capture buffers failed");
    heap_caps_free(stereo);
    heap_caps_free(mono);
    link.hang_up();
    return;
  }

  const int chunks = std::max(1, g_cfg.listen_ms / kChunkMs);
  fz::audio::EnergyVad vad;
  bool ended_by_vad = false;
  bool mic_failed = false;
  for (int i = 0; i < chunks; ++i) {
    int n = fz::board::audio_read(stereo, static_cast<std::size_t>(kChunkStereoBytes));
    if (n <= 0) {
      ESP_LOGW(TAG, "mic read failed at chunk %d", i);
      mic_failed = true;
      break;
    }
    // Left I2S slot only — averaging MIC1+MIC2 can dilute speech if one slot is quiet.
    const std::size_t stereo_samples = static_cast<std::size_t>(n) / sizeof(std::int16_t);
    const std::size_t frames = stereo_samples / 2;
    const auto* interleaved = reinterpret_cast<const std::int16_t*>(stereo);
    for (std::size_t f = 0; f < frames; ++f) {
      mono[f] = interleaved[f * 2];
    }
    const std::size_t mono_bytes = frames * sizeof(std::int16_t);
    link.send_binary(mono, mono_bytes);
    if (vad.on_chunk(mono, frames)) {
      ended_by_vad = true;
      ESP_LOGI(TAG, "energy VAD end after %d chunks (~%d ms, speech=%d silence=%d)",
               vad.chunks_seen, vad.chunks_seen * kChunkMs, vad.speech_chunks,
               vad.silence_after_speech);
      break;
    }
  }
  heap_caps_free(stereo);
  heap_caps_free(mono);

  const char* end_reason = "listen timeout";
  if (ended_by_vad) {
    end_reason = "energy VAD end";
  } else if (mic_failed) {
    end_reason = "mic read failed";
  } else {
    ESP_LOGI(TAG, "listen timeout after %d chunks (%d ms, speech=%d)", chunks, g_cfg.listen_ms,
             vad.speech_chunks);
  }

  link.send_text(fz::audio::make_end_of_speech());
  ESP_LOGI(TAG, "end_of_speech sent; reason=%s; waiting for reply", end_reason);
  play_reply(link);
  link.hang_up();
}

void voice_task(void*) {
  ESP_LOGI(TAG, "voice task up (listen_ms=%d)", g_cfg.listen_ms);
  for (;;) {
    Cmd cmd;
    if (xQueueReceive(g_cmd, &cmd, portMAX_DELAY) != pdTRUE) continue;
    if (cmd.kind == Cmd::Kind::Listen) {
      run_listen_turn();
    } else if (cmd.kind == Cmd::Kind::SpeakBegin) {
      g_speaking = true;
      if (g_speak_listener) g_speak_listener(true);
      ESP_LOGI(TAG, "speak begin");
    } else if (cmd.kind == Cmd::Kind::SpeakPcm) {
      if (!g_speaking) continue;
      play_mono_buffer(cmd.pcm.data(), cmd.pcm.size(), kSpeakRate);
    } else if (cmd.kind == Cmd::Kind::SpeakEnd) {
      if (!g_speaking) continue;
      // Blocking writes filled the codec; short DMA tail before releasing the speaker.
      vTaskDelay(pdMS_TO_TICKS(120));
      g_speaking = false;
      if (g_speak_listener) g_speak_listener(false);
      ESP_LOGI(TAG, "speak done");
    }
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
  // 16 slots: a speak announcement is many ~64 ms PCM chunks and must not drop while queued.
  g_cmd = xQueueCreate(16, sizeof(Cmd));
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

void set_live_set_ready(bool ready) {
  if (g_live_set_ready == ready) return;
  g_live_set_ready = ready;
  if (ready) {
    ESP_LOGI(TAG, "hub live set ready; /audio allowed");
  } else {
    ESP_LOGI(TAG, "hub live set cleared; /audio blocked");
  }
}

bool live_set_ready() { return g_live_set_ready; }

void request_listen() {
  if (!g_started || g_cmd == nullptr) return;
  if (!g_live_set_ready) {
    ESP_LOGW(TAG, "tap ignored: wait for hub snapshot+config");
    return;
  }
  if (g_turn_busy) {
    ESP_LOGW(TAG, "tap ignored: voice turn in progress");
    return;
  }
  if (uxQueueMessagesWaiting(g_cmd) > 0) {
    ESP_LOGW(TAG, "tap ignored: listen already queued");
    return;
  }
  Cmd cmd;
  cmd.kind = Cmd::Kind::Listen;
  if (xQueueSend(g_cmd, &cmd, 0) != pdTRUE) {
    ESP_LOGW(TAG, "listen already queued");
  }
}

void speak_begin() {
  if (!g_started || g_cmd == nullptr) return;
  Cmd cmd;
  cmd.kind = Cmd::Kind::SpeakBegin;
  if (xQueueSend(g_cmd, &cmd, pdMS_TO_TICKS(100)) != pdTRUE) {
    ESP_LOGW(TAG, "speak_begin dropped (queue full)");
  }
}

void speak_pcm(const std::uint8_t* data, std::size_t len) {
  if (!g_started || g_cmd == nullptr || data == nullptr || len == 0) return;
  Cmd cmd;
  cmd.kind = Cmd::Kind::SpeakPcm;
  cmd.pcm.assign(data, data + len);
  if (xQueueSend(g_cmd, &cmd, pdMS_TO_TICKS(100)) != pdTRUE) {
    ESP_LOGW(TAG, "speak chunk dropped (%u B, queue full)", static_cast<unsigned>(len));
  }
}

void speak_end() {
  if (!g_started || g_cmd == nullptr) return;
  Cmd cmd;
  cmd.kind = Cmd::Kind::SpeakEnd;
  if (xQueueSend(g_cmd, &cmd, pdMS_TO_TICKS(100)) != pdTRUE) {
    ESP_LOGW(TAG, "speak_end dropped (queue full)");
  }
}

bool speaking() { return g_speaking; }

void set_speak_state_listener(std::function<void(bool)> listener) {
  g_speak_listener = std::move(listener);
}

bool enabled() { return g_started; }

}  // namespace fz::voice
