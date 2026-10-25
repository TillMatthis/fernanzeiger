#include "fz/rig.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace fz::motion {

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
std::int64_t at_least(std::int64_t v, std::int64_t lo) { return v < lo ? lo : v; }

// The pair moves in rig parameters that flip sign on the right eye.
bool mirrored(std::string_view name) {
  return name == "rotation" || name == "fillCut" || name == "offsetX";
}

bool same_turn(const std::string& sequence) {
  return sequence == "look_around" || sequence == "peek_right";
}

constexpr std::int64_t kDoubleGapMs = 120;

const TransitionSpec& settle_spring() {
  static const TransitionSpec kSettle = TransitionSpec::spring(220.0f, 26.0f);
  return kSettle;
}

Ease wander_ease() { return Ease::bezier(0.42, 0, 0.58, 1); }

std::int64_t floor_mod(std::int64_t a, std::int64_t b) {
  std::int64_t r = a % b;
  return r < 0 ? r + b : r;
}

}  // namespace

std::optional<ClockOption> parse_clock_option(std::string_view raw) {
  std::size_t b = 0;
  std::size_t e = raw.size();
  while (b < e && std::isspace(static_cast<unsigned char>(raw[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
  std::string text;
  for (std::size_t i = b; i < e; ++i) text += static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i])));
  if (text == "auto") return ClockOption::Auto;
  if (text == "large") return ClockOption::Large;
  if (text == "small") return ClockOption::Small;
  if (text == "hidden") return ClockOption::Hidden;
  return std::nullopt;
}

// ---- HabitatClock ----

HabitatClock::HabitatClock(const AssistantMotion& doc)
    : doc_(&doc),
      scale_(doc.habitat.layout("small").clock_scale),
      opacity_(doc.habitat.layout("small").clock_opacity) {}

namespace {
std::optional<std::string> force_name(std::optional<ClockOption> option) {
  if (!option) return std::nullopt;
  switch (*option) {
    case ClockOption::Auto: return std::nullopt;
    case ClockOption::Large: return "large";
    case ClockOption::Small: return "small";
    case ClockOption::Hidden: return "hidden";
  }
  return std::nullopt;
}
}  // namespace

std::string HabitatClock::resolve(const std::optional<std::string>& preset_mode,
                                  const std::string& tile) const {
  std::optional<std::string> forced = force_name(override_);
  if (!forced) forced = force_name(template_);
  const auto& layouts = doc_->habitat.layouts;
  if (forced && layouts.count(*forced)) return *forced;
  if (preset_mode && layouts.count(*preset_mode)) return *preset_mode;
  auto state = doc_->clock_mode_by_state.find(tile);
  if (state != doc_->clock_mode_by_state.end() && layouts.count(state->second)) return state->second;
  return "small";
}

std::optional<std::array<float, 4>> HabitatClock::wander_box() const {
  const HabitatLayout& layout = doc_->habitat.layout(layout_name_);
  if (!layout.wander_x0 || !layout.wander_x1 || !layout.wander_y0 || !layout.wander_y1) return std::nullopt;
  return std::array<float, 4>{*layout.wander_x0, *layout.wander_x1, *layout.wander_y0, *layout.wander_y1};
}

std::vector<ClockCommand> HabitatClock::set_template(ClockOption option,
                                                     const std::optional<std::string>& preset_mode,
                                                     const std::string& tile, std::int64_t now) {
  if (template_ == option && placed_) return {};
  template_ = option;
  return retarget(resolve(preset_mode, tile), now);
}

std::vector<ClockCommand> HabitatClock::set_override(std::optional<ClockOption> option,
                                                     const std::optional<std::string>& preset_mode,
                                                     const std::string& tile, std::int64_t now) {
  if (!option || *option == ClockOption::Auto) {
    override_.reset();
  } else {
    override_ = option;
  }
  return retarget(resolve(preset_mode, tile), now);
}

std::vector<ClockCommand> HabitatClock::follow_preset(const std::optional<std::string>& preset_mode,
                                                      const std::string& tile, std::int64_t now) {
  override_.reset();
  return retarget(resolve(preset_mode, tile), now);
}

std::vector<ClockCommand> HabitatClock::apply_named(const std::optional<std::string>& mode,
                                                    const std::string& tile, std::int64_t now) {
  if (!mode) return {};
  bool blank = std::all_of(mode->begin(), mode->end(), [](unsigned char c) { return std::isspace(c) != 0; });
  if (blank) return {};
  override_.reset();
  return retarget(resolve(mode, tile), now);
}

