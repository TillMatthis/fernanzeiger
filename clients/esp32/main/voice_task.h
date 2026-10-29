// Tap-to-talk: mic → hub `/audio` → speaker. Runs on its own FreeRTOS task.
#pragma once

#include <cstdint>
#include <string>

namespace fz::voice {

struct Config {
  std::string audio_token;
  std::string frame_id;
  int listen_ms = 4000;  // fixed window until ESP-SR VAD
};

// Starts the voice worker (idempotent). No-op when token is empty.
void start(const Config& config);

// UI thread: request one house-command turn (tap on the assistant).
void request_listen();

bool enabled();

}  // namespace fz::voice
