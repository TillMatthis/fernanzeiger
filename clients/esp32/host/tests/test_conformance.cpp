// Runs design/motion/conformance/ against the C++ runtime. The Android runner is
// MotionConformanceTest.kt; the vocabulary is defined in design/motion/conformance/README.md.
#include <cmath>
#include <string>

#include "doctest.h"
#include "fz/json.h"
#include "fz/motion_doc.h"
#include "fz/motion_primitives.h"
#include "fz/rig.h"
#include "support.h"

using fz::json::Value;
using namespace fz::motion;

namespace {

Value load_json(const std::string& relative) {
  auto result = fz::json::parse(support::read(support::repo(relative)));
  REQUIRE_MESSAGE(result.ok, relative << ": " << result.error);
  return result.value;
}

const Value& need(const Value& object, const char* key) {
  const Value* v = object.find(key);
  REQUIRE_MESSAGE(v != nullptr, "missing " << key);
  return *v;
}

double num(const Value& object, const char* key) { return need(object, key).as_double(); }
std::int64_t integer(const Value& object, const char* key) {
  return static_cast<std::int64_t>(need(object, key).as_double());
}
std::string str(const Value& object, const char* key) { return fz::to_std(need(object, key).as_string()); }

void near(const std::string& label, double expected, double actual, double tol) {
  const bool close = std::fabs(expected - actual) <= tol;
  CHECK_MESSAGE(close, label << ": expected " << expected << " but was " << actual << " (tol " << tol << ")");
}

TransitionSpec transition(const Value& spec) {
  const std::string& type = str(spec, "type");
  if (type == "spring") {
    return TransitionSpec::spring(spec.has("stiffness") ? static_cast<float>(num(spec, "stiffness")) : 220.0f,
                                  spec.has("damping") ? static_cast<float>(num(spec, "damping")) : 22.0f);
  }
  REQUIRE(type == "tween");
  return TransitionSpec::tween(integer(spec, "durationMs"),
                               Ease::parse(spec.has("easing") ? str(spec, "easing") : "linear"));
}

void run_easing(const Value& c) {
  Ease ease = Ease::parse(str(c, "spec"));
  for (const Value& s : need(c, "samples").items()) {
    near(str(c, "name") + " @ " + std::to_string(num(s, "t")), num(s, "v"),
         ease(static_cast<float>(num(s, "t"))), num(c, "tol"));
  }
}

void run_channel(const Value& c) {
  FloatChannel channel(static_cast<float>(num(c, "initial")));
  int index = 0;
  for (const Value& op : need(c, "ops").items()) {
    std::string label = str(c, "name") + ", op " + std::to_string(index++) + " (" + str(op, "op") + ")";
    const std::string& kind = str(op, "op");
    if (kind == "retarget") {
      channel.retarget(static_cast<float>(num(op, "to")), transition(need(op, "transition")), integer(op, "t"));
    } else if (kind == "sync") {
      channel.sync(integer(op, "t"));
    } else if (kind == "integrate") {
      for (std::int64_t i = 0; i < integer(op, "substeps"); ++i) channel.integrate(RigTiming::kSubstepSec);
    } else {
      FAIL("unknown op " << kind);
    }
    const Value* expect = op.find("expect");
    if (expect == nullptr) continue;
    double tol = num(*expect, "tol");
    if (expect->has("value")) near(label + " value", num(*expect, "value"), channel.value(), tol);
    if (expect->has("velocity")) near(label + " velocity", num(*expect, "velocity"), channel.velocity(), tol);
    if (expect->has("target")) near(label + " target", num(*expect, "target"), channel.target(), tol);
    if (expect->has("tweenActive")) CHECK_MESSAGE(need(*expect, "tweenActive").as_bool() == channel.tween_active(), label << " tweenActive");
    if (expect->has("settled")) CHECK_MESSAGE(need(*expect, "settled").as_bool() == channel.settled(), label << " settled");
  }
}

void check_number(const std::string& label, double actual, const Value& spec) {
  if (spec.has("approx")) near(label, num(spec, "approx"), actual, num(spec, "tol"));
  if (spec.has("lt")) CHECK_MESSAGE(actual < num(spec, "lt"), label << " " << actual << " < " << num(spec, "lt"));
  if (spec.has("gt")) CHECK_MESSAGE(actual > num(spec, "gt"), label << " " << actual << " > " << num(spec, "gt"));
}

void run_swap(const Value& c) {
  ShapeSwap swap(str(c, "initial"));
  int index = 0;
  for (const Value& op : need(c, "ops").items()) {
    std::string label = str(c, "name") + ", op " + std::to_string(index++);
    const std::string& kind = str(op, "op");
    if (kind == "request") {
      swap.request(str(op, "shape"), integer(op, "t"), static_cast<float>(num(op, "viaSquashY")), integer(op, "halfMs"));
    } else if (kind == "step") {
      swap.step(integer(op, "t"));
    } else {
      FAIL("unknown op " << kind);
    }
    const Value* expect = op.find("expect");
    if (expect == nullptr) continue;
    CHECK_MESSAGE(str(*expect, "shape") == swap.shape(), label << " shape");
    check_number(label + " scale", swap.scale(), need(*expect, "scale"));
    CHECK_MESSAGE(need(*expect, "active").as_bool() == swap.active(), label << " active");
  }
}

void run_blink(const Value& c) {
  for (const Value& s : need(c, "samples").items()) {
    float actual = blink_sample(integer(s, "elapsedMs"), integer(c, "closeMs"), integer(c, "holdMs"),
                                integer(c, "openMs"), static_cast<float>(num(c, "closed")));
    near(str(c, "name") + " @ " + std::to_string(integer(s, "elapsedMs")), num(s, "v"), actual, num(c, "tol"));
  }
}

void run_rng(const Value& c) {
  Rng rng(integer(c, "seed"));
  int i = 0;
  for (const Value& v : need(c, "unit").items()) {
    near(str(c, "name") + " unit " + std::to_string(i++), v.as_double(), rng.next_unit(), num(c, "unitTol"));
  }
  const Value& between = need(c, "between");
  Rng second(integer(between, "seed"));
  i = 0;
  for (const Value& v : need(between, "values").items()) {
    CHECK_MESSAGE(static_cast<std::int64_t>(v.as_double()) == second.between(integer(between, "min"), integer(between, "max")),
                  "between " << i);
    ++i;
  }
}

}  // namespace