std::vector<ClockCommand> HabitatClock::pump(std::int64_t now) {
  if (waiting_.empty()) return {};
  std::vector<ClockCommand> due;
  std::vector<Waiting> keep;
  for (auto& item : waiting_) {
    if (item.at <= now) {
      due.push_back(item.command);
    } else {
      keep.push_back(std::move(item));
    }
  }
  waiting_ = std::move(keep);
  return due;
}

void HabitatClock::sync(std::int64_t now) {
  scale_.sync(now);
  opacity_.sync(now);
}

void HabitatClock::integrate(float dt) {
  scale_.integrate(dt);
  opacity_.integrate(dt);
}

void HabitatClock::snap() {
  scale_.snap();
  opacity_.snap();
  waiting_.clear();
}

bool HabitatClock::settled() const { return waiting_.empty() && scale_.settled() && opacity_.settled(); }

std::int64_t HabitatClock::next_deadline(std::int64_t now) const {
  std::int64_t when = INT64_MAX;
  for (const auto& item : waiting_) {
    if (item.at > now) when = std::min(when, item.at);
  }
  return when;
}

std::vector<ClockCommand> HabitatClock::retarget(const std::string& name, std::int64_t now) {
  const HabitatLayout& layout = doc_->habitat.layout(name);
  if (!placed_) {
    place(layout, name);
    return {pair_command(layout)};
  }
  if (layout_name_ == name) return {};
  waiting_.clear();
  ClockMove move = pick(layout_name_, name);
  layout_name_ = name;
  locks_pair_ = name == "large";
  std::int64_t clock_at = now + move.clock_delay_ms;
  scale_.retarget(layout.clock_scale, move.scale, clock_at);
  opacity_.retarget(layout.clock_opacity, move.opacity, clock_at);
  std::int64_t pair_at = now + move.pair_delay_ms;
  ClockCommand command = pair_command(layout);
  if (pair_at <= now) return {command};
  waiting_.push_back({pair_at, command});
  return {};
}

ClockCommand HabitatClock::pair_command(const HabitatLayout& layout) const {
  return {layout.pair_x, layout.pair_y, layout.pair_scale, doc_->transition("pairX", nullptr)};
}

void HabitatClock::place(const HabitatLayout& layout, const std::string& name) {
  scale_.retarget(layout.clock_scale, settle_spring(), 0);
  opacity_.retarget(layout.clock_opacity, settle_spring(), 0);
  scale_.snap();
  opacity_.snap();
  layout_name_ = name;
  locks_pair_ = name == "large";
  placed_ = true;
  waiting_.clear();
}

ClockMove HabitatClock::pick(const std::string& from, const std::string& to) const {
  const auto& moves = doc_->clock_moves;
  auto it = moves.find(from + "->" + to);
  if (it != moves.end()) return it->second;
  it = moves.find("default");
  return it != moves.end() ? it->second : ClockMove();
}

// ---- EyePose ----

EyePose::EyePose(const EyeSpec& spec)
    : w(spec.w), h(spec.h), radius(spec.radius), rotation(spec.rotation), offset_x(spec.offset_x),
      offset_y(spec.offset_y), fill(spec.fill), fill_cut(spec.fill_cut), outline(spec.outline),
      squash_x(spec.squash_x), squash_y(spec.squash_y), fill_from(spec.fill_from),
      color(spec.color), swap(spec.shape) {}

std::array<FloatChannel*, 11> EyePose::channels() {
  return {&w, &h, &radius, &rotation, &offset_x, &offset_y, &fill, &fill_cut, &outline, &squash_x, &squash_y};
}

std::array<const FloatChannel*, 11> EyePose::channels() const {
  return {&w, &h, &radius, &rotation, &offset_x, &offset_y, &fill, &fill_cut, &outline, &squash_x, &squash_y};
}

FloatChannel* EyePose::channel(std::string_view name) {
  if (name == "w") return &w;
  if (name == "h") return &h;
  if (name == "radius") return &radius;
  if (name == "rotation") return &rotation;
  if (name == "offsetX") return &offset_x;
  if (name == "offsetY") return &offset_y;
  if (name == "fill") return &fill;
  if (name == "fillCut") return &fill_cut;
  if (name == "outline") return &outline;
  if (name == "squashX") return &squash_x;
  if (name == "squashY") return &squash_y;
  return nullptr;
}

