// The assistant rig simulation, with no drawing: springs, tweens, shape swaps, the habitat clock,
// idle (blink, saccade, wander) and sequences. `step()` takes a millisecond clock. The first call
// only arms the idle timers. Ported from RigRuntime.kt and HabitatClock.kt; the shared proof is
// `design/motion/conformance/`.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fz/motion_doc.h"
#include "fz/motion_primitives.h"

namespace fz::motion {

// Template and runtime clock choice. `Auto` follows the preset `clockMode`; the others force a scale.
enum class ClockOption { Auto, Large, Small, Hidden };

// "auto", "large", "small", "hidden" (any case, trimmed), else nullopt.
std::optional<ClockOption> parse_clock_option(std::string_view raw);

// A pair move released now or after the clock has started to scale.
struct ClockCommand {
  float x, y, scale;
  TransitionSpec transition;
};

// The habitat clock scales at a fixed bottom-left anchor. small -> hidden finishes in 180 ms,
// before a message bubble starts.
class HabitatClock {
 public:
  explicit HabitatClock(const AssistantMotion& doc);

  const FloatChannel& scale() const { return scale_; }
  const FloatChannel& opacity() const { return opacity_; }
  const std::string& layout_name() const { return layout_name_; }
  bool locks_pair() const { return locks_pair_; }

  std::string resolve(const std::optional<std::string>& preset_mode, const std::string& tile) const;
  // x0, x1, y0, y1 of the wander box, or nullopt when the layout has none.
  std::optional<std::array<float, 4>> wander_box() const;

  std::vector<ClockCommand> set_template(ClockOption option, const std::optional<std::string>& preset_mode,
                                         const std::string& tile, std::int64_t now);
  std::vector<ClockCommand> set_override(std::optional<ClockOption> option,
                                         const std::optional<std::string>& preset_mode,
                                         const std::string& tile, std::int64_t now);
  std::vector<ClockCommand> follow_preset(const std::optional<std::string>& preset_mode,
                                          const std::string& tile, std::int64_t now);
  std::vector<ClockCommand> apply_named(const std::optional<std::string>& mode, const std::string& tile,
                                        std::int64_t now);
  // Commands whose delay has passed.
  std::vector<ClockCommand> pump(std::int64_t now);

  void sync(std::int64_t now);
  void integrate(float dt);
  void snap();
  bool settled() const;
  std::int64_t next_deadline(std::int64_t now) const;

 private:
  struct Waiting {
    std::int64_t at;
    ClockCommand command;
  };

  std::vector<ClockCommand> retarget(const std::string& name, std::int64_t now);
  ClockCommand pair_command(const HabitatLayout& layout) const;
  void place(const HabitatLayout& layout, const std::string& name);
  ClockMove pick(const std::string& from, const std::string& to) const;

  const AssistantMotion* doc_;
  FloatChannel scale_;
  FloatChannel opacity_;
  std::string layout_name_ = "small";
  bool locks_pair_ = false;
  ClockOption template_ = ClockOption::Auto;
  std::optional<ClockOption> override_;
  bool placed_ = false;
  std::vector<Waiting> waiting_;
};

class EyePose {
 public:
  explicit EyePose(const EyeSpec& spec);

  FloatChannel w, h, radius, rotation, offset_x, offset_y, fill, fill_cut, outline, squash_x,
      squash_y;
  std::string fill_from;
  std::string color;
  ShapeSwap swap;

  FloatChannel* channel(std::string_view name);
  void retarget(std::string_view name, float value, const std::string* preset, std::int64_t now,
                const AssistantMotion& doc);
  void apply_full(const EyeSpec& base, const EyeOverride& over, const std::string* preset,
                  std::int64_t now, const AssistantMotion& doc);
  void apply_partial(const EyeOverride& over, const std::string* preset, std::int64_t now,
                     const AssistantMotion& doc);
  void apply_map(const std::map<std::string, float>& params, const std::string* preset,
                 std::int64_t now, const AssistantMotion& doc, bool mirror_rotation);
  void sync(std::int64_t now);
  void integrate(float dt);
  void snap();
  bool settled() const;

 private:
  std::array<FloatChannel*, 11> channels();
  std::array<const FloatChannel*, 11> channels() const;
};

class BlinkPlayer {
 public:
  explicit BlinkPlayer(Rng& rng) : rng_(&rng) {}
  float scale() const { return scale_; }
  float fill() const { return fill_; }
  bool active() const { return active_; }
  std::int64_t next_at() const { return next_at_; }
  std::int64_t double_at() const { return double_at_; }

  void arm(std::int64_t now, const BlinkSpec& spec);
  void step(std::int64_t now, bool enabled, const BlinkSpec& spec, float closed_squash);

 private:
  void begin(std::int64_t now, const BlinkSpec& spec, bool schedule_next);
  static std::int64_t blink_length(const BlinkSpec& spec);
  static std::int64_t pose_hold(std::int64_t hold_ms);

  Rng* rng_;
  float scale_ = 1.0f;
  float fill_ = 1.0f;
  bool active_ = false;
  std::int64_t next_at_ = INT64_MAX;
  std::int64_t double_at_ = -1;
  std::int64_t started_at_ = 0;
};

class SaccadePlayer {
 public:
  explicit SaccadePlayer(Rng& rng) : rng_(&rng) {}
  std::int64_t next_at() const { return next_at_; }
  void arm(std::int64_t now, const SaccadeSpec& spec);
  void step(std::int64_t now, bool enabled, const SaccadeSpec& spec, FloatChannel& x,
            FloatChannel& y, FloatChannel& rotation, const TransitionSpec& spring);

