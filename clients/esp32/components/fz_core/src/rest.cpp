#include "fz/rest.h"

#include <algorithm>

namespace fz::client {

RestSettings RestSettings::from_template(const model::FrameTemplate& t) {
  RestSettings s;
  if (t.idle.doze_s) s.doze_s = std::max(0, *t.idle.doze_s);
  if (t.idle.sleep_s) s.sleep_s = std::max(0, *t.idle.sleep_s);
  if (t.idle.sleep_brightness) s.day_brightness = *t.idle.sleep_brightness;
  s.idle_s = std::max(1, t.idle.timeout_s);
  if (t.night.quiet) {
    s.quiet_from_min = t.night.quiet->from_min;
    s.quiet_to_min = t.night.quiet->to_min;
  }
  if (t.night.brightness) s.brightness = *t.night.brightness;
  if (t.night.wake_brightness) s.wake_brightness = *t.night.wake_brightness;
  return s;
}

void Rest::configure(const RestSettings& settings, proto::NightMode mode) {
  settings_ = settings;
  mode_ = mode;
}

bool Rest::quiet(std::int64_t wall_ms, const time::Zone& zone) const {
  if (mode_ == proto::NightMode::On) return true;
  if (mode_ == proto::NightMode::Off) return false;
  time::Civil c = time::civil_from_ms(wall_ms, zone);
  int minute = c.hour * 60 + c.minute;
  int from = settings_.quiet_from_min, to = settings_.quiet_to_min;
  if (from == to) return false;
  return from < to ? minute >= from && minute < to : minute >= from || minute < to;
}

Rest::Touch Rest::touch(std::int64_t now_ms, std::int64_t wall_ms, const time::Zone& zone) {
  started_ = true;
  last_touch_ms_ = now_ms;
  Touch out;
  bool night = quiet(wall_ms, zone);
  switch (state_) {
    case RestState::Asleep:
    case RestState::DaySleep:
      state_ = night ? RestState::AwakeAtNight : RestState::Awake;
      out.event = RestEvent::Wake;
      out.swallow = true;
      break;
    case RestState::Dozing:
      state_ = night ? RestState::AwakeAtNight : RestState::Awake;
      out.event = RestEvent::Rouse;
      break;
    case RestState::AwakeAtNight:
    case RestState::Awake:
      break;
  }
  return out;
}

RestEvent Rest::activity(std::int64_t now_ms) {
  switch (state_) {
    case RestState::Asleep:
      return RestEvent::None;
    case RestState::Dozing:
      last_touch_ms_ = now_ms;
      state_ = RestState::Awake;
      return RestEvent::Rouse;
    case RestState::DaySleep:
      last_touch_ms_ = now_ms;
      state_ = RestState::Awake;
      return RestEvent::Wake;
    case RestState::Awake:
    case RestState::AwakeAtNight:
      last_touch_ms_ = now_ms;
      return RestEvent::None;
  }
  return RestEvent::None;
}

RestEvent Rest::tick(std::int64_t now_ms, std::int64_t wall_ms, const time::Zone& zone) {
  bool first = !started_;
  if (first) {
    started_ = true;
    last_touch_ms_ = now_ms;
  }
  bool night = quiet(wall_ms, zone);
  std::int64_t since = now_ms - last_touch_ms_;
  if (night) {
    switch (state_) {
      case RestState::Awake:
      case RestState::Dozing:
      case RestState::DaySleep:
        state_ = RestState::Asleep;
        return first ? RestEvent::SleepNow : RestEvent::Sleep;
      case RestState::AwakeAtNight:
        if (since >= static_cast<std::int64_t>(settings_.idle_s) * 1000) {
          state_ = RestState::Asleep;
          return RestEvent::Sleep;
        }
        return RestEvent::None;
      case RestState::Asleep:
        return RestEvent::None;
    }
  }
  switch (state_) {
    case RestState::Asleep:
    case RestState::AwakeAtNight:
      state_ = RestState::Awake;
      last_touch_ms_ = now_ms;
      return RestEvent::Wake;
    case RestState::Awake:
      if (sleep_due(since)) {
        state_ = RestState::DaySleep;
        return RestEvent::Nap;
      }
      if (settings_.doze_s > 0 && since >= static_cast<std::int64_t>(settings_.doze_s) * 1000) {
        state_ = RestState::Dozing;
        return RestEvent::Doze;
      }
      return RestEvent::None;
    case RestState::Dozing:
      if (sleep_due(since)) {
        state_ = RestState::DaySleep;
        return RestEvent::Nap;
      }
      return RestEvent::None;
    case RestState::DaySleep:
      return RestEvent::None;
  }
  return RestEvent::None;
}

bool Rest::sleep_due(std::int64_t since_ms) const {
  return settings_.sleep_s > 0 && since_ms >= static_cast<std::int64_t>(settings_.sleep_s) * 1000;
}

int Rest::backlight_percent() const {
  switch (state_) {
    case RestState::Asleep: return settings_.brightness;
    case RestState::DaySleep: return settings_.day_brightness;
    case RestState::AwakeAtNight: return settings_.wake_brightness;
    default: return 100;
  }
}

std::int64_t Rest::next_deadline_ms() const {
  switch (state_) {
    case RestState::Awake: {
      std::int64_t doze = settings_.doze_s > 0 ? last_touch_ms_ + static_cast<std::int64_t>(settings_.doze_s) * 1000 : -1;
      std::int64_t sleep = settings_.sleep_s > 0 ? last_touch_ms_ + static_cast<std::int64_t>(settings_.sleep_s) * 1000 : -1;
      if (doze < 0) return sleep;
      return sleep < 0 ? doze : std::min(doze, sleep);
    }
    case RestState::Dozing:
      return settings_.sleep_s > 0 ? last_touch_ms_ + static_cast<std::int64_t>(settings_.sleep_s) * 1000 : -1;
    case RestState::AwakeAtNight: return last_touch_ms_ + static_cast<std::int64_t>(settings_.idle_s) * 1000;
    default: return -1;
  }
}

}  // namespace fz::client
