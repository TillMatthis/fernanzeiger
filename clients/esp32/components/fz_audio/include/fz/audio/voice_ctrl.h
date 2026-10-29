// Control messages on the hub `/audio` socket (JSON text). Binary frames are PCM.
// Matches docs/voice-concept.md and hub/crates/server/src/audio.rs.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace fz::audio {

constexpr int kVoiceSampleRate = 16000;

enum class CtrlKind {
  Start,
  EndOfSpeech,
  PlaybackStart,
  PlaybackDone,
  Mode,
  Error,
  Unknown,
};

struct CtrlMessage {
  CtrlKind kind = CtrlKind::Unknown;
  std::string cause;       // start: "tap" | "wake"
  std::string mode;        // mode: "house" | "external"
  std::string text;        // error text, or playback reply text
  std::string transcript;  // playback_start
  std::uint32_t rate = 0;  // playback_start sample rate
};

std::string make_start(std::string_view cause = "tap");
std::string make_end_of_speech();
std::string make_playback_done();

// Parses one control JSON object. False when not an object / missing `t`.
bool parse_ctrl(std::string_view json, CtrlMessage* out);

// Build `ws://host:port/audio?token=…&frame_id=…` from a `/frame` hub URL.
std::optional<std::string> audio_websocket_url(std::string_view frame_ws_url, std::string_view token,
                                               std::string_view frame_id);

// Stereo s16le interleaved → mono (average L/R). `stereo_bytes` must be a multiple of 4.
void stereo_to_mono(const std::int16_t* stereo, std::size_t stereo_samples, std::int16_t* mono_out);

// Mono → stereo by duplicating each sample.
void mono_to_stereo(const std::int16_t* mono, std::size_t mono_samples, std::int16_t* stereo_out);

}  // namespace fz::audio