void EyePose::retarget(std::string_view name, float value, const std::string* preset,
                       std::int64_t now, const AssistantMotion& doc) {
  if (FloatChannel* c = channel(name)) c->retarget(value, doc.transition(std::string(name), preset), now);
}

void EyePose::apply_full(const EyeSpec& base, const EyeOverride& over, const std::string* preset,
                         std::int64_t now, const AssistantMotion& doc) {
  retarget("w", over.w.value_or(base.w), preset, now, doc);
  retarget("h", over.h.value_or(base.h), preset, now, doc);
  retarget("radius", over.radius.value_or(base.radius), preset, now, doc);
  retarget("rotation", over.rotation.value_or(base.rotation), preset, now, doc);
  retarget("offsetX", over.offset_x.value_or(base.offset_x), preset, now, doc);
  retarget("offsetY", over.offset_y.value_or(base.offset_y), preset, now, doc);
  retarget("fill", over.fill.value_or(base.fill), preset, now, doc);
  retarget("fillCut", over.fill_cut.value_or(base.fill_cut), preset, now, doc);
  retarget("outline", over.outline.value_or(base.outline), preset, now, doc);
  retarget("squashX", over.squash_x.value_or(base.squash_x), preset, now, doc);
  retarget("squashY", over.squash_y.value_or(base.squash_y), preset, now, doc);
  const TransitionSpec& spec = doc.shape_transition();
  swap.request(over.shape.value_or(base.shape), now, spec.via_squash_y, spec.half_ms);
  fill_from = over.fill_from.value_or(base.fill_from);
  color = over.color.value_or(base.color);
}

void EyePose::apply_partial(const EyeOverride& over, const std::string* preset, std::int64_t now,
                            const AssistantMotion& doc) {
  if (over.w) retarget("w", *over.w, preset, now, doc);
  if (over.h) retarget("h", *over.h, preset, now, doc);
  if (over.radius) retarget("radius", *over.radius, preset, now, doc);
  if (over.rotation) retarget("rotation", *over.rotation, preset, now, doc);
  if (over.offset_x) retarget("offsetX", *over.offset_x, preset, now, doc);
  if (over.offset_y) retarget("offsetY", *over.offset_y, preset, now, doc);
  if (over.fill) retarget("fill", *over.fill, preset, now, doc);
  if (over.fill_cut) retarget("fillCut", *over.fill_cut, preset, now, doc);
  if (over.outline) retarget("outline", *over.outline, preset, now, doc);
  if (over.squash_x) retarget("squashX", *over.squash_x, preset, now, doc);
  if (over.squash_y) retarget("squashY", *over.squash_y, preset, now, doc);
  if (over.shape) {
    const TransitionSpec& spec = doc.shape_transition();
    swap.request(*over.shape, now, spec.via_squash_y, spec.half_ms);
  }
  if (over.fill_from) fill_from = *over.fill_from;
  if (over.color) color = *over.color;
}

void EyePose::apply_map(const std::map<std::string, float>& params, const std::string* preset,
                        std::int64_t now, const AssistantMotion& doc, bool mirror_rotation) {
  for (const auto& entry : params) {
    const std::string& key = entry.first;
    if (key == "pairX" || key == "pairY" || key == "spacing" || key == "pairScale") continue;
    float signed_value = (mirror_rotation && key == "rotation") ? -entry.second : entry.second;
    retarget(key, signed_value, preset, now, doc);
  }
}

void EyePose::sync(std::int64_t now) {
  for (FloatChannel* c : channels()) c->sync(now);
  swap.step(now);
}

void EyePose::integrate(float dt) {
  for (FloatChannel* c : channels()) c->integrate(dt);
}

void EyePose::snap() {
  for (FloatChannel* c : channels()) c->snap();
  swap.finish();
}

bool EyePose::settled() const {
  if (swap.active()) return false;
  for (const FloatChannel* c : channels()) {
    if (!c->settled()) return false;
  }
  return true;
}

// ---- idle players ----

void BlinkPlayer::arm(std::int64_t now, const BlinkSpec& spec) {
  next_at_ = now + rng_->between(spec.interval_min_ms, spec.interval_max_ms);
  double_at_ = -1;
  active_ = false;
  scale_ = 1.0f;
  fill_ = 1.0f;
}

