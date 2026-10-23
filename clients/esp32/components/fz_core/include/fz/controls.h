// Optimistic state for the light and switch widgets, and the dimmer slider throttle. Ported from
// TileBoard.kt and SliderThrottle.kt.
//
// A gesture updates the local value immediately and returns the command to send. A later
// `entity_delta` or `snapshot` replaces that value. An error `ack` with the same `request_id` drops
// it. A success `ack` does not: the delta is the confirmation. While a dimmer is dragged, the
// finger wins.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "fz/model.h"
#include "fz/proto.h"

namespace fz::client {

constexpr int kFullBrightness = 255;

// What one light or switch widget shows. Brightness is 0..255.
struct ControlFace {
  std::string entity_id;
  bool on = false;
  int brightness = 0;
  bool dimmer = false;
  bool unavailable = false;
};

class TileBoard {
 public:
  void apply_template(const model::FrameTemplate& tmpl);
  void apply_snapshot(const std::vector<proto::EntityState>& entities);
  void apply_delta(const std::vector<proto::EntityState>& entities);
  // Success keeps the optimistic value. Failure restores the last confirmed one.
  void on_ack(const std::string& request_id, bool ok);
  void drop_pending();

  std::optional<ControlFace> face(const model::WidgetSpec& widget) const;
  // Faces by "page/widget" key.
  std::map<std::string, ControlFace> faces(const model::FrameTemplate* tmpl) const;

  std::optional<proto::Command> toggle(const model::WidgetSpec& widget);
  void begin_drag(const std::string& entity_id);
  void preview(const std::string& entity_id, int brightness);
  void end_drag(const std::string& entity_id);
  std::optional<proto::Command> commit_brightness(const std::string& entity_id, int brightness);

  static int percent(int brightness);
  static int from_percent(int percent);

 private:
  struct Pending {
    std::string request_id;
    bool on = false;
    std::optional<int> brightness;
  };
  struct Slot {
    std::string entity_id;
    bool confirmed_on = false;
    std::optional<int> confirmed_brightness;
    bool unavailable = false;
    bool saw_brightness = false;
    bool marked_dimmer = false;
    std::optional<Pending> pending;
    std::optional<int> drag;

    bool shown_on() const;
    int shown_brightness() const;
  };

  proto::Command remember(Slot& slot, const std::string& entity_id, const std::string& domain, bool on,
                          std::optional<int> brightness, bool include_brightness);
  static const char* domain_of(const std::string& kind);

  std::map<std::string, Slot> slots_;
  std::set<std::string> dragging_;
  int next_id_ = 0;
};

// Sends a dimmer level at most every `interval_ms` while the finger moves, and always once more
// when the finger lifts.
class SliderThrottle {
 public:
  static constexpr std::int64_t kIntervalMs = 150;
  explicit SliderThrottle(std::int64_t interval_ms = kIntervalMs) : interval_ms_(interval_ms) {}

  // The value to send, or nullopt when this sample is inside the interval.
  std::optional<int> on_move(std::int64_t now_ms, int value);
  // The settled value. Sent even when the last move was recent.
  int on_release(std::int64_t now_ms, int value);
  void reset() { have_sent_ = false; }

 private:
  std::int64_t interval_ms_;
  bool have_sent_ = false;
  std::int64_t last_sent_at_ = 0;
};

}  // namespace fz::client
