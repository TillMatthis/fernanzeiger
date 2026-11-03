// Tap-to-talk: mic → hub `/audio` → speaker. Runs on its own FreeRTOS task.
#pragma once

#include <cstdint>
#include <string>

namespace fz::voice {

struct Config {
  std::string audio_token;
  std::string frame_id;
  int listen_ms = 8000;  // max window; EnergyVad may end earlier
};

// Starts the voice worker (idempotent). No-op when token is empty.
void start(const Config& config);

// Main/UI: true after first hub Snapshot+Config this session (temporal isolation).
void set_live_set_ready(bool ready);
bool live_set_ready();

// UI thread: request one house-command turn (tap on the assistant).
// No-op until live_set_ready() and DRAM floors allow /audio.
void request_listen();

bool enabled();

}  // namespace fz::voice
