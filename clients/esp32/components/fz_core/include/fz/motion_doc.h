// The authored assistant: `design/motion/assistant-motion.json` as typed data, with the rig
// defaults a missing or nonsense field falls back to. Ported from MotionDoc.kt and MotionLoader.kt.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fz/motion_primitives.h"

namespace fz::motion {

// Fixed integration and the shortest pose a 20 fps panel can still show.
struct RigTiming {
  static constexpr int kSubstepsPerSec = 120;
  static constexpr float kSubstepSec = 1.0f / kSubstepsPerSec;
  static constexpr double kSubstepMs = 1000.0 / kSubstepsPerSec;
  static constexpr std::int64_t kDtCapMs = 100;
  static constexpr std::int64_t kMinPoseHoldMs = 60;
};

// Authored eye, in dp and degrees. A preset stores only the fields it changes.
struct EyeSpec {
  std::string shape = "pill";
  float w = 34, h = 95, radius = 1, rotation = 0, offset_x = 0, offset_y = 0;
  float fill = 1;
  std::string fill_from = "bottom";
  float fill_cut = 0, outline = 0, squash_x = 1, squash_y = 1;
  std::string color = "#12151c";
};

struct EyeOverride {
  std::optional<std::string> shape;
  std::optional<float> w, h, radius, rotation, offset_x, offset_y, fill;
  std::optional<std::string> fill_from;
  std::optional<float> fill_cut, outline, squash_x, squash_y;
  std::optional<std::string> color;
};

struct PairSpec {
  float pair_x = 0.5f, pair_y = 0.56f, spacing = 0.5f, bounds_inset = 16, peek_overflow = 0.6f,
        wander_speed = 12, pair_scale = 1;
};

struct PairOverride {
  std::optional<float> pair_x, pair_y, spacing;
  bool locks_position() const { return pair_x.has_value() || pair_y.has_value(); }
};

struct SizeSpec {
  float w = 34, h = 95;
};

struct TileStateSpec {
  std::string label, day_bg, day_eyes, night_bg, night_eyes;
};

struct PresetSpec {
  EyeOverride left, right;
  PairOverride pair;
  std::optional<std::string> tile, companion;
  // Layout name from `habitat.layouts`: small, large, or hidden.
  std::optional<std::string> clock_mode;
  // How long a state a cue from the hub set lasts before the assistant is neutral again; 0 until the
  // next cue.
  std::int64_t return_ms = 0;
};

struct Keyframe {
  std::int64_t t_ms = 0;
  std::optional<std::string> preset;
  std::map<std::string, float> params;
  EyeOverride left, right;
  std::optional<std::string> clock_mode, tile;
  bool zz = false;
};

struct SequenceSpec {
  std::vector<Keyframe> keys;
  bool loop = false;
  std::int64_t period_ms = 0, max_ms = 0;
  std::optional<std::string> preset, clock_mode;
  std::int64_t return_ms = 0;  // as for a preset: a looping sequence a cue started ends after this
};

struct BlinkSpec {
  std::int64_t interval_min_ms = 3000, interval_max_ms = 7000, duration_ms = 180, close_ms = 60,
               hold_ms = 60, open_ms = 80;
  float double_chance = 0.15f;
};

struct SaccadeSpec {
  std::int64_t interval_min_ms = 1500, interval_max_ms = 4000;
  float amplitude_x = 10, amplitude_y = 5, rotation_deg = 6;
};

struct WanderSpec {
  std::int64_t retarget_min_ms = 4000, retarget_max_ms = 8000, pause_min_ms = 2000,
               pause_max_ms = 5000;
};

struct BreathSpec {
  float from = 1, to = 0.97f;
  std::int64_t period_ms = 4000;
};

struct FpsSpec {
  int loops = 30, gestures = 60;
};

// Clock scale at the fixed bottom-left anchor. The digits never translate.
struct HabitatLayout {
  float clock_scale = 1, clock_opacity = 1, pair_x = 0.5f, pair_y = 0.5f, pair_scale = 1;
  std::optional<float> wander_x0, wander_x1, wander_y0, wander_y1;
};

struct HabitatSpec {
  float ref_w = 760, ref_h = 368, anchor_x = 24, anchor_y = 344, base_px = 40;
  std::map<std::string, HabitatLayout> layouts;

  static HabitatSpec fallback();
  const HabitatLayout& layout(const std::string& name) const;
};

// Three staggered z glyphs. Opacity, position, and size only.
struct SleepZz {
  int count = 3;
  std::int64_t stagger_ms = 800, period_ms = 2400;
  float drift_dx = 96, rise_dy = -64, size_from = 18, size_to = 28, fade_in = 0.15f,
        fade_out_from = 0.6f, anchor_dx = -40, anchor_dy = 36;
  Ease ease = Ease::bezier(0.2, 0, 0.4, 1);
};

struct ZzFrame {
  float dx, dy, size, opacity;
};

// nullopt before the glyph's turn, past `count`, or for a spec that cannot run.
std::optional<ZzFrame> sleep_zz_frame(const SleepZz& spec, std::int64_t start_ms, std::int64_t now,
                                      int index);

// Scale tween between two clock modes. The anchor stays put.
struct ClockMove {
  std::int64_t clock_delay_ms = 0, pair_delay_ms = 0;
  TransitionSpec scale = TransitionSpec::spring(220.0f, 26.0f);
  TransitionSpec opacity = TransitionSpec::spring(220.0f, 26.0f);
};

struct AssistantMotion {
  int version = 1;
  EyeSpec eye;
  std::vector<std::string> shapes;
  float ratio_default = 2.8f, ratio_exaggerated = 3.2f;
  std::vector<std::string> exaggerated_for;
  PairSpec pair;
  std::map<std::string, SizeSpec> sizes;
  std::map<std::string, TileStateSpec> tile_states;
  std::map<std::string, PresetSpec> presets;
  TransitionSpec default_transition;
  std::map<std::string, TransitionSpec> param_transitions;
  std::map<std::string, std::map<std::string, TransitionSpec>> preset_transitions;
  BlinkSpec blink;
  SaccadeSpec saccade;
  WanderSpec wander;
  BreathSpec breath;
  FpsSpec fps;
  std::map<std::string, SequenceSpec> sequences;
  HabitatSpec habitat;
  std::map<std::string, ClockMove> clock_moves;
  std::map<std::string, std::string> clock_mode_by_state;
  SleepZz sleep_zz;
  std::int64_t min_pose_hold_ms = RigTiming::kMinPoseHoldMs;
  // The text was empty or not JSON: this is the built-in rig.
  bool recovered = false;

  // The transition for a rig parameter, with the preset's override first.
  const TransitionSpec& transition(const std::string& param, const std::string* preset) const;
  const TransitionSpec& shape_transition() const;
  const TileStateSpec& tile(const std::string& name) const;
};

// The rig a document falls back to.
AssistantMotion default_motion(bool recovered = false);

// Read `assistant-motion.json`. A missing or nonsense field keeps the rig default. A text that
// is not JSON at all returns the full default rig with `recovered` set.
AssistantMotion load_motion(std::string_view text);

// "#RRGGBB" or "#AARRGGBB" as 0xAARRGGBB, or `fallback`.
std::uint32_t hex_to_argb(std::string_view hex, std::uint32_t fallback = 0xFF12151Cu);
bool is_hex_color(std::string_view hex);

}  // namespace fz::motion
