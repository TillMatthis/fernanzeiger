// Runs design/rest/conformance/rest.json against fz::client::Rest. The Android runner is
// RestConformanceTest.kt; the vocabulary is in design/rest/conformance/README.md.
#include <cstdlib>
#include <string>

#include "doctest.h"
#include "fz/json.h"
#include "fz/rest.h"
#include "support.h"

using fz::json::Value;
using namespace fz::client;

namespace {

int minutes(const std::string& hh_mm) { return std::atoi(hh_mm.substr(0, 2).c_str()) * 60 + std::atoi(hh_mm.substr(3, 2).c_str()); }

// "2026-10-23T20:00:00Z"
std::int64_t instant(const std::string& iso) {
  auto n = [&](std::size_t at, std::size_t len) { return std::atoi(iso.substr(at, len).c_str()); };
  return fz::time::ms_from_civil(n(0, 4), n(5, 2), n(8, 2), n(11, 2), n(14, 2), n(17, 2), 0, fz::time::Zone::utc());
}

const char* name_of(RestState s) {
  switch (s) {
    case RestState::Awake: return "awake";
    case RestState::Dozing: return "dozing";
    case RestState::DaySleep: return "daySleep";
    case RestState::Asleep: return "asleep";
    case RestState::AwakeAtNight: return "awakeAtNight";
  }
  return "?";
}

const char* name_of(RestEvent e) {
  switch (e) {
    case RestEvent::None: return "none";
    case RestEvent::Doze: return "doze";
    case RestEvent::Nap: return "nap";
    case RestEvent::Sleep: return "sleep";
    case RestEvent::SleepNow: return "sleepNow";
    case RestEvent::Wake: return "wake";
    case RestEvent::Rouse: return "rouse";
  }
  return "?";
}

fz::proto::NightMode mode_of(const std::string& text) {
  if (text == "on") return fz::proto::NightMode::On;
  if (text == "off") return fz::proto::NightMode::Off;
  return fz::proto::NightMode::Auto;
}

}  // namespace

TEST_CASE("rest conformance: every scenario of design/rest/conformance/rest.json") {
  auto parsed = fz::json::parse(support::read(support::repo("design/rest/conformance/rest.json")));
  REQUIRE_MESSAGE(parsed.ok, parsed.error);
  const Value* scenarios = parsed.value.find("scenarios");
  REQUIRE(scenarios != nullptr);
  CHECK(scenarios->items().size() >= 10);
  for (const Value& scenario : scenarios->items()) {
    const std::string name = fz::to_std(scenario.find("name")->as_string());
    RestSettings settings;
    if (const Value* s = scenario.find("settings")) {
      if (const Value* v = s->find("doze_s")) settings.doze_s = static_cast<int>(v->as_double());
      if (const Value* v = s->find("sleep_s")) settings.sleep_s = static_cast<int>(v->as_double());
      if (const Value* v = s->find("sleep_brightness")) settings.day_brightness = static_cast<int>(v->as_double());
      if (const Value* v = s->find("idle_s")) settings.idle_s = static_cast<int>(v->as_double());
      if (const Value* v = s->find("quiet_from")) settings.quiet_from_min = minutes(fz::to_std(v->as_string()));
      if (const Value* v = s->find("quiet_to")) settings.quiet_to_min = minutes(fz::to_std(v->as_string()));
      if (const Value* v = s->find("brightness")) settings.brightness = static_cast<int>(v->as_double());
      if (const Value* v = s->find("wake_brightness")) settings.wake_brightness = static_cast<int>(v->as_double());
    }
    fz::proto::NightMode mode = scenario.has("night_mode") ? mode_of(fz::to_std(scenario.find("night_mode")->as_string()))
                                                           : fz::proto::NightMode::Auto;
    fz::time::Zone zone = scenario.has("zone") && scenario.find("zone")->as_string() == "central_europe"
                              ? fz::time::Zone::central_europe()
                              : fz::time::Zone::utc();
    Rest rest;
    rest.configure(settings, mode);
    int index = 0;
    for (const Value& step : scenario.find("steps")->items()) {
      const std::string where = name + " / step " + std::to_string(index++);
      const std::string op = fz::to_std(step.find("op")->as_string());
      const auto now = static_cast<std::int64_t>(step.find("now_ms")->as_double());
      const std::int64_t wall = instant(fz::to_std(step.find("wall")->as_string()));
      RestEvent event = RestEvent::None;
      bool swallow = false;
      if (op == "tick") {
        event = rest.tick(now, wall, zone);
      } else if (op == "touch") {
        Rest::Touch t = rest.touch(now, wall, zone);
        event = t.event;
        swallow = t.swallow;
      } else if (op == "activity") {
        event = rest.activity(now);
      } else if (op == "mode") {
        mode = mode_of(fz::to_std(step.find("night_mode")->as_string()));
        rest.configure(settings, mode);
      } else {
        FAIL(where << ": unknown op " << op);
      }
      const Value* expect = step.find("expect");
      if (expect == nullptr) continue;
      if (const Value* v = expect->find("event")) CHECK_MESSAGE(v->as_string() == name_of(event), where << ": event " << name_of(event));
      if (const Value* v = expect->find("swallow")) CHECK_MESSAGE(v->as_bool() == swallow, where << ": swallow " << swallow);
      if (const Value* v = expect->find("state")) CHECK_MESSAGE(v->as_string() == name_of(rest.state()), where << ": state " << name_of(rest.state()));
      if (const Value* v = expect->find("backlight")) {
        CHECK_MESSAGE(static_cast<int>(v->as_double()) == rest.backlight_percent(), where << ": backlight " << rest.backlight_percent());
      }
      if (const Value* v = expect->find("nightFace")) CHECK_MESSAGE(v->as_bool() == rest.night_face(), where << ": night face");
      if (const Value* v = expect->find("deadline_ms")) {
        CHECK_MESSAGE(static_cast<std::int64_t>(v->as_double()) == rest.next_deadline_ms(), where << ": deadline " << rest.next_deadline_ms());
      }
    }
  }
}
