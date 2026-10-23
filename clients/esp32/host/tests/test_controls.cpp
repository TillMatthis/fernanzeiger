// TileBoardTest.kt and SliderThrottleTest.kt, against the C++ port.
#include "doctest.h"
#include "fz/controls.h"

using namespace fz;
using namespace fz::client;
using namespace fz::model;

namespace {

WidgetSpec light(const std::string& id, const std::string& entity, const char* kind = "light") {
  WidgetSpec w;
  w.id = id;
  w.kind = kind;
  w.entity.kind = EntityRef::Kind::One;
  w.entity.ids = {entity};
  return w;
}

WidgetSpec dimmer(const std::string& id, const std::string& entity) {
  WidgetSpec w = light(id, entity);
  w.options.set("dimmer", json::Value::boolean(true));
  return w;
}

FrameTemplate template_of(std::vector<WidgetSpec> widgets) {
  FrameTemplate t;
  t.frame_id = "demo";
  PageSpec page;
  page.id = "home";
  page.title = "Home";
  page.widgets = std::move(widgets);
  t.pages.push_back(std::move(page));
  t.idle.home_page = "home";
  return t;
}

proto::EntityState entity(const std::string& id, const std::string& state, std::optional<int> brightness) {
  proto::EntityState e;
  e.id = id;
  e.kind = proto::EntityKind::Light;
  e.name = id;
  e.state = state;
  e.brightness = brightness;
  return e;
}

TileBoard kitchen() {
  TileBoard board;
  board.apply_template(template_of({light("kitchen", "light.kitchen")}));
  return board;
}

TileBoard dining() {
  TileBoard board;
  board.apply_template(template_of({dimmer("dining", "light.dining")}));
  return board;
}

}  // namespace

TEST_CASE("tiles: a toggle shows on before the hub agrees") {
  TileBoard board = kitchen();
  auto command = board.toggle(light("kitchen", "light.kitchen"));
  REQUIRE(command);
  CHECK(command->service == "light.turn_on");
  CHECK(command->data.members().empty());
  CHECK(board.face(light("kitchen", "light.kitchen"))->on);
}

TEST_CASE("tiles: a switch uses the switch domain") {
  TileBoard board;
  WidgetSpec hall = light("hall", "switch.hall", "switch");
  board.apply_template(template_of({hall}));
  auto command = board.toggle(hall);
  REQUIRE(command);
  CHECK(command->service == "switch.turn_on");
  CHECK(command->entity_id == "switch.hall");
  CHECK_FALSE(board.face(hall)->dimmer);
}

TEST_CASE("tiles: an error ack reverts and a success ack does not") {
  TileBoard board = kitchen();
  WidgetSpec widget = light("kitchen", "light.kitchen");
  auto command = board.toggle(widget);
  board.on_ack(command->request_id, true);
  CHECK(board.face(widget)->on);
  board.on_ack(command->request_id, false);
  CHECK_FALSE(board.face(widget)->on);
}

TEST_CASE("tiles: an unrelated error does not revert") {
  TileBoard board = kitchen();
  WidgetSpec widget = light("kitchen", "light.kitchen");
  board.toggle(widget);
  board.on_ack("someone-else", false);
  CHECK(board.face(widget)->on);
}

TEST_CASE("tiles: a delta reconciles and clears the optimistic value") {
  TileBoard board = kitchen();
  WidgetSpec widget = light("kitchen", "light.kitchen");
  auto command = board.toggle(widget);
  CHECK(board.face(widget)->on);
  board.apply_delta({entity("light.kitchen", "off", std::nullopt)});
  CHECK_FALSE(board.face(widget)->on);
  board.on_ack(command->request_id, false);
  CHECK_FALSE(board.face(widget)->on);
}

TEST_CASE("tiles: a snapshot replaces pending state") {
  TileBoard board = kitchen();
  WidgetSpec widget = light("kitchen", "light.kitchen");
  board.toggle(widget);
  board.apply_snapshot({entity("light.kitchen", "off", std::nullopt)});
  CHECK_FALSE(board.face(widget)->on);
}

TEST_CASE("tiles: a dimmer sends brightness and shows it immediately") {
  TileBoard board = dining();
  auto command = board.commit_brightness("light.dining", 80);
  REQUIRE(command);
  CHECK(command->service == "light.turn_on");
  CHECK(command->data.find("brightness")->as_int() == 80);
  auto face = board.face(dimmer("dining", "light.dining"));
  CHECK(face->on);
  CHECK(face->dimmer);
  CHECK(face->brightness == 80);
  CHECK(TileBoard::percent(80) == 31);
  CHECK(TileBoard::from_percent(31) == 79);
}

