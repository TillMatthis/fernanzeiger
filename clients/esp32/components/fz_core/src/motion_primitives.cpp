#include "fz/motion_primitives.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace fz::motion {

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

std::int64_t at_least(std::int64_t v, std::int64_t lo) { return v < lo ? lo : v; }

struct Bezier {
  double x1, y1, x2, y2;
  double sample_x(double t) const {
    double o = 1.0 - t;
    return 3.0 * o * o * t * x1 + 3.0 * o * t * t * x2 + t * t * t;
  }
  double sample_y(double t) const {
    double o = 1.0 - t;
    return 3.0 * o * o * t * y1 + 3.0 * o * t * t * y2 + t * t * t;
  }
  double deriv_x(double t) const {
    double o = 1.0 - t;
    return 3.0 * o * o * x1 + 6.0 * o * t * (x2 - x1) + 3.0 * t * t * (1.0 - x2);
  }
  // Newton, then bisection if the slope is flat.
  double solve_x(double x) const {
    double t = x;
    for (int i = 0; i < 8; ++i) {
      double error = sample_x(t) - x;
      if (std::fabs(error) < 1e-5) return t;
      double slope = deriv_x(t);
      if (std::fabs(slope) < 1e-6) return t;
      t = std::min(1.0, std::max(0.0, t - error / slope));
    }
    double lo = 0.0;
    double hi = 1.0;
    for (int i = 0; i < 20; ++i) {
      t = (lo + hi) * 0.5;
      if (sample_x(t) < x) {
        lo = t;
      } else {
        hi = t;
      }
    }
    return t;
  }
};

bool parse_number(const char*& p, double& out) {
  while (*p == ' ') ++p;
  char* end = nullptr;
  out = std::strtod(p, &end);
  if (end == p || !std::isfinite(out)) return false;
  p = end;
  while (*p == ' ') ++p;
  return true;
}

}  // namespace

Ease Ease::step() {
  Ease e;
  e.kind_ = Kind::Step;
  return e;
}

Ease Ease::bezier(double x1, double y1, double x2, double y2) {
  Ease e;
  e.kind_ = Kind::Bezier;
  e.x1_ = x1;
  e.y1_ = y1;
  e.x2_ = x2;
  e.y2_ = y2;
  return e;
}

Ease Ease::parse(std::string_view spec) {
  std::size_t begin = 0;
  std::size_t end = spec.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(spec[begin]))) ++begin;
  while (end > begin && std::isspace(static_cast<unsigned char>(spec[end - 1]))) --end;
  std::string name(spec.substr(begin, end - begin));
  if (name.empty() || name == "linear") return linear();
  if (name == "step") return step();
  constexpr const char kPrefix[] = "cubic-bezier(";
  if (name.compare(0, sizeof kPrefix - 1, kPrefix) != 0 || name.back() != ')') return linear();
  std::string inner = name.substr(sizeof kPrefix - 1, name.size() - sizeof kPrefix);
  double v[4];
  const char* p = inner.c_str();
  for (int i = 0; i < 4; ++i) {
    if (!parse_number(p, v[i])) return linear();
    if (i < 3) {
      if (*p != ',') return linear();
      ++p;
    }
  }
  if (*p != '\0') return linear();
  return bezier(v[0], v[1], v[2], v[3]);
}

float Ease::operator()(float t) const {
  switch (kind_) {
    case Kind::Linear:
      return clampf(t, 0.0f, 1.0f);
    case Kind::Step:
      return t >= 1.0f ? 1.0f : 0.0f;
    case Kind::Bezier: {
      if (t <= 0.0f) return 0.0f;
      if (t >= 1.0f) return 1.0f;
      Bezier b{x1_, y1_, x2_, y2_};
      return clampf(static_cast<float>(b.sample_y(b.solve_x(static_cast<double>(t)))), 0.0f, 1.0f);
    }
  }
  return t;
}

TransitionSpec TransitionSpec::spring(float stiffness, float damping) {
  TransitionSpec s;
  s.type = Type::Spring;
  s.stiffness = stiffness;
  s.damping = damping;
  return s;
}

TransitionSpec TransitionSpec::tween(std::int64_t duration_ms, Ease ease) {
  TransitionSpec s;
  s.type = Type::Tween;
  s.duration_ms = duration_ms;
  s.ease = ease;
  return s;
}

TransitionSpec TransitionSpec::swap(float via_squash_y, std::int64_t half_ms) {
  TransitionSpec s;
  s.type = Type::Swap;
  s.via_squash_y = via_squash_y;
  s.half_ms = half_ms;
  return s;
}

// ---- FloatChannel ----