 private:
  Rng* rng_;
  std::int64_t next_at_ = INT64_MAX;
};

class WanderPlayer {
 public:
  static constexpr float kX0 = 0.3f, kX1 = 0.7f, kY0 = 0.4f, kY1 = 0.65f;
  WanderPlayer(Rng& rng, Ease ease) : rng_(&rng), ease_(ease) {}
  std::int64_t next_at() const { return next_at_; }
  void arm(std::int64_t now, const WanderSpec& spec);
  void launch(std::int64_t now, const WanderSpec& spec, float speed, float span_x, float span_y,
              FloatChannel& pair_x, FloatChannel& pair_y, const TransitionSpec& spring_x,
              const TransitionSpec& spring_y, float x0, float x1, float y0, float y1);

 private:
  Rng* rng_;
  Ease ease_;
  std::int64_t next_at_ = INT64_MAX;
};

class RigRuntime {
  // Declared first: the members below are built from them.
  AssistantMotion doc_;
  Rng rng_;

 public:
  explicit RigRuntime(AssistantMotion document, std::int64_t seed = 1);
  RigRuntime(const RigRuntime&) = delete;
  RigRuntime& operator=(const RigRuntime&) = delete;

  const AssistantMotion& doc() const { return doc_; }

  EyePose left;
  EyePose right;
  FloatChannel pair_x, pair_y, spacing, pair_scale;
  HabitatClock clock;
  FloatChannel saccade_x, saccade_y, saccade_r;

  // Inner tile size in dp; turns PairSpec.wander_speed into a fraction.
  float span_x_dp = 336.0f, span_y_dp = 336.0f;

  std::string tile_state = "default";
  bool night = false;
  bool board_eyes = false;
  bool blink_enabled = true;
  bool saccade_enabled = true;
  bool wander_enabled = true;
  // After sleep_close (or SleepNow) the pose holds: no breath, no z, no idle. The clock still
  // updates from the wall time when the panel redraws. Cleared on wake.
  void set_frozen(bool on);
  bool frozen() const { return frozen_; }

  const std::optional<std::string>& active_preset() const { return active_preset_; }
  bool lock_pair() const { return lock_pair_; }
  std::int64_t zz_since() const { return zz_since_; }
  std::int64_t manual_until() const { return manual_until_; }
  float blink_closed() const { return blink_closed_; }
  bool started() const { return started_; }

  BlinkPlayer blink;
  SaccadePlayer saccade;
  WanderPlayer wander;

  bool sequence_playing() const { return sequence_.playing; }
  const SequenceSpec* sequence_spec() const { return sequence_.spec; }

  void start(std::int64_t now);
  void step(std::int64_t now);
  // Steps in slices of at most 100 ms up to `now`.
  void advance_to(std::int64_t now);

  void apply_preset(const std::string& name, std::int64_t now, bool from_sequence = false);
  void play_sequence(const std::string& name, std::int64_t now);
  void show_zz(std::int64_t now);
  void look_at(float x, float y, std::int64_t now);
  void set_template_clock(ClockOption option, std::int64_t now);
  void set_clock_option(std::optional<ClockOption> option, std::int64_t now);
  const std::string& clock_layout() const { return clock.layout_name(); }

  void set_rig_param(const std::string& name, float value, std::int64_t now);
  float rig_param(const std::string& name);
  void set_shape(const std::string& shape, std::int64_t now);
  void set_fill_from(const std::string& from);
  void set_tile(const std::string& name);

  float squash_y(const EyePose& eye, std::int64_t now) const;
  float fill_of(const EyePose& eye) const;
  std::string fill_from_of(const EyePose& eye) const;
  std::string eye_color(const EyePose& eye) const;
  std::string background() const;
  float breath_scale(std::int64_t now) const;

  bool needs_frames(std::int64_t now) const;
  bool gesture(std::int64_t now) const;
  std::int64_t frame_interval_ms(std::int64_t now) const;
  std::int64_t next_deadline(std::int64_t now) const;
  bool settled() const;

 private:
  struct SequencePlayer {
    explicit SequencePlayer(RigRuntime* owner) : rig(owner) {}
    RigRuntime* rig;
    bool playing = false;
    std::optional<std::string> name;
    const SequenceSpec* spec = nullptr;
    std::int64_t started_at = 0;
    std::size_t cursor = 0;
    std::int64_t cycle = 0;

    void play(const std::string& seq_name, std::int64_t now);
    void stop();
    void pump(std::int64_t now);
  };

  const std::string* preset_ptr() const { return active_preset_ ? &*active_preset_ : nullptr; }
  bool can_wander() const;
  void integrate_all(float dt);
  void apply_clock_commands(const std::vector<ClockCommand>& commands, std::int64_t now);
  void snap_all();
  void update_tile(const std::string& name, const PresetSpec& preset);
  void apply_shared(const std::map<std::string, float>& params, const std::string* preset,
                    std::int64_t now, bool mirror_rotation);
  void apply_key(const Keyframe& key, std::int64_t now, const std::string& sequence_name);
  void refresh_blink_closed();

  std::optional<std::string> active_preset_;
  bool lock_pair_ = false;
  std::int64_t zz_since_ = -1;
  std::int64_t manual_until_ = 0;
  float blink_closed_ = 0.15f;
  double residual_ms_ = 0.0;
  std::int64_t squash_back_at_ = INT64_MAX;
  float squash_back_ = 1.0f;
  std::int64_t last_now_ = -1;
  bool started_ = false;
  bool frozen_ = false;
  SequencePlayer sequence_;
};

}  // namespace fz::motion
