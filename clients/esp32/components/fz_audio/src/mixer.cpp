#include "fz/audio/mixer.h"

#include <algorithm>
#include <cstring>

namespace fz::audio {

void Mixer::set_volume(int percent) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  volume_ = percent;
}

void Mixer::set_quiet_hours(bool on) { quiet_hours_ = on; }

bool Mixer::allowed_(SoundId id) const {
  if (id == SoundId::None) return false;
  if (!quiet_hours_) return true;
  return id == SoundId::Alarm;
}

bool Mixer::play(SoundId id) {
  if (!allowed_(id)) return false;
  const Sample* sample = builtin_sample(id);
  if (sample == nullptr || sample->pcm == nullptr || sample->frames == 0) return false;
  if (active_ != nullptr && sample->priority < active_->priority) return false;
  active_ = sample;
  cursor_ = 0;
  return true;
}

void Mixer::stop() {
  active_ = nullptr;
  cursor_ = 0;
}

std::size_t Mixer::render(std::int16_t* out, std::size_t frames) {
  if (out == nullptr || frames == 0) return 0;
  std::memset(out, 0, frames * sizeof(std::int16_t));
  if (active_ == nullptr) return 0;

  const std::size_t remain = active_->frames - cursor_;
  const std::size_t n = std::min(frames, remain);
  const int vol = volume_;
  for (std::size_t i = 0; i < n; ++i) {
    const std::int32_t s = static_cast<std::int32_t>(active_->pcm[cursor_ + i]);
    std::int32_t v = (s * vol) / 100;
    if (v > 32767) v = 32767;
    if (v < -32767) v = -32767;
    out[i] = static_cast<std::int16_t>(v);
  }
  cursor_ += n;
  if (cursor_ >= active_->frames) {
    active_ = nullptr;
    cursor_ = 0;
  }
  return n;
}

}  // namespace fz::audio
