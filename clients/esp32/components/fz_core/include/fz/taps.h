// Idle-tile tap reactions and the frame pacing rule. Ported from AssistantTaps.kt and FramePace.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <string>

namespace fz::motion {

struct TapConfig {
  static constexpr std::int64_t kWindowMs = 10000;
  static constexpr int kAnnoyAt = 5;
  static constexpr std::int64_t kAnnoyHoldMs = 4000;
};

struct TapReaction {
  std::optional<std::string> preset;
  std::optional<std::string> sequence;
  bool annoyed = false;
};

// Counts taps in a sliding window. The fifth tap in the window plays an annoyed preset, then
// calm_preset() returns the idle preset.
class AssistantTaps {
 public:
  AssistantTaps(std::int64_t window_ms = TapConfig::kWindowMs, int annoy_at = TapConfig::kAnnoyAt,
                std::int64_t annoy_hold_ms = TapConfig::kAnnoyHoldMs)
      : window_ms_(window_ms), annoy_at_(annoy_at), annoy_hold_ms_(annoy_hold_ms) {}

  std::int64_t hold_until() const { return annoyed_until_; }
  TapReaction on_tap(std::int64_t now, const std::set<std::string>& presets,
                     const std::set<std::string>& sequences);
  // The idle preset once the annoyed hold is over, once.
  std::optional<std::string> calm_preset(std::int64_t now, const std::set<std::string>& presets);

 private:
  std::int64_t window_ms_;
  int annoy_at_;
  std::int64_t annoy_hold_ms_;
  std::deque<std::int64_t> taps_;
  std::int64_t annoyed_until_ = 0;
};

// How long to wait before the next frame: now while animating, else until the next deadline,
// at most ten seconds.
std::int64_t frame_delay_ms(bool animating, std::int64_t now, std::int64_t deadline);

}  // namespace fz::motion
