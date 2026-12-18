// The loader tests of MotionTests.kt (MotionLoaderTest), against the C++ loader.
#include <algorithm>
#include <cmath>

#include "doctest.h"
#include "fz/motion_doc.h"
#include "support.h"

using namespace fz::motion;

namespace {
AssistantMotion bundled() {
  return load_motion(support::read(support::repo("design/motion/assistant-motion.json")));
}
}  // namespace

TEST_CASE("loader: the bundled rig") {
  AssistantMotion doc = bundled();
  CHECK_FALSE(doc.recovered);
  CHECK(doc.version == 6);
  CHECK(doc.eye.shape == "pill");
  CHECK(doc.eye.w == doctest::Approx(34));
  CHECK(doc.eye.h == doctest::Approx(95));
  CHECK(doc.eye.fill_from == "bottom");
  CHECK(doc.pair.pair_x == doctest::Approx(0.5));
  CHECK(doc.pair.pair_y == doctest::Approx(0.56));
  CHECK(doc.pair.wander_speed == doctest::Approx(12));
  CHECK(doc.ratio_default == doctest::Approx(2.8));
  CHECK(doc.ratio_exaggerated == doctest::Approx(3.2));
  CHECK(std::find(doc.exaggerated_for.begin(), doc.exaggerated_for.end(), "alarm") != doc.exaggerated_for.end());
  CHECK(doc.sizes.at("2x1").w == doctest::Approx(19));
  CHECK(doc.sizes.at("2x1").h == doctest::Approx(53));
  CHECK(doc.tile("critical").night_bg == "#b8322a");
  CHECK(doc.tile("offline").day_eyes == "#a99e84");

  CHECK(doc.presets.size() == 24);
  const auto& sleeps = doc.presets.at("schlaeft");
  CHECK(sleeps.left.fill == 1.0f);
  CHECK(sleeps.left.squash_y == doctest::Approx(0.12));
  CHECK(sleeps.tile == "sleep");
  CHECK(sleeps.pair.pair_y == doctest::Approx(0.2));
  CHECK(doc.presets.at("traurig").right.fill_cut == doctest::Approx(-22));
  CHECK_FALSE(doc.presets.at("traurig").left.outline.has_value());
  CHECK(doc.presets.at("wach_neutral").right.h == doctest::Approx(89.2));
  CHECK(doc.presets.at("wach_neutral").clock_mode == "small");
  CHECK(sleeps.clock_mode == "large");
  CHECK(doc.presets.at("alarm").clock_mode == "hidden");

  CHECK(doc.default_transition.type == TransitionSpec::Type::Spring);
  CHECK(doc.default_transition.stiffness == doctest::Approx(220));
  CHECK(doc.default_transition.damping == doctest::Approx(22));
  CHECK(doc.transition("offsetX", nullptr).stiffness == doctest::Approx(200));
  CHECK(doc.transition("offsetX", nullptr).damping == doctest::Approx(16));
  CHECK(doc.transition("fill", nullptr).duration_ms == 240);
  const std::string schlaeft = "schlaeft";
  const std::string surprised = "ueberrascht";
  CHECK(doc.transition("fill", &schlaeft).duration_ms == 1200);
  CHECK(doc.transition("h", &surprised).stiffness == doctest::Approx(500));
  CHECK(doc.transition("h", &surprised).damping == doctest::Approx(14));
  CHECK(doc.shape_transition().via_squash_y == doctest::Approx(0.2));
  CHECK(doc.shape_transition().half_ms == 80);

  CHECK(doc.blink.interval_min_ms == 3000);
  CHECK(doc.blink.interval_max_ms == 7000);
  CHECK(doc.blink.double_chance == doctest::Approx(0.15));
  CHECK(doc.saccade.amplitude_x == doctest::Approx(10));
  CHECK(doc.saccade.rotation_deg == doctest::Approx(6));
  CHECK(doc.breath.from == doctest::Approx(1));
  CHECK(doc.breath.to == doctest::Approx(0.97));
  CHECK(doc.breath.period_ms == 4000);
  CHECK(doc.fps.loops == 30);
  CHECK(doc.fps.gestures == 60);

  CHECK(doc.habitat.anchor_x == doctest::Approx(24));
  CHECK(doc.habitat.anchor_y == doctest::Approx(344));
  CHECK(doc.habitat.base_px == doctest::Approx(40));
  CHECK(doc.habitat.layout("small").clock_scale == doctest::Approx(1));
  CHECK(doc.habitat.layout("large").clock_scale == doctest::Approx(4));
  CHECK(doc.habitat.layout("hidden").clock_scale == doctest::Approx(0));
  CHECK(doc.clock_moves.at("small->hidden").scale.duration_ms == 180);

  CHECK(doc.sleep_zz.count == 3);
  CHECK(doc.sleep_zz.stagger_ms == 800);
  CHECK(doc.sleep_zz.drift_dx == doctest::Approx(96));
  CHECK(doc.sleep_zz.rise_dy == doctest::Approx(-64));
  CHECK(doc.sleep_zz.size_from == doctest::Approx(18));
  CHECK(doc.sleep_zz.size_to == doctest::Approx(28));
  CHECK(doc.min_pose_hold_ms == 60);

  CHECK(doc.sequences.size() == 11);
  CHECK(doc.sequences.count("sleep_close") == 1);
  CHECK(doc.sequences.at("think_loop").loop);
  CHECK(doc.sequences.at("think_loop").period_ms == 1200);
  CHECK(doc.sequences.at("alarm").max_ms == 10000);
  CHECK(doc.sequences.at("alarm").preset == "alarm");
  CHECK_FALSE(doc.sequences.at("blink").loop);
  CHECK(doc.sequences.at("blink").keys.size() == 5);
}

