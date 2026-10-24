// When the panel rests: the assistant dozes after a while without a touch by day, and the panel
// sleeps in quiet hours (or when the hub says night). A sleeping panel shows the night face; the
// first touch only wakes it. No drawing and no clock of its own: the caller passes the time.
// design/rest/conformance/rest.json runs against this and against Rest.kt.
#pragma once

#include <cstdint>

#include "fz/model.h"
#include "fz/proto.h"
#include "fz/time.h"

namespace fz::client {

constexpr int kDefaultDozeS = 300;
constexpr int kDefaultQuietFromMin = 22 * 60;
constexpr int kDefaultQuietToMin = 7 * 60;
constexpr int kDefaultSleepBrightness = 10;
constexpr int kDefaultWakeBrightness = 50;

struct RestSettings {
  int doze_s = kDefaultDozeS;                // 0: never doze
  int idle_s = model::kDefaultIdleS;         // how long a touched night panel stays awake
  int quiet_from_min = kDefaultQuietFromMin; // minutes after local midnight
  int quiet_to_min = kDefaultQuietToMin;
  int brightness = kDefaultSleepBrightness;  // backlight percent while asleep
  int wake_brightness = kDefaultWakeBrightness;

  static RestSettings from_template(const model::FrameTemplate& t);
};

enum class RestState {
  Awake,         // by day
  Dozing,        // by day, no touch for doze_s: the assistant dozes, the page stays
  Asleep,        // quiet hours or night_mode on: the night face
  AwakeAtNight,  // touched in quiet hours: the page, dimmed, until idle_s without a touch
};

// What the caller does to the assistant when the state changes.
enum class RestEvent {
  None,
  Doze,      // preset doest
  Sleep,     // night on, sequence sleep_close, then the sleeping preset
  SleepNow,  // the same without the animation: the panel started in quiet hours
  Wake,      // night off, sequence wake, then wach_neutral
  Rouse,     // a touch ended a doze: preset wach_neutral
};

class Rest {
 public:
  struct Touch {
    RestEvent event = RestEvent::None;
    bool swallow = false;  // the touch only woke the panel: no tap, no drag
  };

  void configure(const RestSettings& settings, proto::NightMode mode);
  // A finger went down.
  Touch touch(std::int64_t now_ms, std::int64_t wall_ms, const time::Zone& zone);
  // Something other than a touch happened on the panel (a message on the tile): by day, not dozing.
  void activity(std::int64_t now_ms);
  // Once per tick.
  RestEvent tick(std::int64_t now_ms, std::int64_t wall_ms, const time::Zone& zone);

  RestState state() const { return state_; }
  bool night_face() const { return state_ == RestState::Asleep; }
  // The assistant's eyes are asleep (night rules for messages apply).
  bool asleep() const { return state_ == RestState::Asleep; }
  int backlight_percent() const;
  // The next time tick() could change the state with nobody touching, from `now`: the doze or idle
  // deadline. -1 when only the clock (the quiet window) or a touch can.
  std::int64_t next_deadline_ms() const;

 private:
  bool quiet(std::int64_t wall_ms, const time::Zone& zone) const;

  RestSettings settings_;
  proto::NightMode mode_ = proto::NightMode::Auto;
  RestState state_ = RestState::Awake;
  bool started_ = false;
  std::int64_t last_touch_ms_ = 0;
};

}  // namespace fz::client
