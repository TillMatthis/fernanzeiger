#include "fz/motion_doc.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

#include "fz/json.h"

namespace fz::motion {

namespace {

using json::Value;

const char* const kShapes[] = {"pill", "oval", "circle", "half", "bowl", "crescent", "tri"};

bool known_shape(const std::string& name) {
  for (const char* shape : kShapes) {
    if (name == shape) return true;
  }
  return false;
}

TransitionSpec settle() { return TransitionSpec::spring(220.0f, 26.0f); }

TransitionSpec tween_of(std::int64_t ms, const char* curve) {
  return TransitionSpec::tween(ms, Ease::parse(curve));
}

std::map<std::string, TransitionSpec> default_params() {
  std::map<std::string, TransitionSpec> out;
  out["offsetX"] = TransitionSpec::spring(180, 20);
  out["offsetY"] = TransitionSpec::spring(180, 20);
  out["rotation"] = TransitionSpec::spring(160, 18);
  out["pairX"] = TransitionSpec::spring(60, 14);
  out["pairY"] = TransitionSpec::spring(60, 14);
  out["w"] = TransitionSpec::spring(260, 24);
  out["h"] = TransitionSpec::spring(260, 24);
  out["squashX"] = TransitionSpec::spring(400, 16);
  out["squashY"] = TransitionSpec::spring(400, 16);
  out["fill"] = tween_of(220, "linear");
  out["fillCut"] = tween_of(200, "cubic-bezier(0.2,0,0,1)");
  out["outline"] = tween_of(150, "linear");
  out["color"] = TransitionSpec::tween(0, Ease::step());
  out["shape"] = TransitionSpec::swap(0.2f, 80);
  out["pairScale"] = TransitionSpec::spring(180, 16);
  return out;
}

std::map<std::string, ClockMove> default_clock_moves() {
  std::map<std::string, ClockMove> out;
  TransitionSpec ease_in = tween_of(180, "cubic-bezier(0.55,0,1,0.45)");
  TransitionSpec overshoot = tween_of(360, "cubic-bezier(0.34,1.56,0.64,1)");
  TransitionSpec slow = tween_of(700, "cubic-bezier(0.45,0,0.55,1)");
  TransitionSpec shrink = tween_of(360, "cubic-bezier(0.45,0,0.55,1)");
  out["default"] = ClockMove();
  ClockMove m;
  m.scale = ease_in;
  out["small->hidden"] = m;
  m = ClockMove();
  m.clock_delay_ms = 200;
  m.scale = overshoot;
  out["hidden->small"] = m;
  m = ClockMove();
  m.scale = slow;
  out["small->large"] = m;
  m = ClockMove();
  m.scale = shrink;
  out["large->small"] = m;
  m = ClockMove();
  m.scale = tween_of(160, "cubic-bezier(0.55,0,1,0.45)");
  out["large->hidden"] = m;
  m = ClockMove();
  m.clock_delay_ms = 200;
  m.scale = tween_of(600, "cubic-bezier(0.45,0,0.55,1)");
  out["hidden->large"] = m;
  return out;
}

std::map<std::string, TileStateSpec> default_tiles() {
  std::map<std::string, TileStateSpec> out;
  out["default"] = {"Standard", "#f6efd3", "#12151c", "#4a4538", "#12151c"};
  out["sleep"] = {"Schl\xC3\xA4" "ft", "#a99e84", "#12151c", "#2b2f38", "#12151c"};
  out["notice"] = {"Hinweis / Nachricht", "#ffb249", "#12151c", "#7a5520", "#12151c"};
  out["calendar"] = {"Termin-Erinnerung", "#3f9c95", "#12151c", "#2a6b66", "#12151c"};
  out["critical"] = {"Kritisch", "#b8322a", "#12151c", "#b8322a", "#12151c"};
  out["offline"] = {"Offline / Fehler", "#2b2f38", "#a99e84", "#1c2029", "#4a4538"};
  return out;
}

std::map<std::string, std::string> default_modes_by_state() {
  return {{"default", "small"},  {"sleep", "large"},    {"notice", "hidden"},
          {"calendar", "hidden"}, {"critical", "hidden"}, {"offline", "small"}};
}

HabitatLayout layout_of(float scale, float opacity, float pair_x, float pair_y, float pair_scale,
                        std::optional<std::array<float, 4>> wander = std::nullopt) {
  HabitatLayout l;
  l.clock_scale = scale;
  l.clock_opacity = opacity;
  l.pair_x = pair_x;
  l.pair_y = pair_y;
  l.pair_scale = pair_scale;
  if (wander) {
    l.wander_x0 = (*wander)[0];
    l.wander_x1 = (*wander)[1];
    l.wander_y0 = (*wander)[2];
    l.wander_y1 = (*wander)[3];
  }
  return l;
}

// ---- reading helpers (org.json semantics on top of json::Value) ----

const Value* member(const Value& v, std::string_view key) {
  return v.is_object() ? v.find(key) : nullptr;
}

const Value* obj_member(const Value* v, std::string_view key) {
  if (v == nullptr) return nullptr;
  const Value* found = member(*v, key);
  return (found != nullptr && found->is_object()) ? found : nullptr;
}

const Value* arr_member(const Value* v, std::string_view key) {
  if (v == nullptr) return nullptr;
  const Value* found = member(*v, key);
  return (found != nullptr && found->is_array()) ? found : nullptr;
}

std::optional<float> finite_or_null(const Value* obj, std::string_view key) {
  if (obj == nullptr) return std::nullopt;
  const Value* v = member(*obj, key);
  if (v == nullptr || !v->is_number()) return std::nullopt;
  double number = v->as_double();
  if (!std::isfinite(number)) return std::nullopt;
  return static_cast<float>(number);
}

float finite_or(const Value* obj, std::string_view key, float fallback) {
  return finite_or_null(obj, key).value_or(fallback);
}

float positive_or(const Value* obj, std::string_view key, float fallback) {
  auto v = finite_or_null(obj, key);
  return (v && *v > 0.0f) ? *v : fallback;
}

std::optional<float> positive_or_null(const Value* obj, std::string_view key) {
  auto v = finite_or_null(obj, key);
  return (v && *v > 0.0f) ? v : std::nullopt;
}

std::optional<std::string> text_or_null(const Value* obj, std::string_view key) {
  if (obj == nullptr) return std::nullopt;
  const Value* v = member(*obj, key);
  if (v == nullptr || !v->is_string()) return std::nullopt;
  const std::string text = fz::to_std(v->as_string());
  bool blank = std::all_of(text.begin(), text.end(),
                           [](unsigned char c) { return std::isspace(c) != 0; });
  if (blank) return std::nullopt;
  return text;
}

std::int64_t to_long(double number) {
  if (number >= 9.2e18) return INT64_MAX;
  if (number <= -9.2e18) return INT64_MIN;
  return static_cast<std::int64_t>(number);
}

std::int64_t long_num(const Value* obj, std::string_view key, std::int64_t fallback) {
  if (obj == nullptr) return fallback;
  const Value* v = member(*obj, key);
  if (v == nullptr || !v->is_number()) return fallback;
  double number = v->as_double();
  if (!std::isfinite(number)) return fallback;
  return to_long(number);
}

int int_num(const Value* obj, std::string_view key, int fallback) {
  if (obj == nullptr) return fallback;
  const Value* v = member(*obj, key);
  if (v == nullptr || !v->is_number()) return fallback;
  double number = v->as_double();
  if (!std::isfinite(number)) return fallback;
  if (number >= 2147483647.0) return INT32_MAX;
  if (number <= -2147483648.0) return INT32_MIN;
  return static_cast<int>(number);
}

std::int64_t at_least(std::int64_t v, std::int64_t lo) { return v < lo ? lo : v; }

std::optional<std::string> shape_name(const Value* obj, std::string_view key) {
  if (obj == nullptr) return std::nullopt;
  const Value* v = member(*obj, key);
  if (v == nullptr || !v->is_string() || !known_shape(fz::to_std(v->as_string()))) return std::nullopt;
  return fz::to_std(v->as_string());
}

std::optional<std::string> fill_from(const Value* obj) {
  if (obj == nullptr) return std::nullopt;
  const Value* v = member(*obj, "fillFrom");
  if (v != nullptr && v->is_string() && (v->as_string() == "top" || v->as_string() == "bottom")) {
    return fz::to_std(v->as_string());
  }
  return std::nullopt;
}

std::optional<std::string> hex_member(const Value* obj, std::string_view key) {
  if (obj == nullptr) return std::nullopt;
  const Value* v = member(*obj, key);
  if (v == nullptr || !v->is_string() || !is_hex_color(v->as_string())) return std::nullopt;
  return fz::to_std(v->as_string());
}

using Names = std::map<std::string, std::string>;
using Springs = std::map<std::string, TransitionSpec>;

TransitionSpec read_transition(const Value& obj, const TransitionSpec& fallback, const Names& easing,
                               const Springs& springs) {
  std::string type;
  if (const Value* t = member(obj, "type"); t != nullptr && t->is_string()) {
    type = fz::to_std(t->as_string());
    // trim
    auto b = type.find_first_not_of(" \t\r\n");
    auto e = type.find_last_not_of(" \t\r\n");
    type = b == std::string::npos ? std::string() : type.substr(b, e - b + 1);
  }
  std::optional<std::string> token = text_or_null(&obj, "token");
  const TransitionSpec* named = nullptr;
  if (token) {
    auto it = springs.find(*token);
    if (it != springs.end()) named = &it->second;
  }
  if (type == "tween") {
    std::string name = "linear";
    if (const Value* e = member(obj, "easing"); e != nullptr && e->is_string()) {
      name = fz::to_std(e->as_string());
    }
    bool blank = std::all_of(name.begin(), name.end(),
                             [](unsigned char c) { return std::isspace(c) != 0; });
    if (blank) name = "linear";
    auto it = easing.find(name);
    const std::string& curve = it != easing.end() ? it->second : name;
    TransitionSpec out = TransitionSpec::tween(
        at_least(long_num(&obj, "durationMs", fallback.duration_ms), 0), Ease::parse(curve));
    out.stiffness = fallback.stiffness;
    out.damping = fallback.damping;
    return out;
  }
  if (type == "swap") {
    return TransitionSpec::swap(finite_or(&obj, "viaSquashY", fallback.via_squash_y),
                                at_least(long_num(&obj, "halfMs", fallback.half_ms), 1));
  }
  if (type == "spring" || named != nullptr) {
    float stiffness = member(obj, "stiffness") != nullptr
                          ? positive_or(&obj, "stiffness", fallback.stiffness)
                          : (named != nullptr ? named->stiffness : fallback.stiffness);
    float damping = member(obj, "damping") != nullptr
                        ? positive_or(&obj, "damping", fallback.damping)
                        : (named != nullptr ? named->damping : fallback.damping);
    return TransitionSpec::spring(stiffness, damping);
  }
  return fallback;
}

EyeSpec read_eye(const Value& obj, const EyeSpec& base) {
  EyeSpec out = base;
  out.shape = shape_name(&obj, "shape").value_or(base.shape);
  out.w = positive_or(&obj, "w", base.w);
  out.h = positive_or(&obj, "h", base.h);
  out.radius = finite_or(&obj, "radius", base.radius);
  out.rotation = finite_or(&obj, "rotation", base.rotation);
  out.offset_x = finite_or(&obj, "offsetX", base.offset_x);
  out.offset_y = finite_or(&obj, "offsetY", base.offset_y);
  out.fill = finite_or(&obj, "fill", base.fill);
  out.fill_from = fill_from(&obj).value_or(base.fill_from);
  out.fill_cut = finite_or(&obj, "fillCut", base.fill_cut);
  float outline = finite_or(&obj, "outline", base.outline);
  out.outline = outline < 0.0f ? base.outline : outline;
  out.squash_x = positive_or(&obj, "squashX", base.squash_x);
  out.squash_y = positive_or(&obj, "squashY", base.squash_y);
  out.color = hex_member(&obj, "color").value_or(base.color);
  return out;
}

PairSpec read_pair(const Value& obj, const PairSpec& base) {
  PairSpec out = base;
  out.pair_x = finite_or(&obj, "pairX", base.pair_x);
  out.pair_y = finite_or(&obj, "pairY", base.pair_y);
  auto non_negative = [&](const char* key, float fallback) {
    float v = finite_or(&obj, key, fallback);
    return v < 0.0f ? fallback : v;
  };
  out.spacing = non_negative("spacing", base.spacing);
  out.bounds_inset = non_negative("boundsInset", base.bounds_inset);
  out.peek_overflow = non_negative("peekOverflow", base.peek_overflow);
  out.wander_speed = non_negative("wanderSpeed", base.wander_speed);
  out.pair_scale = positive_or(&obj, "pairScale", base.pair_scale);
  return out;
}

EyeOverride read_override(const Value& obj) {
  EyeOverride out;
  out.shape = shape_name(&obj, "shape");
  out.w = positive_or_null(&obj, "w");
  out.h = positive_or_null(&obj, "h");
  out.radius = finite_or_null(&obj, "radius");
  out.rotation = finite_or_null(&obj, "rotation");
  out.offset_x = finite_or_null(&obj, "offsetX");
  out.offset_y = finite_or_null(&obj, "offsetY");
  out.fill = finite_or_null(&obj, "fill");
  out.fill_from = fill_from(&obj);
  out.fill_cut = finite_or_null(&obj, "fillCut");
  if (auto o = finite_or_null(&obj, "outline"); o && *o >= 0.0f) out.outline = o;
  out.squash_x = positive_or_null(&obj, "squashX");
  out.squash_y = positive_or_null(&obj, "squashY");
  out.color = hex_member(&obj, "color");
  return out;
}

PresetSpec read_preset(const Value& obj) {
  PresetSpec out;
  if (const Value* l = obj_member(&obj, "left")) out.left = read_override(*l);
  if (const Value* r = obj_member(&obj, "right")) out.right = read_override(*r);
  const Value* pair = obj_member(&obj, "pair");
  out.pair.pair_x = finite_or_null(pair, "pairX");
  out.pair.pair_y = finite_or_null(pair, "pairY");
  if (auto s = finite_or_null(pair, "spacing"); s && *s >= 0.0f) out.pair.spacing = s;
  out.tile = text_or_null(&obj, "tile");
  out.companion = text_or_null(&obj, "companion");
  out.clock_mode = text_or_null(&obj, "clockMode");
  out.return_ms = at_least(long_num(&obj, "returnMs", 0), 0);
  return out;
}

std::map<std::string, PresetSpec> read_presets(const Value* obj) {
  std::map<std::string, PresetSpec> out;
  if (obj == nullptr) return out;
  for (const auto& m : obj->members()) {
    if (m.second.is_object()) out[to_std(m.first)] = read_preset(m.second);
  }
  return out;
}

std::map<std::string, TransitionSpec> read_param_transitions(
    const Value* obj, const std::map<std::string, TransitionSpec>& base, const Names& easing,
    const Springs& springs) {
  if (obj == nullptr) return base;
  auto out = base;
  for (const auto& m : obj->members()) {
    if (!m.second.is_object()) continue;
    auto it = base.find(to_std(m.first));
    TransitionSpec fallback = it != base.end() ? it->second : TransitionSpec::spring(220, 22);
    out[to_std(m.first)] = read_transition(m.second, fallback, easing, springs);
  }
  return out;
}

std::map<std::string, std::map<std::string, TransitionSpec>> read_preset_transitions(
    const Value* obj, const std::map<std::string, TransitionSpec>& params,
    const TransitionSpec& fallback, const Names& easing, const Springs& springs) {
  std::map<std::string, std::map<std::string, TransitionSpec>> out;
  if (obj == nullptr) return out;
  for (const auto& preset : obj->members()) {
    if (!preset.second.is_object()) continue;
    std::map<std::string, TransitionSpec> named;
    for (const auto& m : preset.second.members()) {
      if (!m.second.is_object()) continue;
      auto it = params.find(to_std(m.first));
      named[to_std(m.first)] = read_transition(m.second, it != params.end() ? it->second : fallback,
                                       easing, springs);
    }
    out[to_std(preset.first)] = std::move(named);
  }
  return out;
}

std::vector<Keyframe> read_keys(const Value& array) {
  std::vector<Keyframe> keys;
  for (const Value& item : array.items()) {
    if (!item.is_object()) continue;
    Keyframe key;
    key.t_ms = at_least(long_num(&item, "t_ms", 0), 0);
    key.preset = text_or_null(&item, "preset");
    if (const Value* params = obj_member(&item, "params")) {
      for (const auto& m : params->members()) {
        if (m.second.is_number() && std::isfinite(m.second.as_double())) {
          key.params[to_std(m.first)] = static_cast<float>(m.second.as_double());
        }
      }
    }
    if (const Value* l = obj_member(&item, "left")) key.left = read_override(*l);
    if (const Value* r = obj_member(&item, "right")) key.right = read_override(*r);
    key.clock_mode = text_or_null(&item, "clockMode");
    key.tile = text_or_null(&item, "tile");
    const Value* zz = member(item, "zz");
    key.zz = zz != nullptr && zz->is_bool() && zz->as_bool();
    keys.push_back(std::move(key));
  }
  std::stable_sort(keys.begin(), keys.end(),
                   [](const Keyframe& a, const Keyframe& b) { return a.t_ms < b.t_ms; });
  return keys;
}

std::optional<SequenceSpec> read_sequence(const Value& value) {
  SequenceSpec spec;
  if (value.is_array()) {
    spec.keys = read_keys(value);
    return spec;
  }
  if (!value.is_object()) return std::nullopt;
  if (const Value* keys = arr_member(&value, "keys")) spec.keys = read_keys(*keys);
  const Value* loop = member(value, "loop");
  spec.loop = loop != nullptr && loop->is_bool() && loop->as_bool();
  spec.period_ms = at_least(long_num(&value, "periodMs", 0), 0);
  spec.max_ms = at_least(long_num(&value, "maxMs", 0), 0);
  spec.preset = text_or_null(&value, "preset");
  spec.clock_mode = text_or_null(&value, "clockMode");
  spec.return_ms = at_least(long_num(&value, "returnMs", 0), 0);
  return spec;
}

Names read_ease_tokens(const Value* obj) {
  Names out;
  if (obj == nullptr) return out;
  for (const auto& m : obj->members()) {
    if (auto text = text_or_null(obj, m.first)) out[to_std(m.first)] = *text;
  }
  return out;
}

Springs read_springs(const Value* obj, const Names& easing) {
  Springs out;
  if (obj == nullptr) return out;
  for (const auto& m : obj->members()) {
    if (!m.second.is_object()) continue;
    out[to_std(m.first)] = read_transition(m.second, settle(), easing, Springs());
  }
  return out;
}

std::optional<float> finite_at(const Value* array, std::size_t index) {
  if (array == nullptr || index >= array->items().size()) return std::nullopt;
  const Value& v = array->items()[index];
  if (!v.is_number() || !std::isfinite(v.as_double())) return std::nullopt;
  return static_cast<float>(v.as_double());
}

std::map<std::string, HabitatLayout> read_layouts(const Value* obj,
                                                  const std::map<std::string, HabitatLayout>& base) {
  if (obj == nullptr) return base;
  auto out = base;
  for (const auto& m : obj->members()) {
    if (!m.second.is_object()) continue;
    auto it = base.find(to_std(m.first));
    HabitatLayout fallback = it != base.end() ? it->second : base.at("small");
    const Value* clock = obj_member(&m.second, "clock");
    const Value* pair = obj_member(&m.second, "pair");
    const Value* wander = obj_member(&m.second, "wander");
    const Value* wx = arr_member(wander, "pairX");
    const Value* wy = arr_member(wander, "pairY");
    HabitatLayout l = fallback;
    l.clock_scale = finite_or(clock, "clockScale", fallback.clock_scale);
    l.clock_opacity = finite_or(clock, "clockOpacity", fallback.clock_opacity);
    l.pair_x = finite_or(pair, "pairX", fallback.pair_x);
    l.pair_y = finite_or(pair, "pairY", fallback.pair_y);
    l.pair_scale = positive_or(pair, "pairScale", fallback.pair_scale);
    if (auto v = finite_at(wx, 0)) l.wander_x0 = v;
    if (auto v = finite_at(wx, 1)) l.wander_x1 = v;
    if (auto v = finite_at(wy, 0)) l.wander_y0 = v;
    if (auto v = finite_at(wy, 1)) l.wander_y1 = v;
    out[to_std(m.first)] = l;
  }
  return out;
}

HabitatSpec read_habitat(const Value* rig) {
  HabitatSpec base = HabitatSpec::fallback();
  const Value* habitat = obj_member(rig, "habitat");
  if (habitat == nullptr) return base;
  const Value* box = obj_member(habitat, "4x2");
  const Value* clock = obj_member(rig, "clock");
  const Value* anchor = obj_member(clock, "anchor");
  HabitatSpec out = base;
  out.ref_w = positive_or(box, "w", base.ref_w);
  out.ref_h = positive_or(box, "h", base.ref_h);
  out.anchor_x = finite_or(anchor, "x", base.anchor_x);
  out.anchor_y = finite_or(anchor, "y", base.anchor_y);
  out.base_px = positive_or(clock, "baseSizePx", base.base_px);
  out.layouts = read_layouts(obj_member(habitat, "layouts"), base.layouts);
  return out;
}

SleepZz read_sleep_zz(const Value* obj, const SleepZz& base) {
  if (obj == nullptr) return base;
  SleepZz out = base;
  const Value* size = arr_member(obj, "size");
  auto size_at = [&](std::size_t i, float fallback) {
    auto v = finite_at(size, i);
    return (v && *v > 0.0f) ? *v : fallback;
  };
  out.count = std::max(int_num(obj, "count", base.count), 0);
  out.stagger_ms = at_least(long_num(obj, "staggerMs", base.stagger_ms), 0);
  out.period_ms = at_least(long_num(obj, "periodMs", base.period_ms), 1);
  out.drift_dx = finite_or(obj, "driftDx", base.drift_dx);
  out.rise_dy = finite_or(obj, "riseDy", base.rise_dy);
  out.size_from = size_at(0, base.size_from);
  out.size_to = size_at(1, base.size_to);
  out.fade_in = std::min(std::max(finite_or(obj, "fadeIn", base.fade_in), 0.0f), 1.0f);
  out.fade_out_from = std::min(std::max(finite_or(obj, "fadeOutFrom", base.fade_out_from), 0.0f), 1.0f);
  if (auto easing = text_or_null(obj, "easing")) out.ease = Ease::parse(*easing);
  return out;
}

std::map<std::string, std::string> read_clock_modes(const Value* rig) {
  auto out = default_modes_by_state();
  const Value* obj = obj_member(obj_member(rig, "clock"), "clockModeByState");
  if (obj == nullptr) return out;
  for (const auto& m : obj->members()) {
    if (auto mode = text_or_null(obj, m.first)) out[to_std(m.first)] = *mode;
  }
  return out;
}

ClockMove read_clock_move(const Value& obj, const ClockMove& base, const Names& easing,
                          const Springs& springs) {
  ClockMove out = base;
  if (const Value* s = obj_member(&obj, "clockScale")) out.scale = read_transition(*s, base.scale, easing, springs);
  if (const Value* o = obj_member(&obj, "clockOpacity")) out.opacity = read_transition(*o, base.opacity, easing, springs);
  if (member(obj, "delayMs") != nullptr) {
    out.clock_delay_ms = at_least(long_num(&obj, "delayMs", base.clock_delay_ms), 0);
  }
  if (member(obj, "pairDelayMs") != nullptr) {
    out.pair_delay_ms = at_least(long_num(&obj, "pairDelayMs", base.pair_delay_ms), 0);
  }
  return out;
}

std::map<std::string, ClockMove> read_clock_moves(const Value* obj, const Names& easing,
                                                  const Springs& springs,
                                                  const std::map<std::string, ClockMove>& base) {
  if (obj == nullptr) return base;
  auto out = base;
  for (const auto& m : obj->members()) {
    if (!m.second.is_object()) continue;
    auto it = base.find(to_std(m.first));
    if (it == base.end()) it = base.find("default");
    ClockMove fallback = it != base.end() ? it->second : ClockMove();
    out[to_std(m.first)] = read_clock_move(m.second, fallback, easing, springs);
  }
  return out;
}

std::vector<std::string> read_names(const Value* array, bool& present) {
  std::vector<std::string> names;
  present = array != nullptr;
  if (array == nullptr) return names;
  for (const Value& v : array->items()) {
    if (!v.is_string()) continue;
    const std::string s = fz::to_std(v.as_string());
    bool blank = std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c) != 0; });
    if (!blank) names.push_back(s);
  }
  return names;
}

