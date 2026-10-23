// The numeric building blocks of the assistant rig: easing, springs and tweens, the shape swap,
// the blink curve, wander timing and the seeded random source. Ported from the Android runtime
// (Ease.kt, Channels.kt); `design/motion/conformance/primitives.json` is the shared proof.
// 32-bit floats throughout, as on Android.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace fz::motion {

// Maps a unit time to a unit progress. A small value type: no allocation, no virtual calls.
class Ease {
 public:
  enum class Kind { Linear, Step, Bezier };

  static Ease linear() { return Ease(); }
  static Ease step();
  static Ease bezier(double x1, double y1, double x2, double y2);
  // "linear", "step", or "cubic-bezier(x1,y1,x2,y2)". Anything else is linear.
  static Ease parse(std::string_view spec);

  float operator()(float t) const;
  bool is_step() const { return kind_ == Kind::Step; }

 private:
  Kind kind_ = Kind::Linear;
  double x1_ = 0, y1_ = 0, x2_ = 1, y2_ = 1;
};

struct TransitionSpec {
  enum class Type { Spring, Tween, Swap };
  Type type = Type::Spring;
  float stiffness = 220.0f;
  float damping = 22.0f;
  std::int64_t duration_ms = 0;
  Ease ease;
  float via_squash_y = 0.2f;  // swap
  std::int64_t half_ms = 80;  // swap

  static TransitionSpec spring(float stiffness, float damping);
  static TransitionSpec tween(std::int64_t duration_ms, Ease ease);
  static TransitionSpec swap(float via_squash_y, std::int64_t half_ms);
};

// One rig number. Springs keep their velocity when the target changes. Tweens restart from the
// current value, so a retarget midway does not jump.
class FloatChannel {
 public:
  explicit FloatChannel(float initial = 0.0f)
      : value_(initial), target_(initial), tween_from_(initial) {}

  float value() const { return value_; }
  float target() const { return target_; }
  float velocity() const { return velocity_; }
  bool tween_active() const { return tweening_; }

  void retarget(float to, const TransitionSpec& spec, std::int64_t now);
  void sync(std::int64_t now);
  // Semi-implicit spring step. Tweens advance in sync().
  void integrate(float dt);
  void snap();
  bool settled() const { return !tweening_ && value_ == target_ && velocity_ == 0.0f; }

 private:
  float value_;
  float target_;
  float velocity_ = 0.0f;
  bool tweening_ = false;
  float tween_from_;
  std::int64_t tween_start_ = 0;
  std::int64_t tween_dur_ = 1;
  Ease ease_;
  float stiffness_ = 220.0f;
  float damping_ = 22.0f;
};

// Shape changes squash to `via` and back. The silhouette swaps at the bottom. A new shape
// requested while closing replaces the shape that will open.
class ShapeSwap {
 public:
  explicit ShapeSwap(std::string initial = "pill")
      : shape_(initial), pending_(std::move(initial)) {}

  const std::string& shape() const { return shape_; }
  const std::string& pending() const { return pending_; }
  float scale() const { return scale_; }
  bool active() const { return active_; }

  void request(const std::string& next, std::int64_t now, float via_squash_y, std::int64_t half);
  void step(std::int64_t now);
  void finish();

 private:
  std::string shape_;
  std::string pending_;
  float scale_ = 1.0f;
  bool active_ = false;
  int phase_ = 0;
  std::int64_t started_ = 0;
  float from_scale_ = 1.0f;
  float via_ = 0.2f;
  std::int64_t half_ms_ = 80;
};

// Blink curve: close, hold, open. `closed` is the squash (0.15) or the fill (0).
float blink_sample(std::int64_t elapsed_ms, std::int64_t close_ms, std::int64_t hold_ms,
                   std::int64_t open_ms, float closed);

// Gap until the next wander target. The move and the hold both have to finish, and the retarget
// window is a minimum.
std::int64_t wander_gap(std::int64_t move_ms, std::int64_t pause_ms, std::int64_t retarget_ms);
std::int64_t wander_move_ms(float dx, float dy, float span_x, float span_y, float speed_dp_per_s);

// Deterministic 0..1 source so idle timing can be tested: a 64-bit LCG.
class Rng {
 public:
  explicit Rng(std::int64_t seed) : state_(static_cast<std::uint64_t>(seed)) {}
  float next_unit();
  std::int64_t between(std::int64_t min, std::int64_t max);

 private:
  std::uint64_t state_;
};

}  // namespace fz::motion