void BlinkPlayer::step(std::int64_t now, bool enabled, const BlinkSpec& spec, float closed_squash) {
  if (!enabled) {
    active_ = false;
    scale_ = 1.0f;
    fill_ = 1.0f;
    double_at_ = -1;
    return;
  }
  if (!active_ && double_at_ >= 0 && now >= double_at_) {
    double_at_ = -1;
    begin(now, spec, false);
  } else if (!active_ && now >= next_at_) {
    bool doubled = rng_->next_unit() < spec.double_chance;
    begin(now, spec, true);
    if (doubled) double_at_ = now + blink_length(spec) + kDoubleGapMs;
  }
  if (!active_) return;
  std::int64_t elapsed = now - started_at_;
  std::int64_t hold = pose_hold(spec.hold_ms);
  scale_ = blink_sample(elapsed, spec.close_ms, hold, spec.open_ms, closed_squash);
  fill_ = blink_sample(elapsed, spec.close_ms, hold, spec.open_ms, 0.0f);
  if (elapsed >= blink_length(spec)) {
    active_ = false;
    scale_ = 1.0f;
    fill_ = 1.0f;
  }
}

void BlinkPlayer::begin(std::int64_t now, const BlinkSpec& spec, bool schedule_next) {
  active_ = true;
  started_at_ = now;
  scale_ = 1.0f;
  fill_ = 1.0f;
  if (schedule_next) next_at_ = now + rng_->between(spec.interval_min_ms, spec.interval_max_ms);
}

std::int64_t BlinkPlayer::blink_length(const BlinkSpec& spec) {
  std::int64_t phases = spec.close_ms + pose_hold(spec.hold_ms) + spec.open_ms;
  return phases > 0 ? phases : at_least(spec.duration_ms, 0);
}

std::int64_t BlinkPlayer::pose_hold(std::int64_t hold_ms) {
  return at_least(hold_ms, RigTiming::kMinPoseHoldMs);
}

void SaccadePlayer::arm(std::int64_t now, const SaccadeSpec& spec) {
  next_at_ = now + rng_->between(spec.interval_min_ms, spec.interval_max_ms);
}

void SaccadePlayer::step(std::int64_t now, bool enabled, const SaccadeSpec& spec, FloatChannel& x,
                         FloatChannel& y, FloatChannel& rotation, const TransitionSpec& spring) {
  if (!enabled) {
    if (x.target() != 0.0f) x.retarget(0.0f, spring, now);
    if (y.target() != 0.0f) y.retarget(0.0f, spring, now);
    if (rotation.target() != 0.0f) rotation.retarget(0.0f, spring, now);
    return;
  }
  if (now < next_at_) return;
  float sx = (rng_->next_unit() * 2.0f - 1.0f) * spec.amplitude_x;
  float sy = (rng_->next_unit() * 2.0f - 1.0f) * spec.amplitude_y;
  float sr = spec.amplitude_x == 0.0f ? 0.0f : sx / spec.amplitude_x * spec.rotation_deg;
  x.retarget(sx, spring, now);
  y.retarget(sy, spring, now);
  rotation.retarget(sr, spring, now);
  next_at_ = now + rng_->between(spec.interval_min_ms, spec.interval_max_ms);
}

void WanderPlayer::arm(std::int64_t now, const WanderSpec& spec) {
  next_at_ = now + rng_->between(spec.retarget_min_ms, spec.retarget_max_ms);
}

void WanderPlayer::launch(std::int64_t now, const WanderSpec& spec, float speed, float span_x,
                          float span_y, FloatChannel& pair_x, FloatChannel& pair_y,
                          const TransitionSpec& spring_x, const TransitionSpec& spring_y, float x0,
                          float x1, float y0, float y1) {
  if (now < next_at_) return;
  float x = x0 + rng_->next_unit() * (x1 - x0);
  float y = y0 + rng_->next_unit() * (y1 - y0);
  std::int64_t move = wander_move_ms(x - pair_x.value(), y - pair_y.value(), span_x, span_y, speed);
  std::int64_t pause = rng_->between(spec.pause_min_ms, spec.pause_max_ms);
  std::int64_t retarget = rng_->between(spec.retarget_min_ms, spec.retarget_max_ms);
  bool glide = speed > 0.0f;
  TransitionSpec glide_spec = TransitionSpec::tween(move, ease_);
  pair_x.retarget(x, glide ? glide_spec : spring_x, now);
  pair_y.retarget(y, glide ? glide_spec : spring_y, now);
  next_at_ = now + wander_gap(glide ? move : 0, pause, retarget);
}