AssistantMotion read(const Value& root) {
  AssistantMotion base = default_motion();
  const Value* rig = obj_member(&root, "rig");
  const Value* eye_obj = obj_member(rig, "eye");
  const Value* pair_obj = obj_member(rig, "pair");
  const Value* ratio = obj_member(rig, "ratio");
  const Value* transitions = obj_member(&root, "transitions");
  const Value* idle = obj_member(&root, "idle");
  Names easing = read_ease_tokens(obj_member(&root, "easing"));
  Springs springs = read_springs(obj_member(&root, "springs"), easing);
  const Value* runtime = obj_member(&root, "runtime");

  AssistantMotion out = base;
  out.version = int_num(&root, "version", base.version);
  if (eye_obj != nullptr) out.eye = read_eye(*eye_obj, base.eye);
  if (pair_obj != nullptr) out.pair = read_pair(*pair_obj, base.pair);
  // shapes: known names only, no repeats; an empty result keeps the default
  if (const Value* shapes = arr_member(rig, "shapes")) {
    std::vector<std::string> names;
    for (const Value& v : shapes->items()) {
      if (v.is_string() && known_shape(fz::to_std(v.as_string())) &&
          std::find(names.begin(), names.end(), fz::to_std(v.as_string())) == names.end()) {
        names.push_back(fz::to_std(v.as_string()));
      }
    }
    if (!names.empty()) out.shapes = names;
  }
  out.ratio_default = finite_or(ratio, "default", base.ratio_default);
  out.ratio_exaggerated = finite_or(ratio, "exaggerated", base.ratio_exaggerated);
  bool present = false;
  auto exaggerated = read_names(arr_member(ratio, "exaggeratedFor"), present);
  if (present) out.exaggerated_for = exaggerated;

  // sizes
  if (const Value* sizes = obj_member(rig, "sizes")) {
    for (const auto& m : sizes->members()) {
      if (!m.second.is_object()) continue;
      auto it = base.sizes.find(to_std(m.first));
      SizeSpec fallback = it != base.sizes.end() ? it->second : SizeSpec{34, 95};
      out.sizes[to_std(m.first)] = {positive_or(&m.second, "w", fallback.w), positive_or(&m.second, "h", fallback.h)};
    }
  }
  // tile states
  if (const Value* tiles = obj_member(rig, "tileStates")) {
    for (const auto& m : tiles->members()) {
      if (!m.second.is_object()) continue;
      auto it = out.tile_states.find(to_std(m.first));
      TileStateSpec fallback = it != out.tile_states.end() ? it->second : out.tile_states.at("default");
      TileStateSpec spec;
      auto label = m.second.find("label");
      spec.label = (label != nullptr && label->is_string() && !label->as_string().empty()) ? fz::to_std(label->as_string()) : fallback.label;
      spec.day_bg = hex_member(&m.second, "dayBg").value_or(fallback.day_bg);
      spec.day_eyes = hex_member(&m.second, "dayEyes").value_or(fallback.day_eyes);
      spec.night_bg = hex_member(&m.second, "nightBg").value_or(fallback.night_bg);
      spec.night_eyes = hex_member(&m.second, "nightEyes").value_or(fallback.night_eyes);
      out.tile_states[to_std(m.first)] = spec;
    }
  }
  out.presets = read_presets(obj_member(&root, "presets"));
  if (const Value* d = obj_member(transitions, "default")) {
    out.default_transition = read_transition(*d, base.default_transition, easing, springs);
  }
  out.param_transitions = read_param_transitions(obj_member(transitions, "params"), base.param_transitions, easing, springs);
  out.preset_transitions = read_preset_transitions(obj_member(transitions, "presets"), out.param_transitions, out.default_transition, easing, springs);

  if (const Value* b = obj_member(idle, "blink")) {
    BlinkSpec s = base.blink;
    s.interval_min_ms = at_least(long_num(b, "intervalMinMs", s.interval_min_ms), 0);
    s.interval_max_ms = at_least(long_num(b, "intervalMaxMs", s.interval_max_ms), 0);
    s.duration_ms = at_least(long_num(b, "durationMs", s.duration_ms), 0);
    s.close_ms = at_least(long_num(b, "closeMs", s.close_ms), 0);
    s.hold_ms = at_least(long_num(b, "holdMs", s.hold_ms), 0);
    s.open_ms = at_least(long_num(b, "openMs", s.open_ms), 0);
    s.double_chance = std::min(std::max(finite_or(b, "doubleChance", s.double_chance), 0.0f), 1.0f);
    out.blink = s;
  }
  if (const Value* s = obj_member(idle, "saccade")) {
    SaccadeSpec spec = base.saccade;
    spec.interval_min_ms = at_least(long_num(s, "intervalMinMs", spec.interval_min_ms), 0);
    spec.interval_max_ms = at_least(long_num(s, "intervalMaxMs", spec.interval_max_ms), 0);
    float ax = finite_or(s, "amplitudeX", spec.amplitude_x);
    spec.amplitude_x = ax < 0.0f ? base.saccade.amplitude_x : ax;
    float ay = finite_or(s, "amplitudeY", spec.amplitude_y);
    spec.amplitude_y = ay < 0.0f ? base.saccade.amplitude_y : ay;
    spec.rotation_deg = finite_or(s, "rotationDeg", spec.rotation_deg);
    out.saccade = spec;
  }
  if (const Value* w = obj_member(idle, "wander")) {
    WanderSpec spec = base.wander;
    spec.retarget_min_ms = at_least(long_num(w, "retargetMinMs", spec.retarget_min_ms), 0);
    spec.retarget_max_ms = at_least(long_num(w, "retargetMaxMs", spec.retarget_max_ms), 0);
    spec.pause_min_ms = at_least(long_num(w, "pauseMinMs", spec.pause_min_ms), 0);
    spec.pause_max_ms = at_least(long_num(w, "pauseMaxMs", spec.pause_max_ms), 0);
    out.wander = spec;
  }
  if (const Value* b = obj_member(idle, "breathNight")) {
    BreathSpec spec = base.breath;
    const Value* values = arr_member(b, "squashY");
    spec.from = finite_at(values, 0).value_or(base.breath.from);
    spec.to = finite_at(values, 1).value_or(base.breath.to);
    spec.period_ms = at_least(long_num(b, "periodMs", base.breath.period_ms), 1);
    out.breath = spec;
  }
  if (const Value* f = obj_member(idle, "fps")) {
    out.fps.loops = std::max(int_num(f, "loops", base.fps.loops), 1);
    out.fps.gestures = std::max(int_num(f, "gestures", base.fps.gestures), 1);
  }
  if (const Value* sequences = obj_member(&root, "sequences")) {
    for (const auto& m : sequences->members()) {
      if (auto spec = read_sequence(m.second)) out.sequences[to_std(m.first)] = std::move(*spec);
    }
  }
  out.habitat = read_habitat(rig);
  out.clock_moves = read_clock_moves(obj_member(transitions, "clock"), easing, springs, base.clock_moves);
  out.clock_mode_by_state = read_clock_modes(rig);
  out.sleep_zz = read_sleep_zz(obj_member(obj_member(&root, "sleep"), "zz"), base.sleep_zz);
  if (runtime != nullptr) {
    out.min_pose_hold_ms = at_least(long_num(runtime, "minPoseHoldMs", base.min_pose_hold_ms), 0);
  }
  out.recovered = false;
  return out;
}

}  // namespace

