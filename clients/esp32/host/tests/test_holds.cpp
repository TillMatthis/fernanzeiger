// The state a cue from the hub sets ends by itself (`returnMs` in assistant-motion.json): the assistant
// is neutral again, or shows the badge's look while a message waits. design/motion/conformance/holds.json
// is the table both clients run; the Android runner is CueHoldTest.kt.
#include <memory>
#include <string>

#include "doctest.h"
#include "fz/assistant.h"
#include "support.h"

using namespace fz;
using namespace fz::client;

namespace {

std::unique_ptr<AssistantController> make_controller() {
  auto c = std::make_unique<AssistantController>(
      motion::load_motion(support::read(support::repo("design/motion/assistant-motion.json"))));
  c->tick(0);
  return c;
}

void run_to(AssistantController& c, std::int64_t from, std::int64_t to) {
  for (std::int64_t t = from; t <= to; t += 33) c.tick(t);
}

Cue from_hub(const char* preset) {
  proto::Assistant a;
  a.preset = preset;
  return Cue::from_proto(a);
}

std::string preset(const AssistantController& c) { return c.rig().active_preset().value_or(""); }

proto::MessageShow message(proto::MessageSurface surface) {
  proto::MessageShow m;
  m.id = "m1";
  m.title = "Claude";
  m.text = "Die Waschmaschine ist fertig.";
  m.priority = proto::MessagePriority::Normal;
  m.surface = surface;
  m.sender = "agent";
  m.unread = 1;
  if (surface == proto::MessageSurface::Bubble) m.show_ms = 12000;  // the hub says how long a bubble stays
  return m;
}

}  // namespace

TEST_CASE("holds: the table of design/motion/conformance/holds.json") {
  auto parsed = json::parse(support::read(support::repo("design/motion/conformance/holds.json")));
  REQUIRE_MESSAGE(parsed.ok, parsed.error);
  auto owner = make_controller();
  const json::Value* holds = parsed.value.find("holds");
  REQUIRE(holds != nullptr);
  CHECK(holds->items().size() >= 30);
  for (const json::Value& c : holds->items()) {
    Cue cue;
    std::string name;
    if (const json::Value* p = c.find("preset")) {
      cue.preset = fz::to_std(p->as_string());
      name += "preset " + fz::to_std(p->as_string()) + " ";
    }
    if (const json::Value* s = c.find("sequence")) {
      cue.sequence = fz::to_std(s->as_string());
      name += "sequence " + fz::to_std(s->as_string());
    }
    CHECK_MESSAGE(owner->hold_ms(cue) == static_cast<std::int64_t>(c.find("hold_ms")->as_double()), name);
  }
}

TEST_CASE("holds: a state set by the hub returns to neutral when its time is up") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.apply_cue(from_hub("zuhoeren"), 1000);  // 30 s
  CHECK(preset(c) == "zuhoeren");
  CHECK(c.next_deadline_ms() == 31000);
  run_to(c, 1000, 30900);
  CHECK(preset(c) == "zuhoeren");
  run_to(c, 30900, 31100);
  CHECK(preset(c) == "wach_neutral");
  CHECK(c.next_deadline_ms() == -1);
}

TEST_CASE("holds: the next cue replaces the state and its time; a state without a time stays") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.apply_cue(from_hub("denkt_laedt"), 0);  // 60 s
  c.apply_cue(from_hub("freut_sich"), 10000);  // 8 s, from now
  run_to(c, 10000, 17900);
  CHECK(preset(c) == "freut_sich");
  run_to(c, 17900, 18200);
  CHECK(preset(c) == "wach_neutral");
  Cue plain;  // a preset with no returnMs
  plain.from_hub = true;
  plain.preset = "schlaefrig";
  c.apply_cue(plain, 20000);
  run_to(c, 20000, 200000);
  CHECK(preset(c) == "schlaefrig");
  // a cue that is not from the hub (a tap, a rest event) never starts a time
  Cue own;
  own.preset = "freut_sich";
  c.apply_cue(own, 200000);
  run_to(c, 200000, 260000);
  CHECK(preset(c) == "freut_sich");
}

TEST_CASE("holds: whatever else sets the look ends the wait for the old state") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.apply_cue(from_hub("spricht"), 0);  // 20 s
  c.on_rest(RestEvent::Doze, 5000);
  CHECK(preset(c) == "doest");
  run_to(c, 5000, 30000);
  CHECK(preset(c) == "doest");  // not turned neutral at 20 s: the doze set the look since
}

TEST_CASE("holds: a waiting badge shows its look when the state ends, a bubble is left alone") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.show_message(message(proto::MessageSurface::Badge), 0);
  CHECK(preset(c) == "hat_nachricht");
  c.apply_cue(from_hub("freut_sich"), 1000);  // 8 s
  run_to(c, 1000, 9200);
  CHECK(preset(c) == "hat_nachricht");

  auto other = make_controller();
  AssistantController& d = *other;
  d.apply_cue(from_hub("freut_sich"), 0);
  d.show_message(message(proto::MessageSurface::Bubble), 2000);  // plays the message sequence
  CHECK(d.shown()->surface == "bubble");
  run_to(d, 2000, 9000);
  CHECK(d.shown()->surface == "bubble");  // 8 s are over at 8 s: the bubble keeps the tile
  CHECK(d.next_deadline_ms() == 2000 + *d.shown()->show_ms);  // and its own time is the next one
}

TEST_CASE("holds: an assistant that sleeps is not woken by the end of a state") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.apply_cue(from_hub("freut_sich"), 0);
  c.on_rest(RestEvent::Nap, 1000);
  run_to(c, 1000, 20000);
  CHECK(c.napping());
  CHECK(c.rig().tile_state == "sleep");
}

TEST_CASE("holds: a day nap keeps the day tile colors, night sleep switches to the night look") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.on_rest(RestEvent::Nap, 1000);
  CHECK(c.napping());
  CHECK_FALSE(c.rig().night);  // day sleep: card stays day-colored
  c.on_rest(RestEvent::Sleep, 2000);  // quiet hours begin while napping
  CHECK(c.asleep());
  CHECK(c.rig().night);  // real night: night_bg / night_eyes
}
