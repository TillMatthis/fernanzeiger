// Behaviour tests of MotionTests.kt that are not part of the shared conformance files:
// taps, the clock option, and frame pacing.
#include "doctest.h"
#include "fz/rig.h"
#include "fz/taps.h"
#include "support.h"

using namespace fz::motion;

TEST_CASE("taps: the fifth tap in the window gets annoyed, then calms") {
  AssistantTaps taps;
  std::set<std::string> presets{"wuetend", "wach_neutral", "freut_sich"};
  std::set<std::string> sequences{"bounce_happy"};
  for (int i = 0; i < 4; ++i) {
    TapReaction reaction = taps.on_tap(i * 1000, presets, sequences);
    CHECK(reaction.sequence == "bounce_happy");
    CHECK_FALSE(reaction.annoyed);
  }
  TapReaction annoyed = taps.on_tap(4000, presets, sequences);
  CHECK(annoyed.annoyed);
  CHECK(annoyed.preset == "wuetend");
  CHECK_FALSE(taps.on_tap(5000, presets, sequences).preset.has_value());
  CHECK_FALSE(taps.calm_preset(7999, presets).has_value());
  CHECK(taps.calm_preset(8000, presets) == "wach_neutral");
  CHECK_FALSE(taps.calm_preset(9000, presets).has_value());
}

TEST_CASE("taps: taps outside the window do not accumulate") {
  AssistantTaps taps(10000, 5);
  std::set<std::string> presets{"wuetend"};
  for (int i = 0; i < 4; ++i) taps.on_tap(i * 3000, presets, {});
  CHECK_FALSE(taps.on_tap(13001, presets, {}).annoyed);
}

TEST_CASE("clock: a template force wins, auto follows the preset") {
  AssistantMotion doc = load_motion(support::read(support::repo("design/motion/assistant-motion.json")));
  HabitatClock clock(doc);
  CHECK(clock.resolve(std::string("small"), "default") == "small");
  CHECK(clock.resolve(std::string("large"), "sleep") == "large");
  CHECK(clock.resolve(std::string("hidden"), "critical") == "hidden");
  clock.set_template(ClockOption::Small, std::string("hidden"), "critical", 0);
  CHECK(clock.resolve(std::string("hidden"), "critical") == "small");
  clock.set_template(ClockOption::Auto, std::string("hidden"), "critical", 1);
  CHECK(clock.resolve(std::string("hidden"), "critical") == "hidden");
  CHECK(parse_clock_option("small") == ClockOption::Small);
  CHECK(parse_clock_option(" LARGE ") == ClockOption::Large);
  CHECK_FALSE(parse_clock_option("nope").has_value());
}

TEST_CASE("pace: animating takes the next frame, idle sleeps until the deadline") {
  CHECK(frame_delay_ms(true, 1000, 5000) == 0);
  CHECK(frame_delay_ms(false, 1000, 5000) == 4000);
  CHECK(frame_delay_ms(false, 1000, INT64_MAX) == 10000);
  CHECK(frame_delay_ms(false, 1000, 1000) == 1);
  CHECK(frame_delay_ms(false, 1000, 100000) == 10000);
}

TEST_CASE("rig: a fixed substep waits for one 120th of a second") {
  RigRuntime rig(default_motion(), 1);
  rig.start(0);
  rig.set_rig_param("offsetX", 20.0f, 0);
  rig.step(8);
  CHECK(rig.left.offset_x.value() == 0.0f);
  rig.step(9);
  CHECK(rig.left.offset_x.value() > 0.0f);
}

TEST_CASE("rig: a shared rotation mirrors the right eye") {
  AssistantMotion doc = default_motion();
  SequenceSpec spin;
  Keyframe key;
  key.t_ms = 0;
  key.params["rotation"] = 10.0f;
  spin.keys.push_back(key);
  doc.sequences["spin"] = spin;
  RigRuntime rig(doc, 1);
  rig.start(0);
  rig.play_sequence("spin", 0);
  CHECK(rig.left.rotation.target() == doctest::Approx(10.0f));
  CHECK(rig.right.rotation.target() == doctest::Approx(-10.0f));
}

TEST_CASE("rig: a blink is a gesture at sixty fps") {
  AssistantMotion doc = default_motion();
  doc.blink.interval_min_ms = 0;
  doc.blink.interval_max_ms = 0;
  doc.blink.close_ms = 60;
  doc.blink.hold_ms = 40;
  doc.blink.open_ms = 80;
  RigRuntime rig(doc, 1);
  rig.start(0);
  rig.step(0);
  CHECK(rig.blink.active());
  CHECK(rig.gesture(0));
  CHECK(rig.frame_interval_ms(0) == 16);
  rig.step(60);
  CHECK(rig.blink.scale() == doctest::Approx(0.15f).epsilon(0.02));
  CHECK(rig.blink.fill() == doctest::Approx(0.0f).epsilon(0.02));
  CHECK(rig.fill_from_of(rig.left) == "top");
  rig.step(119);
  CHECK(rig.blink.scale() == doctest::Approx(0.15f).epsilon(0.02));
  rig.step(200);
  CHECK_FALSE(rig.blink.active());
  CHECK(rig.blink.scale() == doctest::Approx(1.0f));
}