// ---- public ----

HabitatSpec HabitatSpec::fallback() {
  HabitatSpec spec;
  spec.layouts["small"] = layout_of(1, 1, 0.55f, 0.45f, 1, std::array<float, 4>{0.32f, 0.86f, 0.3f, 0.55f});
  spec.layouts["large"] = layout_of(4, 0.9f, 0.88f, 0.2f, 0.7f);
  spec.layouts["hidden"] = layout_of(0, 1, 0.5f, 0.5f, 1);
  return spec;
}

const HabitatLayout& HabitatSpec::layout(const std::string& name) const {
  auto it = layouts.find(name);
  return it != layouts.end() ? it->second : layouts.at("small");
}

const TransitionSpec& AssistantMotion::transition(const std::string& param,
                                                  const std::string* preset) const {
  if (preset != nullptr) {
    auto outer = preset_transitions.find(*preset);
    if (outer != preset_transitions.end()) {
      auto inner = outer->second.find(param);
      if (inner != outer->second.end()) return inner->second;
    }
  }
  auto it = param_transitions.find(param);
  return it != param_transitions.end() ? it->second : default_transition;
}

const TransitionSpec& AssistantMotion::shape_transition() const {
  static const TransitionSpec kSwap = TransitionSpec::swap(0.2f, 80);
  auto it = param_transitions.find("shape");
  return it != param_transitions.end() ? it->second : kSwap;
}

