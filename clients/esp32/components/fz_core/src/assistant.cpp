#include "fz/assistant.h"

#include <set>

namespace fz::client {

float MessageLayout::bubble_fraction(std::int64_t elapsed_ms) {
  if (elapsed_ms < kBubbleStartMs) return 0.0f;
  float t = static_cast<float>(elapsed_ms - kBubbleStartMs) / static_cast<float>(kBubbleGrowMs);
  t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
  return kBubbleFrom + (1.0f - kBubbleFrom) * t;
}

float MessageLayout::clock_scale(std::int64_t elapsed_ms) {
  if (elapsed_ms <= 0) return 1.0f;
  if (elapsed_ms >= kClockHideMs) return 0.0f;
  float t = static_cast<float>(elapsed_ms) / static_cast<float>(kClockHideMs);
  return 1.0f - t * t;
}

std::optional<std::int64_t> MessageLayout::show_ms(const std::string& priority, const std::string& surface) {
  if (surface != "bubble") return std::nullopt;
  if (priority == "important") return kImportantShowMs;
  if (priority == "critical") return std::nullopt;
  return kNormalShowMs;
}

Cue Cue::from_proto(const proto::Assistant& assistant) {
  Cue cue;
  cue.preset = assistant.preset;
  cue.sequence = assistant.sequence;
  if (assistant.look) {
    cue.look_x = static_cast<float>(assistant.look->x);
    cue.look_y = static_cast<float>(assistant.look->y);
  }
  if (assistant.clock) {
    switch (*assistant.clock) {
      case proto::ClockMode::Auto: cue.clock = motion::ClockOption::Auto; break;
      case proto::ClockMode::Large: cue.clock = motion::ClockOption::Large; break;
      case proto::ClockMode::Small: cue.clock = motion::ClockOption::Small; break;
      case proto::ClockMode::Hidden: cue.clock = motion::ClockOption::Hidden; break;
    }
  }
  return cue;
}

AssistantController::AssistantController(motion::AssistantMotion document, std::int64_t seed)
    : rig_(std::move(document), seed) {}

void AssistantController::apply_cue(const Cue& cue, std::int64_t now) {
  if (!rig_.started()) rig_.start(now);
  if (cue.preset && rig_.doc().presets.count(*cue.preset)) rig_.apply_preset(*cue.preset, now);
  if (cue.sequence && rig_.doc().sequences.count(*cue.sequence)) rig_.play_sequence(*cue.sequence, now);
  if (cue.look_x && cue.look_y) rig_.look_at(*cue.look_x, *cue.look_y, now);
  if (cue.clock) rig_.set_clock_option(cue.clock, now);
}

void AssistantController::set_template_clock(const std::optional<std::string>& raw, std::int64_t now) {
  if (!rig_.started()) rig_.start(now);
  std::optional<motion::ClockOption> option = raw ? motion::parse_clock_option(*raw) : std::nullopt;
  rig_.set_template_clock(option.value_or(motion::ClockOption::Auto), now);
}

std::optional<proto::MessageShow> AssistantController::show_message(const proto::MessageShow& message,
                                                                    std::int64_t now) {
  if (!rig_.started()) rig_.start(now);
  if (message.coalesced && shown_ && shown_->id == message.id) {
    shown_->title = message.title;
    shown_->text = message.text;
    shown_->unread = message.unread;
    return std::nullopt;
  }
  ShownMessage next;
  next.id = message.id;
  next.title = message.title;
  next.text = message.text;
  next.priority = message.priority;
  next.surface = proto::wire(message.surface);
  next.show_ms = message.show_ms;
  next.unread = message.unread;
  next.started_at = now;
  shown_ = std::move(next);
  Cue cue;
  switch (message.surface) {
    case proto::MessageSurface::Badge:
      cue.preset = (message.eyes && *message.eyes == "doest") ? "doest" : "hat_nachricht";
      apply_cue(cue, now);
      return std::nullopt;
    case proto::MessageSurface::Bubble:
      cue.sequence = "message";
      apply_cue(cue, now);
      return std::nullopt;
    case proto::MessageSurface::Takeover:
      cue.preset = "alarm";
      cue.clock = motion::ClockOption::Hidden;
      apply_cue(cue, now);
      return message;
  }
  return std::nullopt;
}

void AssistantController::clear_message(const std::string& id, std::int64_t now) {
  if (!shown_ || shown_->id != id) return;
  shown_.reset();
  Cue cue;
  cue.preset = "wach_neutral";
  apply_cue(cue, now);
}

std::optional<std::string> AssistantController::on_tap(std::int64_t now) {
  if (shown_ && shown_->surface != "takeover") return shown_->id;
  std::set<std::string> presets;
  std::set<std::string> sequences;
  for (const auto& entry : rig_.doc().presets) presets.insert(entry.first);
  for (const auto& entry : rig_.doc().sequences) sequences.insert(entry.first);
  motion::TapReaction reaction = taps_.on_tap(now, presets, sequences);
  if (reaction.preset || reaction.sequence) {
    Cue cue;
    cue.preset = reaction.preset;
    cue.sequence = reaction.sequence;
    apply_cue(cue, now);
  }
  return std::nullopt;
}

void AssistantController::demote_bubble(std::int64_t now) {
  if (!shown_ || shown_->surface != "bubble" || !shown_->show_ms) return;
  if (now - shown_->started_at < *shown_->show_ms) return;
  shown_->surface = "badge";
  Cue cue;
  cue.preset = "hat_nachricht";
  apply_cue(cue, now);
}

void AssistantController::tick(std::int64_t now) {
  if (!rig_.started()) rig_.start(now);
  demote_bubble(now);
  std::set<std::string> presets;
  for (const auto& entry : rig_.doc().presets) presets.insert(entry.first);
  if (auto calm = taps_.calm_preset(now, presets)) {
    Cue cue;
    cue.preset = *calm;
    apply_cue(cue, now);
  }
  rig_.step(now);
}

}  // namespace fz::client
