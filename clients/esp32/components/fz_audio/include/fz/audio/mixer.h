// One-shot mixer for UI and alert samples. Pull model: the board (or a host sink) calls
// render() to fill PCM. A higher-priority sound preempts a lower one; quiet hours mute
// everything except Alarm. Streamed TTS joins later on the same speaker path.
#pragma once

#include <cstddef>
#include <cstdint>

#include "fz/audio/sound.h"

namespace fz::audio {

class Mixer {
 public:
  void set_volume(int percent);  // 0..100, default 80
  int volume() const { return volume_; }

  void set_quiet_hours(bool on);
  bool quiet_hours() const { return quiet_hours_; }

  // Start a built-in sample. Returns false when the id is None, unknown, muted by quiet
  // hours, or dropped because a higher-priority sound is already playing.
  bool play(SoundId id);
  void stop();

  bool busy() const { return active_ != nullptr; }
  SoundId current() const { return active_ ? active_->id : SoundId::None; }

  // Write up to `frames` samples into `out` (mono s16). Pads with silence when idle.
  // Returns how many non-silent frames were written from the active sample (0 when idle).
  std::size_t render(std::int16_t* out, std::size_t frames);

 private:
  bool allowed_(SoundId id) const;

  int volume_ = 80;
  bool quiet_hours_ = false;
  const Sample* active_ = nullptr;
  std::size_t cursor_ = 0;
};

}  // namespace fz::audio