const TileStateSpec& AssistantMotion::tile(const std::string& name) const {
  auto it = tile_states.find(name);
  if (it != tile_states.end()) return it->second;
  it = tile_states.find("default");
  if (it != tile_states.end()) return it->second;
  static const TileStateSpec kDefault = default_tiles().at("default");
  return kDefault;
}

AssistantMotion default_motion(bool recovered) {
  AssistantMotion m;
  m.shapes.assign(std::begin(kShapes), std::end(kShapes));
  m.exaggerated_for = {"ueberrascht", "aufgeregt", "alarm"};
  m.sizes = {{"2x2", {34, 95}}, {"2x1", {19, 53}}, {"fullscreen", {82, 230}}};
  m.tile_states = default_tiles();
  m.default_transition = TransitionSpec::spring(220, 22);
  m.param_transitions = default_params();
  m.habitat = HabitatSpec::fallback();
  m.clock_moves = default_clock_moves();
  m.clock_mode_by_state = default_modes_by_state();
  m.recovered = recovered;
  return m;
}

AssistantMotion load_motion(std::string_view text) {
  json::ParseResult doc = json::parse(text);
  if (!doc.ok || !doc.value.is_object()) return default_motion(true);
  return read(doc.value);
}

bool is_hex_color(std::string_view hex) {
  if (hex.empty() || hex[0] != '#') return false;
  std::size_t n = hex.size() - 1;
  if (n != 6 && n != 8) return false;
  for (std::size_t i = 1; i < hex.size(); ++i) {
    char c = hex[i];
    bool digit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (!digit) return false;
  }
  return true;
}