// ---- RigRuntime ----

RigRuntime::RigRuntime(AssistantMotion document, std::int64_t seed)
    : doc_(std::move(document)),
      rng_(seed),
      left(doc_.eye),
      right(doc_.eye),
      pair_x(doc_.pair.pair_x),
      pair_y(doc_.pair.pair_y),
      spacing(doc_.pair.spacing),
      pair_scale(doc_.pair.pair_scale),
      clock(doc_),
      saccade_x(0.0f),
      saccade_y(0.0f),
      saccade_r(0.0f),
      blink(rng_),
      saccade(rng_),
      wander(rng_, wander_ease()),
      sequence_(this) {
  refresh_blink_closed();
}

void RigRuntime::start(std::int64_t now) {
  if (started_) return;
  started_ = true;
  last_now_ = now;
  if (!active_preset_ && doc_.presets.count("wach_neutral")) {
    apply_preset("wach_neutral", now);
    snap_all();
  }
  blink.arm(now, doc_.blink);
  saccade.arm(now, doc_.saccade);
  wander.arm(now, doc_.wander);
}

void RigRuntime::set_frozen(bool on) {
  if (frozen_ == on) return;
  frozen_ = on;
  if (on) {
    snap_all();
    zz_since_ = -1;  // static sleep: the drifting z stop with the eyes
  }
}

void RigRuntime::step(std::int64_t now) {
  if (!started_) {
    start(now);
    return;
  }
  if (frozen_) {
    last_now_ = now;
    return;
  }
  std::int64_t from = last_now_;
  last_now_ = now;
  blink.step(now, blink_enabled && !night, doc_.blink, blink_closed_);
  const TransitionSpec& saccade_spring = doc_.transition("offsetX", nullptr);
  saccade.step(now, saccade_enabled && !night, doc_.saccade, saccade_x, saccade_y, saccade_r,
               saccade_spring);
  if (can_wander()) {
    auto box = clock.wander_box();
    wander.launch(now, doc_.wander, doc_.pair.wander_speed, span_x_dp, span_y_dp, pair_x, pair_y,
                  doc_.transition("pairX", nullptr), doc_.transition("pairY", nullptr),
                  box ? (*box)[0] : WanderPlayer::kX0, box ? (*box)[1] : WanderPlayer::kX1,
                  box ? (*box)[2] : WanderPlayer::kY0, box ? (*box)[3] : WanderPlayer::kY1);
  }
  apply_clock_commands(clock.pump(now), now);
  if (now >= squash_back_at_) {
    left.retarget("squashY", squash_back_, preset_ptr(), now, doc_);
    right.retarget("squashY", squash_back_, preset_ptr(), now, doc_);
    squash_back_at_ = INT64_MAX;
  }
  sequence_.pump(now);
  left.sync(now);
  right.sync(now);
  pair_x.sync(now);
  pair_y.sync(now);
  spacing.sync(now);
  pair_scale.sync(now);
  clock.sync(now);
  saccade_x.sync(now);
  saccade_y.sync(now);
  saccade_r.sync(now);
  if (from < 0) return;
  double budget = std::min(std::max(static_cast<double>(now - from), 0.0),
                           static_cast<double>(RigTiming::kDtCapMs)) +
                  residual_ms_;
  while (budget + 1e-9 >= RigTiming::kSubstepMs) {
    integrate_all(RigTiming::kSubstepSec);
    budget -= RigTiming::kSubstepMs;
  }
  residual_ms_ = budget;
}

void RigRuntime::advance_to(std::int64_t now) {
  if (!started_) start(0);
  std::int64_t t = last_now_;
  if (now < t) return;
  while (t + RigTiming::kDtCapMs < now) {
    t += RigTiming::kDtCapMs;
    step(t);
  }
  if (t < now) step(now);
}

