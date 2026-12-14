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
// First message on /audio when the hub requires pairing: the frame's paired token.
std::string make_auth(std::string_view token);

// Parses one control JSON object. False when not an object / missing `t`.
bool parse_ctrl(std::string_view json, CtrlMessage* out);

// Build `ws://host:port/audio?token=…&frame_id=…` from a `/frame` hub URL. With a
// paired `frame_token` the query carries no secret (`/audio?frame_id=…`) and the token
// goes in-band as the first message (`make_auth`) once the socket is open.
std::optional<std::string> audio_websocket_url(std::string_view frame_ws_url, std::string_view token,
                                               std::string_view frame_id,
                                               std::string_view frame_token = {});

// Stereo s16le interleaved → mono (average L/R). `stereo_bytes` must be a multiple of 4.
void stereo_to_mono(const std::int16_t* stereo, std::size_t stereo_samples, std::int16_t* mono_out);

// Mono → stereo by duplicating each sample.
void mono_to_stereo(const std::int16_t* mono, std::size_t mono_samples, std::int16_t* stereo_out);

/// Mean absolute sample level (0 … 32767).
std::uint32_t mean_abs_s16(const std::int16_t* samples, std::size_t count);

/// Fixed-window energy VAD: end after speech followed by trailing silence.
///
/// EOS B2: enter/leave hysteresis so mid-phrase dips between leave and enter
/// do not count as silence (avoids cutting „ausschalten“).
struct EnergyVad {
  std::uint32_t speech_enter = 800;  // start / continue counting speech above this
  std::uint32_t speech_leave = 550;  // after speech, only count silence below this
  int min_speech_chunks = 4;        // ~400 ms at 100 ms chunks
  int silence_chunks_end = 9;       // ~900 ms silence after speech (patient mid-phrase pauses)
  int min_chunks_before_end = 8;    // ignore early noise blips (~800 ms)

  int chunks_seen = 0;
  int speech_chunks = 0;
  int silence_after_speech = 0;
  bool heard_speech = false;

  /// Feed one mono chunk. True → send `end_of_speech` now.
  bool on_chunk(const std::int16_t* mono, std::size_t samples);
};

}  // namespace fz::audio
