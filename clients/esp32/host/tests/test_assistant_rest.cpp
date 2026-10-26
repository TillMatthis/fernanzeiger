// The assistant at rest: dozing, sleeping, waking, and what a message does to a sleeper
// (protocol/README.md "Rest and night", design/widgets/assistant.md).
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

proto::MessageShow message(const std::string& id, proto::MessagePriority priority, proto::MessageSurface surface) {
  proto::MessageShow m;
  m.id = id;
  m.title = "Claude";
  m.text = "Die Waschmaschine ist fertig.";
  m.priority = priority;
  m.surface = surface;
  m.sender = "agent";
  m.unread = 1;
  return m;
}

std::string preset(const AssistantController& c) { return c.rig().active_preset().value_or(""); }

}  // namespace

TEST_CASE("assistant rest: dozing, sleeping and waking") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.on_rest(RestEvent::Doze, 1000);
  CHECK(preset(c) == "doest");
  CHECK_FALSE(c.asleep());
  c.on_rest(RestEvent::Sleep, 2000);
  CHECK(c.asleep());
  CHECK(c.rig().night);
  run_to(c, 2000, 8000);  // sleep_close, then freeze: hold the pose, no drifting z
  CHECK(c.rig().frozen());
  CHECK(c.rig().zz_since() < 0);
  CHECK(c.rig().tile_state == "sleep");
  c.on_rest(RestEvent::Wake, 9000);
  CHECK_FALSE(c.asleep());
  CHECK_FALSE(c.rig().night);
  run_to(c, 9000, 10500);  // wake ends neutral, and the z are gone
  CHECK(preset(c) == "wach_neutral");
  CHECK_FALSE(c.rig().frozen());
  CHECK(c.rig().zz_since() < 0);
  CHECK(c.rig().tile_state == "default");
}

TEST_CASE("assistant rest: the panel that starts in quiet hours is asleep at once") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.on_rest(RestEvent::SleepNow, 0);
  CHECK(c.asleep());
  CHECK(c.rig().night);
  CHECK(preset(c) == "schlaeft");
  run_to(c, 0, 5000);  // preset transitions settle, then freeze clears the z
  CHECK(c.rig().frozen());
  CHECK(c.rig().zz_since() < 0);
}

TEST_CASE("assistant rest: at night a normal message waits as a badge and leaves the eyes shut") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.on_rest(RestEvent::SleepNow, 0);
  CHECK_FALSE(c.show_message(message("m1", proto::MessagePriority::Normal, proto::MessageSurface::Bubble), 1000).has_value());
  REQUIRE(c.shown().has_value());
  CHECK(c.shown()->surface == "badge");  // the hub asked for a bubble; a sleeper gets a badge
  CHECK(preset(c) == "schlaeft");
  run_to(c, 1000, 20000);
  CHECK(preset(c) == "schlaeft");
  CHECK(c.shown()->surface == "badge");
  // clearing it does not wake the eyes
  c.clear_message("m1", 21000);
  CHECK(preset(c) == "schlaeft");
}

TEST_CASE("assistant rest: at night an important message stirs the eyes for three seconds") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.on_rest(RestEvent::SleepNow, 0);
  c.show_message(message("m1", proto::MessagePriority::Important, proto::MessageSurface::Bubble), 1000);
  CHECK(c.shown()->surface == "badge");
  CHECK(preset(c) == "doest");
  run_to(c, 1000, 3900);
  CHECK(preset(c) == "doest");
  run_to(c, 3900, 4200);
  CHECK(preset(c) == "schlaeft");
}

TEST_CASE("assistant rest: a takeover at night is shown and ends asleep again") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.on_rest(RestEvent::SleepNow, 0);
  std::optional<proto::MessageShow> takeover =
      c.show_message(message("alarm", proto::MessagePriority::Critical, proto::MessageSurface::Takeover), 1000);
  REQUIRE(takeover.has_value());
  CHECK(c.shown()->surface == "takeover");
  CHECK(preset(c) == "alarm");
  c.clear_message("alarm", 5000);
  CHECK(preset(c) == "schlaeft");
}

TEST_CASE("assistant rest: the waking touch plays a waiting badge again as a bubble") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  CHECK_FALSE(c.reveal(100));  // nothing is waiting
  c.on_rest(RestEvent::SleepNow, 0);
  c.show_message(message("m1", proto::MessagePriority::Normal, proto::MessageSurface::Badge), 1000);
  CHECK(c.reveal(2000) == false);  // still asleep: reveal is for after the wake, below
  c.on_rest(RestEvent::Wake, 2000);
  CHECK(c.reveal(2000));
  CHECK(c.shown()->surface == "bubble");
  CHECK(c.shown()->started_at == 2000);
  CHECK(c.shown()->show_ms == MessageLayout::kNormalShowMs);
  run_to(c, 2000, 2000 + MessageLayout::kNormalShowMs + 100);
  CHECK(c.shown()->surface == "badge");  // after its time it is a badge again
}

TEST_CASE("assistant rest: by day a message behaves as before") {
  auto owner = make_controller();
  AssistantController& c = *owner;
  c.show_message(message("m1", proto::MessagePriority::Normal, proto::MessageSurface::Bubble), 1000);
  CHECK(c.shown()->surface == "bubble");
  c.clear_message("m1", 2000);
  CHECK(preset(c) == "wach_neutral");
}
