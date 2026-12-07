// Built-in panel sounds: UI ticks and message stingers. Format matches the voice path
// (PCM 16 kHz mono 16-bit). Catalog: design/sounds/sounds.json.
#pragma once

#include <cstddef>
#include <cstdint>

namespace fz::audio {

constexpr int kSampleRate = 16000;
constexpr int kChannels = 1;

enum class SoundId {
  None = 0,
  Tick,
  Listen,
  Soft,
  Chime,
  Alarm,
};

// Higher wins when a new one-shot starts while another is playing.
int priority_of(SoundId id);

// Message presentation.sound / priority defaults from assistant-motion.json.
SoundId parse_sound_name(const char* name);
const char* sound_name(SoundId id);
SoundId sound_for_message_priority(const char* priority);  // info|normal|important|critical

struct Sample {
  SoundId id = SoundId::None;
  const char* name = "";
  const std::int16_t* pcm = nullptr;
  std::size_t frames = 0;
  int priority = 0;
};

// Built-in samples embedded at build time from design/sounds/pcm/*.s16le.
const Sample* builtin_sample(SoundId id);
std::size_t builtin_sample_count();
const Sample* builtin_samples();  // length builtin_sample_count(), None omitted

}  // namespace fz::audio
