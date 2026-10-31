#include "fz/net/audio_link.h"

#include <cstring>

#include "esp_log.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "fz/hub_address.h"
#include "fz/net/mem_budget.h"
#include "fz/net/psram_string.h"

namespace fz::net {
namespace {

const char* const TAG = "fz_audio_ws";
constexpr std::size_t kMaxHeard = 8;
constexpr std::size_t kMaxPcmBytes = 512 * 1024;  // ~16 s @ 16 kHz mono s16
constexpr int kWsBufferBytes = 4 * 1024;

}  // namespace

struct AudioLink::Impl {
  esp_websocket_client_handle_t client = nullptr;
  std::mutex mutex;
  std::deque<Heard> heard;
  PsramAssemble assemble;
  PsramAssemble pcm_inbox;
  std::uint32_t assemble_expected = 0;
  bool assemble_binary = false;
  bool open = false;

  bool append_pcm(const char* bytes, std::size_t n) {
    if (bytes == nullptr || n == 0) return true;
    if (pcm_inbox.size() + n > kMaxPcmBytes) {
      ESP_LOGW(TAG, "PCM inbox full (%u B); drop %u B", static_cast<unsigned>(pcm_inbox.size()),
               static_cast<unsigned>(n));
      return false;
    }
    if (!pcm_inbox.append(bytes, n)) {
      ESP_LOGE(TAG, "PCM inbox append failed");
      return false;
    }
    return true;
  }

