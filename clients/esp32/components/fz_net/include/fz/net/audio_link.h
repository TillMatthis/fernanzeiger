// Second WebSocket to the hub `/audio` path: JSON control (text) + PCM (binary).
#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "esp_err.h"

namespace fz::net {

class AudioLink {
 public:
  struct Heard {
    enum class Kind { Opened, Text, Binary, Closed } kind;
    std::string text;
    std::vector<std::uint8_t> bytes;
  };

  AudioLink();
  ~AudioLink();

  AudioLink(const AudioLink&) = delete;
  AudioLink& operator=(const AudioLink&) = delete;

  esp_err_t dial(const std::string& ws_url);
  void send_text(const std::string& text);
  void send_binary(const void* data, std::size_t len);
  void hang_up();

  std::deque<Heard> take();
  /// Drain staged reply PCM (binary frames are appended here, not into `take()`).
  std::vector<std::uint8_t> take_pcm();
  bool connected() const;
  const std::string& url() const { return url_; }

 private:
  struct Impl;
  Impl* impl_;
  std::string url_;
};

}  // namespace fz::net
