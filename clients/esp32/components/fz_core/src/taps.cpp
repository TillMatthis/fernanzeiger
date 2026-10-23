#include "fz/taps.h"

#include <algorithm>
#include <climits>
#include <initializer_list>

namespace fz::motion {

namespace {

std::optional<std::string> first_known(std::initializer_list<const char*> names,
                                       const std::set<std::string>& known) {
  for (const char* name : names) {
    if (known.count(name)) return std::string(name);
  }
  return std::nullopt;
}

}  // namespace

TapReaction AssistantTaps::on_tap(std::int64_t now, const std::set<std::string>& presets,
                                  const std::set<std::string>& sequences) {
  if (now < annoyed_until_) return {};
  while (!taps_.empty() && now - taps_.front() > window_ms_) taps_.pop_front();
  taps_.push_back(now);
  if (static_cast<int>(taps_.size()) >= annoy_at_) {
    taps_.clear();
    annoyed_until_ = now + annoy_hold_ms_;
    TapReaction reaction;
    reaction.preset = first_known({"wuetend", "besorgt_warnung", "misstrauisch"}, presets);
    reaction.annoyed = true;
    return reaction;
  }
  TapReaction reaction;
  if (auto sequence = first_known({"bounce_happy"}, sequences)) {
    reaction.sequence = sequence;
    return reaction;
  }
  reaction.preset = first_known({"freut_sich", "ueberrascht", "lacht"}, presets);
  return reaction;
}

std::optional<std::string> AssistantTaps::calm_preset(std::int64_t now,
                                                      const std::set<std::string>& presets) {
  if (annoyed_until_ == 0 || now < annoyed_until_) return std::nullopt;
  annoyed_until_ = 0;
  return first_known({"wach_neutral"}, presets);
}

std::int64_t frame_delay_ms(bool animating, std::int64_t now, std::int64_t deadline) {
  if (animating) return 0;
  if (deadline == INT64_MAX) return 10000;
  return std::min<std::int64_t>(std::max<std::int64_t>(deadline - now, 1), 10000);
}

}  // namespace fz::motion