  void push_control(Heard h) {
    std::lock_guard<std::mutex> lock(mutex);
    // Never drop Closed — voice_task must see socket death.
    while (heard.size() >= kMaxHeard) {
      if (heard.front().kind == Heard::Kind::Closed) break;
      heard.pop_front();
    }
    if (heard.size() >= kMaxHeard) {
      ESP_LOGW(TAG, "control queue full; drop incoming %d", static_cast<int>(h.kind));
      return;
    }
    heard.push_back(std::move(h));
  }
};

AudioLink::AudioLink() : impl_(new Impl) {}

AudioLink::~AudioLink() {
  hang_up();
  delete impl_;
  impl_ = nullptr;
}

esp_err_t AudioLink::dial(const std::string& ws_url) {
  hang_up();
  if (!mem_allows_audio_dial()) {
    mem_log("audio-dial-refuse");
    ESP_LOGW(TAG, "refuse /audio dial: DRAM/DMA below Phase E floor");
    return ESP_ERR_NO_MEM;
  }
  fz::hub::ParsedUrl parsed;
  if (!fz::hub::parse_ws_url(ws_url, &parsed)) {
    ESP_LOGE(TAG, "bad audio url: %s", ws_url.c_str());
    return ESP_ERR_INVALID_ARG;
  }
  url_ = ws_url;

  esp_websocket_client_config_t cfg = {};
  cfg.uri = url_.c_str();
  cfg.buffer_size = kWsBufferBytes;
  cfg.task_stack = 6 * 1024;
  cfg.reconnect_timeout_ms = 10000;
  cfg.network_timeout_ms = 10000;
  cfg.disable_auto_reconnect = true;

  impl_->client = esp_websocket_client_init(&cfg);
  if (impl_->client == nullptr) return ESP_ERR_NO_MEM;

  auto handler = [](void* arg, esp_event_base_t, std::int32_t event_id, void* event_data) {
    auto* self = static_cast<AudioLink*>(arg);
    auto* data = static_cast<esp_websocket_event_data_t*>(event_data);
    switch (event_id) {
      case WEBSOCKET_EVENT_CONNECTED:
        self->impl_->open = true;
        self->impl_->push_control({Heard::Kind::Opened, {}, {}});
        ESP_LOGI(TAG, "connected to %s", self->url_.c_str());
        break;
      case WEBSOCKET_EVENT_DATA: {
        const bool is_text = data->op_code == 0x1;
        const bool is_bin = data->op_code == 0x2;
        if (!is_text && !is_bin) break;
        if (data->payload_offset == 0) {
          self->impl_->assemble.clear();
          self->impl_->assemble_expected = static_cast<std::uint32_t>(data->payload_len);
          self->impl_->assemble_binary = is_bin;
          if (!self->impl_->assemble.reserve(self->impl_->assemble_expected)) {
            ESP_LOGE(TAG, "PSRAM assemble reserve failed (%u B)", self->impl_->assemble_expected);
            self->impl_->assemble_expected = 0;
            break;
          }
        }
        if (self->impl_->assemble_expected == 0 && data->payload_offset > 0) break;
        if (!self->impl_->assemble.append(static_cast<const char*>(data->data_ptr),
                                          static_cast<std::size_t>(data->data_len))) {
          ESP_LOGE(TAG, "PSRAM assemble append failed");
          self->impl_->assemble.clear();
          self->impl_->assemble_expected = 0;
          break;
        }
        if (data->payload_offset + data->data_len < data->payload_len) break;
        if (self->impl_->assemble_binary) {
          std::lock_guard<std::mutex> lock(self->impl_->mutex);
          const std::size_t n = self->impl_->assemble.size();
          (void)self->impl_->append_pcm(self->impl_->assemble.data(), n);
          self->impl_->assemble.clear();
          ESP_LOGD(TAG, "PCM inbox now %u B", static_cast<unsigned>(self->impl_->pcm_inbox.size()));
        } else {
          self->impl_->push_control(
              {Heard::Kind::Text, self->impl_->assemble.take_string(), {}});
        }
        self->impl_->assemble_expected = 0;
        break;
      }
      case WEBSOCKET_EVENT_DISCONNECTED:
      case WEBSOCKET_EVENT_ERROR:
        if (self->impl_->open) {
          self->impl_->open = false;
          self->impl_->push_control({Heard::Kind::Closed, {}, {}});
          ESP_LOGW(TAG, "audio socket closed (event %d)", static_cast<int>(event_id));
        } else if (event_id == WEBSOCKET_EVENT_ERROR) {
          self->impl_->push_control({Heard::Kind::Closed, {}, {}});
          ESP_LOGW(TAG, "audio socket error before open");
        }
        break;
      default:
        break;
    }
  };

  esp_websocket_register_events(impl_->client, WEBSOCKET_EVENT_ANY, handler, this);
  esp_err_t err = esp_websocket_client_start(impl_->client);
  if (err != ESP_OK) {
    esp_websocket_client_destroy(impl_->client);
    impl_->client = nullptr;
  }
  return err;
}

void AudioLink::send_text(const std::string& text) {
  if (impl_->client == nullptr || !esp_websocket_client_is_connected(impl_->client)) return;
  esp_websocket_client_send_text(impl_->client, text.c_str(), static_cast<int>(text.size()),
                                 pdMS_TO_TICKS(2000));
}

void AudioLink::send_binary(const void* data, std::size_t len) {
  if (impl_->client == nullptr || !esp_websocket_client_is_connected(impl_->client)) return;
  if (data == nullptr || len == 0) return;
  esp_websocket_client_send_bin(impl_->client, static_cast<const char*>(data), static_cast<int>(len),
                                pdMS_TO_TICKS(2000));
}

void AudioLink::hang_up() {
  // Mark closed first so DISCONNECTED/ERROR after a normal hang-up does not
  // look like a mid-playback failure (IDF still prints transport E lines).
  impl_->open = false;
  if (impl_->client != nullptr) {
    const esp_log_level_t prev_ws = esp_log_level_get("websocket_client");
    const esp_log_level_t prev_tr = esp_log_level_get("transport_ws");
    // NONE: IDF prints TCP_CLOSED_FIN at ERROR; WARN would still show red E lines.
    esp_log_level_set("websocket_client", ESP_LOG_NONE);
    esp_log_level_set("transport_ws", ESP_LOG_NONE);
    if (esp_websocket_client_is_connected(impl_->client)) {
      esp_websocket_client_close(impl_->client, pdMS_TO_TICKS(1000));
    }
    esp_websocket_client_destroy(impl_->client);
    impl_->client = nullptr;
    esp_log_level_set("websocket_client", prev_ws);
    esp_log_level_set("transport_ws", prev_tr);
  }
  impl_->assemble.clear();
  impl_->assemble_expected = 0;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->pcm_inbox.clear();
    impl_->heard.clear();
  }
}

std::deque<AudioLink::Heard> AudioLink::take() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  std::deque<Heard> out;
  out.swap(impl_->heard);
  return out;
}

std::vector<std::uint8_t> AudioLink::take_pcm() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->pcm_inbox.take_bytes();
}

bool AudioLink::connected() const { return impl_ != nullptr && impl_->open; }

}  // namespace fz::net