void RigRuntime::apply_preset(const std::string& name, std::int64_t now, bool from_sequence) {
  auto it = doc_.presets.find(name);
  if (it == doc_.presets.end()) return;
  const PresetSpec& preset = it->second;
  if (!from_sequence) sequence_.stop();
  active_preset_ = name;
  lock_pair_ = preset.pair.locks_position();
  left.apply_full(doc_.eye, preset.left, &name, now, doc_);
  right.apply_full(doc_.eye, preset.right, &name, now, doc_);
  spacing.retarget(preset.pair.spacing.value_or(doc_.pair.spacing), doc_.transition("spacing", &name), now);
  update_tile(name, preset);
  apply_clock_commands(clock.follow_preset(preset.clock_mode, tile_state, now), now);
  if ((preset.companion && *preset.companion == "z") || (preset.tile && *preset.tile == "sleep")) {
    if (zz_since_ < 0) zz_since_ = now;
  } else {
    zz_since_ = -1;  // any other pose ends the z, also one a sequence ends on (wake)
  }
  if (preset.pair.pair_x) pair_x.retarget(*preset.pair.pair_x, doc_.transition("pairX", &name), now);
  if (preset.pair.pair_y) pair_y.retarget(*preset.pair.pair_y, doc_.transition("pairY", &name), now);
}

void RigRuntime::play_sequence(const std::string& name, std::int64_t now) { sequence_.play(name, now); }

bool RigRuntime::can_wander() const {
  return wander_enabled && !night && !lock_pair_ && !clock.locks_pair() && !sequence_.playing;
}

void RigRuntime::integrate_all(float dt) {
  left.integrate(dt);
  right.integrate(dt);
  pair_x.integrate(dt);
  pair_y.integrate(dt);
  spacing.integrate(dt);
  pair_scale.integrate(dt);
  clock.integrate(dt);
  saccade_x.integrate(dt);
  saccade_y.integrate(dt);
  saccade_r.integrate(dt);
}

void RigRuntime::apply_clock_commands(const std::vector<ClockCommand>& commands, std::int64_t now) {
  for (const ClockCommand& command : commands) {
    pair_x.retarget(command.x, command.transition, now);
    pair_y.retarget(command.y, doc_.transition("pairY", preset_ptr()), now);
    pair_scale.retarget(command.scale, doc_.transition("pairScale", preset_ptr()), now);
  }
}

void RigRuntime::show_zz(std::int64_t now) {
  if (zz_since_ < 0) zz_since_ = now;
}

void RigRuntime::look_at(float x, float y, std::int64_t now) {
  if (!std::isfinite(x) || !std::isfinite(y)) return;
  sequence_.stop();
  lock_pair_ = true;
  manual_until_ = now + 600;
  pair_x.retarget(clampf(x, 0.0f, 1.0f), doc_.transition("pairX", preset_ptr()), now);
  pair_y.retarget(clampf(y, 0.0f, 1.0f), doc_.transition("pairY", preset_ptr()), now);
}

void RigRuntime::set_template_clock(ClockOption option, std::int64_t now) {
  std::optional<std::string> mode;
  if (active_preset_) {
    auto it = doc_.presets.find(*active_preset_);
    if (it != doc_.presets.end()) mode = it->second.clock_mode;
  }
  apply_clock_commands(clock.set_template(option, mode, tile_state, now), now);
}

void RigRuntime::set_clock_option(std::optional<ClockOption> option, std::int64_t now) {
  std::optional<std::string> mode;
  if (active_preset_) {
    auto it = doc_.presets.find(*active_preset_);
    if (it != doc_.presets.end()) mode = it->second.clock_mode;
  }
  apply_clock_commands(clock.set_override(option, mode, tile_state, now), now);
}

void RigRuntime::set_rig_param(const std::string& name, float value, std::int64_t now) {
  sequence_.stop();
  manual_until_ = now + 600;
  if (name == "pairX") {
    pair_x.retarget(value, doc_.transition("pairX", preset_ptr()), now);
  } else if (name == "pairY") {
    pair_y.retarget(value, doc_.transition("pairY", preset_ptr()), now);
  } else if (name == "spacing") {
    spacing.retarget(value, doc_.transition("spacing", preset_ptr()), now);
  } else if (name == "pairScale") {
    pair_scale.retarget(value, doc_.transition("pairScale", preset_ptr()), now);
  } else {
    left.retarget(name, value, preset_ptr(), now, doc_);
    right.retarget(name, mirrored(name) ? -value : value, preset_ptr(), now, doc_);
  }
}

float RigRuntime::rig_param(const std::string& name) {
  if (name == "pairX") return pair_x.target();
  if (name == "pairY") return pair_y.target();
  if (name == "spacing") return spacing.target();
  if (name == "pairScale") return pair_scale.target();
  FloatChannel* c = left.channel(name);
  return c != nullptr ? c->target() : 0.0f;
}

