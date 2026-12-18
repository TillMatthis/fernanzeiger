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
  cue.from_hub = true;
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

std::int64_t AssistantController::hold_ms(const Cue& cue) const {
  std::int64_t ms = 0;
  if (cue.preset) {
    auto it = rig_.doc().presets.find(*cue.preset);
    if (it != rig_.doc().presets.end()) ms = std::max(ms, it->second.return_ms);
  }
  if (cue.sequence) {
    auto it = rig_.doc().sequences.find(*cue.sequence);
    if (it != rig_.doc().sequences.end()) ms = std::max(ms, it->second.return_ms);
  }
  return ms;
}

std::int64_t AssistantController::next_deadline_ms() const {
  std::int64_t next = -1;
  auto soon = [&](std::int64_t at) {
    if (at >= 0 && (next < 0 || at < next)) next = at;
  };
  soon(hold_until_);
  soon(reveal_at_);
  if (asleep_) soon(doze_until_);
  if (shown_ && shown_->surface == "bubble" && shown_->show_ms) soon(shown_->started_at + *shown_->show_ms);
  return next;
}

void AssistantController::apply_cue(const Cue& cue, std::int64_t now) {
  if (!rig_.started()) rig_.start(now);
  // Whatever sets the look now ends the state an earlier cue from the hub had; a cue from the hub may
  // start a new one that ends by itself.
  hold_until_ = -1;
  if (cue.from_hub) {
    if (std::int64_t ms = hold_ms(cue); ms > 0) hold_until_ = now + ms;
  }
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
  // Asleep, everything but a takeover waits as a badge: the eyes stay shut, and an important
  // message only stirs them for a moment.
  const bool sleeping_badge = asleep_ && message.surface != proto::MessageSurface::Takeover;
  ShownMessage next;
  next.id = message.id;
  next.title = message.title;
  next.text = message.text;
  next.priority = message.priority;
  next.surface = sleeping_badge ? "badge" : proto::wire(message.surface);
  next.show_ms = message.show_ms;
  next.unread = message.unread;
  next.started_at = now;
  shown_ = std::move(next);
  Cue cue;
  if (sleeping_badge) {
    if (message.priority == proto::MessagePriority::Important || message.priority == proto::MessagePriority::Critical) {
      cue.preset = "doest";
      apply_cue(cue, now);
      doze_until_ = now + MessageLayout::kNightEyesMs;
    }
    return std::nullopt;
  }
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
  cue.preset = asleep_ ? "schlaeft" : "wach_neutral";  // a takeover that ends at night: back to sleep
  apply_cue(cue, now);
}

void AssistantController::fall_asleep(std::int64_t now) {
  asleep_ = true;
  rig_.night = true;
  doze_until_ = -1;
  Cue cue;
  cue.sequence = "sleep_close";
  apply_cue(cue, now);
}

void AssistantController::on_rest(RestEvent event, std::int64_t now) {
  if (!rig_.started()) rig_.start(now);
  Cue cue;
  switch (event) {
    case RestEvent::None: break;
    case RestEvent::Doze:
      cue.preset = "doest";
      apply_cue(cue, now);
      break;
    case RestEvent::Nap:
      // Day sleep: eyes shut and the pose freezes (napping_), but the tile keeps its day
      // colors — night_bg is only for the real night face, otherwise the dark card on the
      // still-bright page looks wrong.
      napping_ = true;
      doze_until_ = -1;
      cue.sequence = "sleep_close";
      apply_cue(cue, now);
      break;
    case RestEvent::Sleep:
      if (napping_) {  // already asleep: the night rules start, the eyes do not close again
        napping_ = false;
        asleep_ = true;
        rig_.night = true;
        doze_until_ = -1;
      } else {
        fall_asleep(now);
      }
      break;
    case RestEvent::SleepNow:
      napping_ = false;
      asleep_ = true;
      rig_.night = true;
      doze_until_ = -1;
      cue.preset = "schlaeft";
      apply_cue(cue, now);
      break;
    case RestEvent::Rouse:
      cue.preset = "wach_neutral";
      apply_cue(cue, now);
      break;
    case RestEvent::Wake:
      asleep_ = false;
      napping_ = false;
      rig_.night = false;
      doze_until_ = -1;
      cue.sequence = "wake";
      apply_cue(cue, now);
      reveal_at_ = shown_ && shown_->surface == "badge" ? now + MessageLayout::kWakeMs : -1;
      break;
  }
}

bool AssistantController::reveal(std::int64_t now) {
  if (asleep_ || !shown_ || shown_->surface != "badge") return false;
  shown_->surface = "bubble";
  shown_->started_at = now;
  shown_->show_ms = MessageLayout::show_ms(proto::wire(shown_->priority), "bubble");
  Cue cue;
  cue.sequence = "message";
  apply_cue(cue, now);
  return true;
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
  if (reveal_at_ >= 0 && now >= reveal_at_) {
    reveal_at_ = -1;
    reveal(now);
  }
  if (asleep_ && doze_until_ >= 0 && now >= doze_until_) {
    doze_until_ = -1;
    Cue cue;
    cue.preset = "schlaeft";
    apply_cue(cue, now);
  }
  if (hold_until_ >= 0 && now >= hold_until_) {
    hold_until_ = -1;
    // The state of a cue is over: neutral, or the badge's look while a message waits. A bubble or a
    // takeover plays by its own timing and is left alone.
    if (!asleep_ && !napping_ && (!shown_ || shown_->surface == "badge")) {
      Cue cue;
      cue.preset = shown_ ? "hat_nachricht" : "wach_neutral";
      apply_cue(cue, now);
    }
  }
  demote_bubble(now);
  std::set<std::string> presets;
  for (const auto& entry : rig_.doc().presets) presets.insert(entry.first);
  if (auto calm = taps_.calm_preset(now, presets)) {
    Cue cue;
    cue.preset = *calm;
    apply_cue(cue, now);
  }
  // Sleep: play sleep_close (or land on schlaeft), then hold the pose. No breath, no z, no idle.
  const bool resting = asleep_ || napping_;
  const bool busy = doze_until_ >= 0 || rig_.sequence_playing() || !rig_.settled();
  rig_.set_frozen(resting && !busy);
  rig_.step(now);
}

}  // namespace fz::client