TEST_CASE("tiles: zero brightness turns the dimmer off") {
  TileBoard board = dining();
  board.apply_snapshot({entity("light.dining", "on", 200)});
  auto command = board.commit_brightness("light.dining", 0);
  CHECK(command->service == "light.turn_off");
  CHECK(command->data.members().empty());
  auto face = board.face(dimmer("dining", "light.dining"));
  CHECK_FALSE(face->on);
  CHECK(face->brightness == 0);
}

TEST_CASE("tiles: a drag holds the finger across a delta") {
  TileBoard board = dining();
  WidgetSpec widget = dimmer("dining", "light.dining");
  board.apply_snapshot({entity("light.dining", "on", 40)});
  board.begin_drag("light.dining");
  board.preview("light.dining", 180);
  board.apply_delta({entity("light.dining", "on", 40)});
  CHECK(board.face(widget)->brightness == 180);
  board.end_drag("light.dining");
  CHECK(board.face(widget)->brightness == 40);
}

TEST_CASE("tiles: an error during a drag snaps back") {
  TileBoard board = dining();
  WidgetSpec widget = dimmer("dining", "light.dining");
  board.apply_snapshot({entity("light.dining", "on", 40)});
  board.begin_drag("light.dining");
  board.preview("light.dining", 180);
  auto command = board.commit_brightness("light.dining", 180);
  board.on_ack(command->request_id, false);
  auto face = board.face(widget);
  CHECK(face->brightness == 40);
  CHECK(face->on);
}

TEST_CASE("tiles: toggling a dimmer on restores the last level") {
  TileBoard board = dining();
  WidgetSpec widget = dimmer("dining", "light.dining");
  board.apply_snapshot({entity("light.dining", "off", 90)});
  auto command = board.toggle(widget);
  CHECK(command->service == "light.turn_on");
  CHECK(command->data.find("brightness")->as_int() == 90);
  CHECK(board.face(widget)->brightness == 90);
}

TEST_CASE("tiles: a light without brightness does not send a level") {
  TileBoard board = kitchen();
  CHECK_FALSE(board.commit_brightness("light.kitchen", 10));
  CHECK_FALSE(board.toggle(light("missing", "light.missing")));
}

TEST_CASE("tiles: the same entity is shared across pages") {
  WidgetSpec spots = light("spots", "light.essentials_gu10_7");
  FrameTemplate t = template_of({spots});
  PageSpec second;
  second.id = "licht";
  second.title = "Licht";
  WidgetSpec copy = spots;
  copy.id = "k2";
  second.widgets = {copy};
  t.pages.push_back(second);
  TileBoard board;
  board.apply_template(t);
  board.toggle(spots);
  auto faces = board.faces(&t);
  CHECK(faces.at("home/spots").on);
  CHECK(faces.at("licht/k2").on);
}

TEST_CASE("tiles: unavailable does not toggle") {
  TileBoard board = kitchen();
  WidgetSpec widget = light("kitchen", "light.kitchen");
  board.apply_snapshot({entity("light.kitchen", "unavailable", std::nullopt)});
  CHECK_FALSE(board.toggle(widget));
  CHECK(board.face(widget)->unavailable);
}

TEST_CASE("tiles: a widget that left the template loses its slot") {
  TileBoard board = kitchen();
  board.apply_template(template_of({light("other", "light.other")}));
  CHECK_FALSE(board.face(light("kitchen", "light.kitchen")));
  CHECK(board.face(light("other", "light.other")));
}

TEST_CASE("slider: moves inside the window are dropped") {
  SliderThrottle throttle(150);
  CHECK(throttle.on_move(0, 10) == 10);
  CHECK_FALSE(throttle.on_move(100, 40));
  CHECK(throttle.on_move(150, 80) == 80);
  CHECK_FALSE(throttle.on_move(200, 90));
}

TEST_CASE("slider: release sends even inside the window, and reset allows the next move") {
  SliderThrottle throttle(150);
  CHECK(throttle.on_move(1000, 10) == 10);
  CHECK(throttle.on_release(1010, 64) == 64);
  SliderThrottle again(150);
  CHECK(again.on_move(0, 10) == 10);
  again.reset();
  CHECK(again.on_move(1, 12) == 12);
}