void FloatChannel::retarget(float to, const TransitionSpec& spec, std::int64_t now) {
  if (tweening_) sync(now);
  target_ = to;
  if (spec.type == TransitionSpec::Type::Tween) {
    // A zero duration, or the `step` easing, snaps. (Android compares the easing name to "step".)
    if (spec.duration_ms <= 0 || spec.ease.is_step()) {
      value_ = to;
      velocity_ = 0.0f;
      tweening_ = false;
      return;
    }
    tweening_ = true;
    tween_from_ = value_;
    tween_start_ = now;
    tween_dur_ = at_least(spec.duration_ms, 1);
    ease_ = spec.ease;
    velocity_ = 0.0f;
    return;
  }
  tweening_ = false;
  if (spec.stiffness > 0.0f) stiffness_ = spec.stiffness;
  if (spec.damping > 0.0f) damping_ = spec.damping;
}

void FloatChannel::sync(std::int64_t now) {
  if (!tweening_) return;
  float progress = clampf(static_cast<float>(now - tween_start_) / static_cast<float>(tween_dur_),
                          0.0f, 1.0f);
  value_ = tween_from_ + (target_ - tween_from_) * ease_(progress);
  if (progress >= 1.0f) {
    value_ = target_;
    velocity_ = 0.0f;
    tweening_ = false;
  }
}

void FloatChannel::integrate(float dt) {
  if (tweening_ || dt <= 0.0f) return;
  constexpr float kSettle = 0.0015f;
  float accel = -stiffness_ * (value_ - target_) - damping_ * velocity_;
  velocity_ += accel * dt;
  value_ += velocity_ * dt;
  if (std::fabs(value_ - target_) < kSettle && std::fabs(velocity_) < kSettle) {
    value_ = target_;
    velocity_ = 0.0f;
  }
}

void FloatChannel::snap() {
  value_ = target_;
  velocity_ = 0.0f;
  tweening_ = false;
}

// ---- ShapeSwap ----

void ShapeSwap::request(const std::string& next, std::int64_t now, float via_squash_y,
                        std::int64_t half) {
  via_ = via_squash_y;
  half_ms_ = at_least(half, 1);
  if (next == shape_ && phase_ == 0) {
    pending_ = next;
    return;
  }
  if (phase_ == 1 && next == pending_) return;
  pending_ = next;
  if (phase_ == 1) return;
  from_scale_ = scale_;
  phase_ = 1;
  active_ = true;
  started_ = now;
}

void ShapeSwap::step(std::int64_t now) {
  if (phase_ == 0) return;
  float t = clampf(static_cast<float>(now - started_) / static_cast<float>(half_ms_), 0.0f, 1.0f);
  if (phase_ == 1) {
    scale_ = from_scale_ + (via_ - from_scale_) * t;
    if (t >= 1.0f) {
      shape_ = pending_;
      phase_ = 2;
      from_scale_ = scale_;
      started_ = now;
    }
    return;
  }
  scale_ = from_scale_ + (1.0f - from_scale_) * t;
  if (t >= 1.0f) {
    scale_ = 1.0f;
    phase_ = 0;
    active_ = false;
  }
}

void ShapeSwap::finish() {
  shape_ = pending_;
  scale_ = 1.0f;
  phase_ = 0;
  active_ = false;
}

// ---- free functions ----

float blink_sample(std::int64_t elapsed_ms, std::int64_t close_ms, std::int64_t hold_ms,
                   std::int64_t open_ms, float closed) {
  if (elapsed_ms <= 0) return 1.0f;
  std::int64_t open_start = close_ms + hold_ms;
  std::int64_t end = open_start + open_ms;
  if (end <= 0 || elapsed_ms >= end) return 1.0f;
  if (elapsed_ms < close_ms) {
    float t = static_cast<float>(elapsed_ms) / static_cast<float>(at_least(close_ms, 1));
    return 1.0f + (closed - 1.0f) * t;
  }
  if (elapsed_ms < open_start) return closed;
  float t = static_cast<float>(elapsed_ms - open_start) / static_cast<float>(at_least(open_ms, 1));
  return closed + (1.0f - closed) * t;
}

std::int64_t wander_gap(std::int64_t move_ms, std::int64_t pause_ms, std::int64_t retarget_ms) {
  std::int64_t travel = at_least(move_ms, 0) + at_least(pause_ms, 0);
  return std::max(travel, at_least(retarget_ms, 0));
}

std::int64_t wander_move_ms(float dx, float dy, float span_x, float span_y, float speed) {
  if (speed <= 0.0f) return 0;
  float dist = std::hypot(dx * span_x, dy * span_y);
  if (dist <= 0.5f) return 1;
  return at_least(static_cast<std::int64_t>(dist / speed * 1000.0f), 1);
}

float Rng::next_unit() {
  state_ = state_ * 6364136223846793005ULL + 1ULL;
  std::uint64_t bits = (state_ >> 33) & 0x7fffffffULL;
  return static_cast<float>(bits) / 2147483648.0f;
}

std::int64_t Rng::between(std::int64_t min, std::int64_t max) {
  if (max <= min) return min;
  return min + static_cast<std::int64_t>(next_unit() * static_cast<float>(max - min));
}

}  // namespace fz::motion