void RigRuntime::set_shape(const std::string& shape, std::int64_t now) {
  // The built-in list, as on Android, not the document's.
  static const char* const kBuiltIn[] = {"pill", "oval", "circle", "half", "bowl", "crescent", "tri"};
  bool known = false;
  for (const char* s : kBuiltIn) known = known || shape == s;
  if (!known) return;
  sequence_.stop();
  manual_until_ = now + 600;
  const TransitionSpec& spec = doc_.shape_transition();
  left.swap.request(shape, now, spec.via_squash_y, spec.half_ms);
  right.swap.request(shape, now, spec.via_squash_y, spec.half_ms);
}

void RigRuntime::set_fill_from(const std::string& from) {
  if (from != "top" && from != "bottom") return;
  sequence_.stop();
  left.fill_from = from;
  right.fill_from = from;
}

void RigRuntime::set_tile(const std::string& name) {
  if (doc_.tile_states.count(name)) tile_state = name;
}

float RigRuntime::squash_y(const EyePose& eye, std::int64_t now) const {
  return eye.squash_y.value() * eye.swap.scale() * blink.scale() * breath_scale(now);
}

float RigRuntime::fill_of(const EyePose& eye) const {
  return clampf(eye.fill.value() * blink.fill(), 0.0f, 1.0f);
}

std::string RigRuntime::fill_from_of(const EyePose& eye) const {
  return blink.active() ? "top" : eye.fill_from;
}

std::string RigRuntime::eye_color(const EyePose& eye) const {
  if (board_eyes) return eye.color;
  const TileStateSpec& tile = doc_.tile(tile_state);
  return night ? tile.night_eyes : tile.day_eyes;
}

std::string RigRuntime::background() const {
  const TileStateSpec& tile = doc_.tile(tile_state);
  return night ? tile.night_bg : tile.day_bg;
}

float RigRuntime::breath_scale(std::int64_t now) const {
  if (!night || frozen_) return 1.0f;
  std::int64_t period = at_least(doc_.breath.period_ms, 1);
  float phase = static_cast<float>(floor_mod(now, period)) / static_cast<float>(period);
  float swing = static_cast<float>(0.5 - 0.5 * std::cos(3.14159265358979323846 * 2.0 * static_cast<double>(phase)));
  return doc_.breath.from + (doc_.breath.to - doc_.breath.from) * swing;
}

bool RigRuntime::needs_frames(std::int64_t now) const {
  if (frozen_) return false;
  // Night used to keep the breath and the z moving every frame; once frozen, neither runs.
  if (sequence_.playing || blink.active()) return true;
  if (night && zz_since_ >= 0) return true;
  if (left.swap.active() || right.swap.active() || now < manual_until_) return true;
  return !settled();
}

bool RigRuntime::gesture(std::int64_t now) const {
  if (blink.active() || left.swap.active() || right.swap.active() || now < manual_until_) return true;
  return sequence_.playing && sequence_.spec != nullptr && !sequence_.spec->loop;
}

std::int64_t RigRuntime::frame_interval_ms(std::int64_t now) const {
  int fps = gesture(now) ? doc_.fps.gestures : doc_.fps.loops;
  return at_least(1000 / std::max(fps, 1), 1);
}

std::int64_t RigRuntime::next_deadline(std::int64_t now) const {
  std::int64_t when = INT64_MAX;
  if (blink_enabled && !night) {
    when = std::min(when, blink.next_at());
    if (blink.double_at() >= 0) when = std::min(when, blink.double_at());
  }
  if (saccade_enabled && !night) when = std::min(when, saccade.next_at());
  if (can_wander()) when = std::min(when, wander.next_at());
  when = std::min(when, clock.next_deadline(now));
  if (squash_back_at_ != INT64_MAX) when = std::min(when, squash_back_at_);
  if (manual_until_ > now) when = std::min(when, manual_until_);
  return when;
}

bool RigRuntime::settled() const {
  return left.settled() && right.settled() && pair_x.settled() && pair_y.settled() &&
         spacing.settled() && pair_scale.settled() && saccade_x.settled() && saccade_y.settled() &&
         saccade_r.settled() && clock.settled();
}

void RigRuntime::snap_all() {
  left.snap();
  right.snap();
  pair_x.snap();
  pair_y.snap();
  spacing.snap();
  pair_scale.snap();
  clock.snap();
  saccade_x.snap();
  saccade_y.snap();
  saccade_r.snap();
}