std::uint32_t hex_to_argb(std::string_view hex, std::uint32_t fallback) {
  if (!is_hex_color(hex)) return fallback;
  std::uint32_t acc = 0;
  for (std::size_t i = 1; i < hex.size(); ++i) {
    char c = hex[i];
    std::uint32_t digit = c <= '9' ? static_cast<std::uint32_t>(c - '0')
                                   : static_cast<std::uint32_t>((c | 0x20) - 'a' + 10);
    acc = (acc << 4) | digit;
  }
  return hex.size() == 7 ? (0xFF000000u | acc) : acc;
}

std::optional<ZzFrame> sleep_zz_frame(const SleepZz& spec, std::int64_t start_ms, std::int64_t now,
                                      int index) {
  if (spec.count <= 0 || spec.period_ms <= 0 || index < 0 || index >= spec.count) {
    return std::nullopt;
  }
  std::int64_t elapsed = now - start_ms - index * spec.stagger_ms;
  if (elapsed < 0) return std::nullopt;
  float unit = static_cast<float>(elapsed % spec.period_ms) / static_cast<float>(spec.period_ms);
  float eased = std::min(std::max(spec.ease(unit), 0.0f), 1.0f);
  float opacity;
  if (unit < spec.fade_in) {
    opacity = spec.fade_in <= 0.0f ? 1.0f : unit / spec.fade_in;
  } else if (unit < spec.fade_out_from) {
    opacity = 1.0f;
  } else {
    float span = std::max(1.0f - spec.fade_out_from, 0.001f);
    opacity = std::min(std::max(1.0f - (unit - spec.fade_out_from) / span, 0.0f), 1.0f);
  }
  ZzFrame frame;
  frame.dx = spec.drift_dx * eased;
  frame.dy = spec.rise_dy * eased;
  frame.size = spec.size_from + (spec.size_to - spec.size_from) * eased;
  frame.opacity = std::min(std::max(opacity, 0.0f), 1.0f);
  return frame;
}

}  // namespace fz::motion
