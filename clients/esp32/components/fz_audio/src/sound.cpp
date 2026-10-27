#include "fz/audio/sound.h"

#include <cstring>

extern "C" {
extern const std::int16_t fz_sound_tick_pcm[];
extern const unsigned fz_sound_tick_frames;
extern const std::int16_t fz_sound_listen_pcm[];
extern const unsigned fz_sound_listen_frames;
extern const std::int16_t fz_sound_soft_pcm[];
extern const unsigned fz_sound_soft_frames;
extern const std::int16_t fz_sound_chime_pcm[];
extern const unsigned fz_sound_chime_frames;
extern const std::int16_t fz_sound_alarm_pcm[];
extern const unsigned fz_sound_alarm_frames;
}

namespace fz::audio {
namespace {

const Sample kSamples[] = {
    {SoundId::Tick, "tick", fz_sound_tick_pcm, fz_sound_tick_frames, 10},
    {SoundId::Listen, "listen", fz_sound_listen_pcm, fz_sound_listen_frames, 20},
    {SoundId::Soft, "soft", fz_sound_soft_pcm, fz_sound_soft_frames, 30},
    {SoundId::Chime, "chime", fz_sound_chime_pcm, fz_sound_chime_frames, 40},
    {SoundId::Alarm, "alarm", fz_sound_alarm_pcm, fz_sound_alarm_frames, 50},
};

constexpr std::size_t kSampleCount = sizeof(kSamples) / sizeof(kSamples[0]);

}  // namespace

int priority_of(SoundId id) {
  if (const Sample* s = builtin_sample(id)) return s->priority;
  return 0;
}

SoundId parse_sound_name(const char* name) {
  if (name == nullptr) return SoundId::None;
  if (std::strcmp(name, "none") == 0) return SoundId::None;
  for (std::size_t i = 0; i < kSampleCount; ++i) {
    if (std::strcmp(name, kSamples[i].name) == 0) return kSamples[i].id;
  }
  return SoundId::None;
}

const char* sound_name(SoundId id) {
  if (id == SoundId::None) return "none";
  if (const Sample* s = builtin_sample(id)) return s->name;
  return "none";
}

SoundId sound_for_message_priority(const char* priority) {
  if (priority == nullptr) return SoundId::None;
  if (std::strcmp(priority, "info") == 0) return SoundId::None;
  if (std::strcmp(priority, "normal") == 0) return SoundId::Soft;
  if (std::strcmp(priority, "important") == 0) return SoundId::Chime;
  if (std::strcmp(priority, "critical") == 0) return SoundId::Alarm;
  return SoundId::None;
}

const Sample* builtin_sample(SoundId id) {
  for (std::size_t i = 0; i < kSampleCount; ++i) {
    if (kSamples[i].id == id) return &kSamples[i];
  }
  return nullptr;
}

std::size_t builtin_sample_count() { return kSampleCount; }

const Sample* builtin_samples() { return kSamples; }

}  // namespace fz::audio