TEST_CASE("loader: a missing or invalid field keeps the rig default") {
  AssistantMotion doc = load_motion(R"(
      {"rig":{"eye":{"w":"wide","h":40,"shape":"blob","fill":2.5},
      "pair":{"pairY":0.4},"tileStates":{"default":{"dayBg":"red","dayEyes":"#ffffff"}}},
      "presets":{"ok":{"left":{"fill":0.25,"shape":"oval"},"right":[]}}})");
  CHECK_FALSE(doc.recovered);
  CHECK(doc.eye.w == doctest::Approx(34));
  CHECK(doc.eye.h == doctest::Approx(40));
  CHECK(doc.eye.shape == "pill");
  CHECK(doc.eye.fill == doctest::Approx(2.5));
  CHECK(doc.pair.pair_y == doctest::Approx(0.4));
  CHECK(doc.pair.pair_x == doctest::Approx(0.5));
  CHECK(doc.tile("default").day_bg == "#f6efd3");
  CHECK(doc.tile("default").day_eyes == "#ffffff");
  CHECK(doc.tile("default").night_eyes == "#12151c");
  CHECK(doc.presets.at("ok").left.fill == doctest::Approx(0.25));
  CHECK(doc.presets.at("ok").left.shape == "oval");
  CHECK_FALSE(doc.presets.at("ok").right.fill.has_value());
  CHECK(doc.default_transition.stiffness == doctest::Approx(220));
  CHECK(doc.transition("offsetX", nullptr).stiffness == doctest::Approx(180));
}

TEST_CASE("loader: the messaging section does not change the rig") {
  AssistantMotion doc = load_motion(
      R"({"version":3,"messaging":{"queue":{"oneAtATime":true}},"presets":{"ok":{"clockMode":"small"}}})");
  CHECK_FALSE(doc.recovered);
  CHECK(doc.presets.at("ok").clock_mode == "small");
  CHECK(doc.version == 3);
}

TEST_CASE("loader: text that is not a document falls back to the whole rig") {
  for (const char* text : {"{", "   ", "", "[1]", "null", "\"x\""}) {
    AssistantMotion doc = load_motion(text);
    CHECK(doc.recovered);
    CHECK(doc.eye.w == doctest::Approx(34));
    CHECK(doc.eye.h == doctest::Approx(95));
    CHECK(doc.eye.shape == "pill");
    CHECK(doc.presets.empty());
    CHECK(doc.tile("default").day_bg == "#f6efd3");
  }
}

TEST_CASE("loader: hex colors") {
  CHECK(hex_to_argb("#ffb249") == 0xFFFFB249u);
  CHECK(hex_to_argb("#12151c") == 0xFF12151Cu);
  CHECK(hex_to_argb("#80ffb249") == 0x80FFB249u);
  CHECK(hex_to_argb("#00000000") == 0x00000000u);
  CHECK(hex_to_argb("red", 7) == 7u);
  CHECK(hex_to_argb("#abc", 7) == 7u);
  CHECK(hex_to_argb("#gg0000", 7) == 7u);
}

TEST_CASE("loader: the rig runs from the built-in defaults too") {
  // The built-in rig has no presets; start() must not need one.
  AssistantMotion doc = load_motion("{");
  CHECK(doc.recovered);
  CHECK(doc.shapes.size() == 7);
  CHECK(doc.habitat.layout("small").clock_scale == doctest::Approx(1));
  CHECK(doc.clock_moves.count("hidden->large") == 1);
}
