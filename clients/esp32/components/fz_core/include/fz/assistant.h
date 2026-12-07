// The assistant tile's behaviour, with no drawing: cues from the hub, taps, and the message
// bubble, badge and takeover. It drives a RigRuntime. Ported from the non-drawing parts of
// AssistantView.kt and MessageLayout.kt.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "fz/proto.h"
#include "fz/rest.h"
#include "fz/rig.h"
#include "fz/taps.h"

namespace fz::client {

// Timing from `sequences.message` and `transitions.clock` `small->hidden`. The clock is gone at
// 180 ms. The bubble starts at 300 ms and grows for 420 ms.
struct MessageLayout {
  static constexpr std::int64_t kClockHideMs = 180;
  static constexpr std::int64_t kBubbleStartMs = 300;
  static constexpr std::int64_t kBubbleGrowMs = 420;
  static constexpr float kBubbleFrom = 0.30f;
  static constexpr std::int64_t kExitMs = 220;
  static constexpr std::int64_t kNormalShowMs = 12000;
  static constexpr std::int64_t kImportantShowMs = 30000;
  static constexpr std::int64_t kImportantWaitMs = 4000;
  static constexpr std::int64_t kWakeMs = 1000;        // the `wake` sequence, then a waiting badge is revealed
  static constexpr std::int64_t kNightEyesMs = 3000;  // an important message stirs the sleeper this long

  // 0 until the bubble starts, then 0.30..1.
  static float bubble_fraction(std::int64_t elapsed_ms);
  // Ease-in from 1 to 0 across the hide.
  static float clock_scale(std::int64_t elapsed_ms);
  // How long a bubble stays: nullopt for anything but a bubble, and for critical.
  static std::optional<std::int64_t> show_ms(const std::string& priority, const std::string& surface);
};

// One thing the hub (or the tile itself) asks the eyes to do.
struct Cue {
  // A cue from the hub: its state ends by itself after the preset's or sequence's `returnMs`.
  bool from_hub = false;
  std::optional<std::string> preset;
  std::optional<std::string> sequence;
  std::optional<float> look_x, look_y;
  std::optional<motion::ClockOption> clock;

  static Cue from_proto(const proto::Assistant& assistant);
};

// The message on the tile. One at a time.
struct ShownMessage {
  std::string id;
  std::optional<std::string> title;
  std::string text;
  proto::MessagePriority priority = proto::MessagePriority::Normal;
  std::string surface;  // "badge", "bubble", "takeover"
  std::optional<std::int64_t> show_ms;
  int unread = 0;
  std::int64_t started_at = 0;
};

class AssistantController {
 public:
  explicit AssistantController(motion::AssistantMotion document, std::int64_t seed = 1);

  motion::RigRuntime& rig() { return rig_; }
  const motion::RigRuntime& rig() const { return rig_; }
  const std::optional<ShownMessage>& shown() const { return shown_; }

  // Apply a cue now. Unknown presets and sequences are ignored.
  void apply_cue(const Cue& cue, std::int64_t now);
  // How long the state of `cue` lasts: its preset's or sequence's `returnMs`, the longer of the two;
  // 0 when it lasts until the next cue. Only a cue from the hub is ended this way.
  std::int64_t hold_ms(const Cue& cue) const;
  // The next time tick() does something by itself (a state ending, a badge revealed, a bubble
  // turning into a badge), or -1.
  std::int64_t next_deadline_ms() const;
  // The template's `options.clock` of the tile.
  void set_template_clock(const std::optional<std::string>& raw, std::int64_t now);

  // A message from the hub. Returns it when it is a takeover, so the UI can cover the screen.
  std::optional<proto::MessageShow> show_message(const proto::MessageShow& message, std::int64_t now);
  void clear_message(const std::string& id, std::int64_t now);

  // The panel rests (protocol/README.md, "Rest and night"): the assistant idles (`doest`), naps by
  // day or sleeps at night (night look on, `sleep_close`, eyes to the corner, then a static pose),
  // or wakes (night look off, `wake`). A nap differs from night sleep in one thing: messages still
  // wake it. After the close finishes the rig freezes (no breath, no `z`) so sleep costs no CPU.
  void on_rest(RestEvent event, std::int64_t now);
  // While asleep a message changes the eyes only if it is important (`doest` for kNightEyesMs, then
  // asleep again): no bubble, no other pose.
  bool asleep() const { return asleep_; }
  bool napping() const { return napping_; }
  // True once sleep_close has finished and the pose is held still.
  bool rest_static() const { return rig_.frozen(); }
  // The first touch after sleep, once on_rest(Wake) has run: a badge that came in meanwhile plays
  // again as a bubble. False when there is none, or while still asleep.
  bool reveal(std::int64_t now);

  // A tap on the tile. When a message is up (not a takeover) the tap acknowledges it and the
  // message id is returned; the caller sends `message_ack`. Otherwise the tile reacts to the tap.
  std::optional<std::string> on_tap(std::int64_t now);

  // Once per frame: a bubble that has run out becomes a badge, an annoyed tile calms down, and
  // the rig takes its step.
  void tick(std::int64_t now);

 private:
  void demote_bubble(std::int64_t now);
  void fall_asleep(std::int64_t now);

  motion::RigRuntime rig_;
  bool asleep_ = false;    // night sleep: the night rules for messages
  bool napping_ = false;   // day sleep: the eyes are shut, messages wake it
  std::int64_t hold_until_ = -1;  // a state a cue from the hub set ends then
  std::int64_t reveal_at_ = -1;   // after waking: reveal a waiting badge at this time
  std::int64_t doze_until_ = -1;  // an important message at night: asleep again at this time
  motion::AssistantTaps taps_;
  std::optional<ShownMessage> shown_;
};

}  // namespace fz::client