void RigRuntime::update_tile(const std::string& name, const PresetSpec& preset) {
  if (preset.tile && doc_.tile_states.count(*preset.tile)) {
    tile_state = *preset.tile;
    return;
  }
  if (name == "hat_nachricht" || name == "alarm") return;
  if (tile_state == "calendar") return;
  tile_state = name.rfind("schlaef", 0) == 0 ? "sleep" : "default";
}

void RigRuntime::apply_shared(const std::map<std::string, float>& params, const std::string* preset,
                              std::int64_t now, bool mirror_rotation) {
  left.apply_map(params, preset, now, doc_, false);
  right.apply_map(params, preset, now, doc_, mirror_rotation);
  auto find = [&](const char* key) -> const float* {
    auto it = params.find(key);
    return it == params.end() ? nullptr : &it->second;
  };
  if (const float* v = find("pairX")) pair_x.retarget(*v, doc_.transition("pairX", preset), now);
  if (const float* v = find("pairY")) pair_y.retarget(*v, doc_.transition("pairY", preset), now);
  if (const float* v = find("spacing")) spacing.retarget(*v, doc_.transition("spacing", preset), now);
  if (const float* v = find("pairScale")) pair_scale.retarget(*v, doc_.transition("pairScale", preset), now);
}

void RigRuntime::apply_key(const Keyframe& key, std::int64_t now, const std::string& sequence_name) {
  if (key.tile) set_tile(*key.tile);
  if (key.zz) show_zz(now);
  if (key.clock_mode) apply_clock_commands(clock.apply_named(key.clock_mode, tile_state, now), now);
  if (key.preset) apply_preset(*key.preset, now, true);
  if (!key.params.empty()) apply_shared(key.params, &sequence_name, now, !same_turn(sequence_name));
  left.apply_partial(key.left, &sequence_name, now, doc_);
  right.apply_partial(key.right, &sequence_name, now, doc_);
}

void RigRuntime::refresh_blink_closed() {
  float dip = 0.15f;
  bool found = false;
  auto it = doc_.sequences.find("blink");
  if (it == doc_.sequences.end()) return;
  for (const Keyframe& key : it->second.keys) {
    auto p = key.params.find("squashY");
    if (p == key.params.end()) continue;
    float value = p->second;
    if (value < 0.999f && (!found || value < dip)) {
      dip = value;
      found = true;
    }
  }
  if (found) blink_closed_ = dip;
}

void RigRuntime::SequencePlayer::play(const std::string& seq_name, std::int64_t now) {
  auto it = rig->doc_.sequences.find(seq_name);
  if (it == rig->doc_.sequences.end()) return;
  const SequenceSpec& next = it->second;
  name = seq_name;
  spec = &next;
  started_at = now;
  cursor = 0;
  cycle = 0;
  playing = true;
  if (next.clock_mode) {
    rig->apply_clock_commands(rig->clock.apply_named(next.clock_mode, rig->tile_state, now), now);
  }
  if (next.preset) rig->apply_preset(*next.preset, now, true);
  pump(now);
}

void RigRuntime::SequencePlayer::stop() {
  playing = false;
  name.reset();
  spec = nullptr;
}

void RigRuntime::SequencePlayer::pump(std::int64_t now) {
  const SequenceSpec* current = spec;
  if (current == nullptr || !playing) return;
  std::int64_t elapsed = std::max<std::int64_t>(now - started_at, 0);
  if (current->loop && current->max_ms > 0 && elapsed >= current->max_ms) {
    playing = false;
    return;
  }
  bool looping = current->loop && current->period_ms > 0;
  std::int64_t local;
  if (looping) {
    std::int64_t cycle_now = elapsed / current->period_ms;
    if (cycle_now != cycle) {
      cycle = cycle_now;
      cursor = 0;
    }
    local = elapsed % current->period_ms;
  } else {
    local = elapsed;
  }
  const auto& keys = current->keys;
  // applyKey can start another sequence or stop this one, so read the name each time.
  while (cursor < keys.size() && keys[cursor].t_ms <= local) {
    std::string sequence_name = name.value_or("");
    const Keyframe& key = keys[cursor];
    ++cursor;
    rig->apply_key(key, now, sequence_name);
    if (spec != current) return;
  }
  if (!looping && cursor >= keys.size()) playing = false;
}

}  // namespace fz::motion