TEST_CASE("conformance: primitives") {
  Value file = load_json("design/motion/conformance/primitives.json");
  REQUIRE(need(file, "cases").items().size() > 0);
  for (const Value& c : need(file, "cases").items()) {
    const std::string& kind = str(c, "kind");
    if (kind == "easing") run_easing(c);
    else if (kind == "channel") run_channel(c);
    else if (kind == "swap") run_swap(c);
    else if (kind == "blink") run_blink(c);
    else if (kind == "rng") run_rng(c);
    else FAIL("unknown kind " << kind);
  }
}

namespace {

Value probe(const std::string& label, RigRuntime& rig, std::int64_t now, const std::string& name) {
  if (name == "activePreset") return Value::string(rig.active_preset().value_or(""));
  if (name == "tileState") return Value::string(rig.tile_state);
  if (name == "clockLayout") return Value::string(rig.clock_layout());
  if (name == "zzOn") return Value::boolean(rig.zz_since() >= 0);
  if (name == "pairLocked") return Value::boolean(rig.lock_pair());
  if (name == "breathScale") return Value::number(static_cast<double>(rig.breath_scale(now)));
  if (name == "needsFrames") return Value::boolean(rig.needs_frames(now));
  if (name == "gesture") return Value::boolean(rig.gesture(now));
  if (name == "frameIntervalMs") return Value::integer(rig.frame_interval_ms(now));

  std::string at;
  std::string path = name;
  if (auto pos = name.find('@'); pos != std::string::npos) {
    path = name.substr(0, pos);
    at = name.substr(pos + 1);
  }
  std::vector<std::string> parts;
  for (std::size_t start = 0;;) {
    auto dot = path.find('.', start);
    parts.push_back(path.substr(start, dot == std::string::npos ? std::string::npos : dot - start));
    if (dot == std::string::npos) break;
    start = dot + 1;
  }
  if (parts[0] == "zz") {
    std::int64_t elapsed = std::stoll(at);
    auto frame = sleep_zz_frame(rig.doc().sleep_zz, rig.zz_since(), rig.zz_since() + elapsed, std::stoi(parts[1]));
    if (parts[2] == "present") return Value::boolean(frame.has_value());
    REQUIRE_MESSAGE(frame.has_value(), label << ": no frame");
    if (parts[2] == "dx") return Value::number(static_cast<double>(frame->dx));
    if (parts[2] == "dy") return Value::number(static_cast<double>(frame->dy));
    if (parts[2] == "opacity") return Value::number(static_cast<double>(frame->opacity));
    if (parts[2] == "size") return Value::number(static_cast<double>(frame->size));
    FAIL("unknown zz field");
  }
  auto pick = [&](const FloatChannel& c) {
    return Value::number(static_cast<double>(parts[2] == "value" ? c.value() : c.target()));
  };
  if (parts[0] == "pair") {
    if (parts[1] == "x") return pick(rig.pair_x);
    if (parts[1] == "y") return pick(rig.pair_y);
    if (parts[1] == "scale") return pick(rig.pair_scale);
    if (parts[1] == "spacing") return pick(rig.spacing);
  }
  if (parts[0] == "clock" && parts[1] == "scale") return pick(rig.clock.scale());
  EyePose* eye = parts[0] == "left" ? &rig.left : (parts[0] == "right" ? &rig.right : nullptr);
  REQUIRE_MESSAGE(eye != nullptr, label << ": unknown probe " << name);
  if (parts[1] == "shape") return Value::string(eye->swap.shape());
  if (parts[1] == "shapePending") return Value::string(eye->swap.pending());
  if (parts[1] == "swapScale") return Value::number(static_cast<double>(eye->swap.scale()));
  if (parts[1] == "swapActive") return Value::boolean(eye->swap.active());
  FloatChannel* channel = eye->channel(parts[1]);
  REQUIRE_MESSAGE(channel != nullptr, label << ": unknown channel " << parts[1]);
  return pick(*channel);
}

void check_expectation(const std::string& label, RigRuntime& rig, std::int64_t now, const Value& e) {
  const std::string& name = str(e, "probe");
  std::string full = label + ", " + name;
  Value actual = probe(full, rig, now, name);
  if (e.has("equals")) {
    CHECK_MESSAGE(actual == need(e, "equals"), full);
  } else if (e.has("approx")) {
    near(full, num(e, "approx"), actual.as_double(), num(e, "tol"));
  } else if (e.has("gt")) {
    CHECK_MESSAGE(actual.as_double() > num(e, "gt"), full << " " << actual.as_double());
  } else if (e.has("lt")) {
    CHECK_MESSAGE(actual.as_double() < num(e, "lt"), full << " " << actual.as_double());
  } else if (e.has("between")) {
    const auto& range = need(e, "between").items();
    const bool inside = actual.as_double() >= range[0].as_double() && actual.as_double() <= range[1].as_double();
    CHECK_MESSAGE(inside, full << " " << actual.as_double());
  } else {
    FAIL(full << ": no comparison");
  }
}

void operate(RigRuntime& rig, const Value& step, std::int64_t t) {
  const std::string& op = str(step, "op");
  if (op == "start") rig.start(t);
  else if (op == "advanceTo") rig.advance_to(t);
  else if (op == "step") rig.step(t);
  else if (op == "applyPreset") rig.apply_preset(str(step, "name"), t);
  else if (op == "playSequence") rig.play_sequence(str(step, "name"), t);
  else if (op == "lookAt") rig.look_at(static_cast<float>(num(step, "x")), static_cast<float>(num(step, "y")), t);
  else if (op == "setRigParam") rig.set_rig_param(str(step, "name"), static_cast<float>(num(step, "value")), t);
  else if (op == "setShape") rig.set_shape(str(step, "shape"), t);
  else if (op == "set") {
    if (step.has("night")) rig.night = need(step, "night").as_bool();
  } else {
    FAIL("unknown op " << op);
  }
}

}  // namespace

TEST_CASE("conformance: rig scenarios") {
  Value file = load_json("design/motion/conformance/rig.json");
  std::string motion = support::read(support::repo("design/motion/conformance/" + str(file, "motion")));
  REQUIRE(need(file, "cases").items().size() > 0);
  for (const Value& c : need(file, "cases").items()) {
    RigRuntime rig(load_motion(motion), integer(c, "seed"));
    std::int64_t now = 0;
    int index = 0;
    for (const Value& step : need(c, "steps").items()) {
      std::string label = str(c, "name") + ", step " + std::to_string(index++);
      if (step.has("op")) {
        if (step.has("t")) now = integer(step, "t");
        operate(rig, step, now);
      }
      if (step.has("expect")) {
        std::int64_t at = (step.has("t") && !step.has("op")) ? integer(step, "t") : now;
        for (const Value& e : need(step, "expect").items()) check_expectation(label, rig, at, e);
      }
    }
  }
}
