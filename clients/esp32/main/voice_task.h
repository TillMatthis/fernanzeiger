// Tap-to-talk: mic → hub `/audio` → speaker. Runs on its own FreeRTOS task.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace fz::voice {

struct Config {
  std::string audio_token;
  std::string frame_id;
  std::string frame_token;  // paired token; sent in-band as the first /audio message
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

// Hub speak announcements: the session feeds speak_start … binary PCM (s16le 16 kHz mono) …
// speak_done from /frame through here; the voice task plays the chunks on the speaker.
// Chunks that arrive while the queue is full are dropped (audible glitch, no crash).
void speak_begin();
void speak_pcm(const std::uint8_t* data, std::size_t len);
void speak_end();
bool speaking();

// Called on the voice task when a speak stream starts/ends (main uses it to duck the
// one-shot sound mixer while an announcement plays).
void set_speak_state_listener(std::function<void(bool speaking)> listener);

bool enabled();

}  // namespace fz::voice
