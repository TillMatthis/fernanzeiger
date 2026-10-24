// SceneBoardTest, CoverBoardTest, ClimateWidgetTest (the board part) and SceneCoverHitTest, against
// the C++ ports.
#include "doctest.h"
#include "fz/boards.h"
#include "fz/panel.h"
#include "fz/text.h"

using namespace fz;
using namespace fz::client;

namespace {

proto::EntityState entity(const std::string& id, proto::EntityKind kind, const std::string& name,
                          const std::string& state) {
  proto::EntityState e;
  e.id = id;
  e.kind = kind;
  e.name = name;
  e.state = state;
  return e;
}

proto::EntityState scene(const std::string& id, const std::string& name) {
  return entity(id, proto::EntityKind::Scene, name, "unknown");
}

proto::EntityState cover(const std::string& id, const std::string& state, std::optional<int> position) {
  proto::EntityState e = entity(id, proto::EntityKind::Cover, id, state);
  e.position = position;
  return e;
}

}  // namespace

TEST_CASE("scenes: a tap turns the scene on") {
  SceneBoard board;
  proto::Command command = board.activate("scene.film", 1000);
  CHECK(command.service == "scene.turn_on");
  CHECK(command.entity_id == "scene.film");
  CHECK(command.name == "call_service");
  CHECK(command.data.members().empty());
  CHECK(command.request_id != board.activate("scene.film", 1000).request_id);
}

TEST_CASE("scenes: the highlight lasts a moment and then goes out") {
  SceneBoard board;
  board.activate("scene.film", 1000);
  CHECK(board.flashing(1000) == std::set<std::string>{"scene.film"});
  CHECK(board.flashing(1000 + SceneBoard::kFlashMs - 1) == std::set<std::string>{"scene.film"});
  CHECK(board.flashing(1000 + SceneBoard::kFlashMs).empty());
}

TEST_CASE("scenes: an error ack puts the highlight out, a success ack keeps it") {
  SceneBoard board;
  auto ok = board.activate("scene.film", 0);
  board.on_ack(ok.request_id, true);
  CHECK(board.flashing(10) == std::set<std::string>{"scene.film"});
  auto failed = board.activate("scene.essen", 0);
  board.on_ack(failed.request_id, false);
  CHECK(board.flashing(10) == std::set<std::string>{"scene.film"});
}

TEST_CASE("scenes: an ack for another request changes nothing, losing the link clears the highlight") {
  SceneBoard board;
  board.activate("scene.film", 0);
  board.on_ack("light-1", false);
  CHECK(board.flashing(10) == std::set<std::string>{"scene.film"});
  board.drop_pending();
  CHECK(board.flashing(10).empty());
}

TEST_CASE("scenes: names come from the hub and snapshots replace them") {
  SceneBoard board;
  board.apply_snapshot({scene("scene.film", "Film"), entity("light.a", proto::EntityKind::Light, "A", "on")});
  CHECK(board.names() == std::map<std::string, std::string>{{"scene.film", "Film"}});
  board.apply_delta({scene("scene.essen", "Essen")});
  CHECK(board.names().size() == 2);
  board.apply_snapshot({scene("scene.essen", "Essen")});
  CHECK(board.names().size() == 1);
  CHECK(board.names().count("scene.essen") == 1);
}

TEST_CASE("scenes: a scene the hub has not reported gets a readable name") {
  CHECK(SceneBoard::fallback_name("scene.movie_night") == "Movie night");
  CHECK(SceneBoard::fallback_name("TODO.scene_morgen") == "Scene morgen");
  CHECK(SceneBoard::fallback_name("scene.\xC3\xA4rger") == "\xC3\x84rger");
}

TEST_CASE("covers: a snapshot and a delta give the motion and position") {
  CoverBoard board;
  board.apply_snapshot({cover("cover.kuche", "open", 70), entity("light.kitchen", proto::EntityKind::Light, "k", "on")});
  REQUIRE(board.face("cover.kuche") != nullptr);
  CHECK(board.face("cover.kuche")->motion == CoverMotion::Open);
  CHECK(board.face("cover.kuche")->position == 70);
  CHECK(board.faces().size() == 1);
  board.apply_delta({cover("cover.kuche", "closing", 60)});
  CHECK(board.face("cover.kuche")->motion == CoverMotion::Closing);
  CHECK(board.face("cover.kuche")->position == 60);
}

TEST_CASE("covers: a snapshot replaces the covers, an unknown state is unavailable") {
  CoverBoard board;
  board.apply_snapshot({cover("cover.kuche", "open", std::nullopt), cover("cover.esstisch", "closed", 0)});
  board.apply_snapshot({cover("cover.esstisch", "closed", 0)});
  CHECK(board.faces().size() == 1);
  CHECK(CoverBoard::motion_of("unavailable") == CoverMotion::Unavailable);
  CHECK(CoverBoard::motion_of("unknown") == CoverMotion::Unavailable);
  CHECK(CoverBoard::motion_of("opening") == CoverMotion::Opening);
}

TEST_CASE("covers: a tap stops a moving cover and otherwise flips it") {
  auto face = [](CoverMotion m) { return CoverFace{"cover.kuche", m, std::nullopt}; };
  CoverFace opening = face(CoverMotion::Opening), closing = face(CoverMotion::Closing),
            closed = face(CoverMotion::Closed), open = face(CoverMotion::Open),
            gone = face(CoverMotion::Unavailable);
  CHECK(CoverBoard::tap_op(&opening) == CoverOp::Stop);
  CHECK(CoverBoard::tap_op(&closing) == CoverOp::Stop);
  CHECK(CoverBoard::tap_op(&closed) == CoverOp::Open);
  CHECK(CoverBoard::tap_op(&open) == CoverOp::Close);
  CHECK_FALSE(CoverBoard::tap_op(&gone).has_value());
  CHECK_FALSE(CoverBoard::tap_op(nullptr).has_value());
}

TEST_CASE("covers: a group shows a moving cover first, then an open one; unusable covers are ignored") {
  CoverFace closed{"cover.a", CoverMotion::Closed, 0};
  CoverFace open{"cover.b", CoverMotion::Open, 100};
  CoverFace closing{"cover.c", CoverMotion::Closing, 40};
  CoverFace opening{"cover.d", CoverMotion::Opening, 10};
  CoverFace gone{"cover.x", CoverMotion::Unavailable, std::nullopt};
  CHECK(CoverBoard::aggregate({&closed, &open, &closing})->motion == CoverMotion::Closing);
  CHECK(CoverBoard::aggregate({&closed, &open})->motion == CoverMotion::Open);
  CHECK(CoverBoard::aggregate({&closed, &closed})->motion == CoverMotion::Closed);
  CHECK(CoverBoard::aggregate({&open, &opening})->motion == CoverMotion::Opening);
  CHECK(CoverBoard::aggregate({nullptr, &gone, &open})->motion == CoverMotion::Open);
  CHECK_FALSE(CoverBoard::aggregate({nullptr, &gone}).has_value());
  CHECK_FALSE(CoverBoard::aggregate({}).has_value());
  CoverFace half{"cover.a", CoverMotion::Open, 50};
  CoverFace other{"cover.b", CoverMotion::Open, 20};
  CHECK(CoverBoard::aggregate({&half})->position == 50);
  CHECK_FALSE(CoverBoard::aggregate({&half, &other})->position.has_value());
}

TEST_CASE("covers: a command calls the cover service without data and with a new request id") {
  CoverBoard board;
  auto first = board.command(CoverOp::Close, "cover.kuche");
  auto second = board.command(CoverOp::Stop, "cover.kuche");
  CHECK(first.service == "cover.close_cover");
  CHECK(second.service == "cover.stop_cover");
  CHECK(first.name == "call_service");
  CHECK(first.data.members().empty());
  CHECK(first.request_id != second.request_id);
  CHECK(board.command(CoverOp::Open, "cover.kuche").service == "cover.open_cover");
  CHECK(cover_op_from_name("stop") == CoverOp::Stop);
  CHECK_FALSE(cover_op_from_name("bogus").has_value());
}

TEST_CASE("climate: the setpoint steps by half a degree and rolls back on an error") {
  ClimateBoard board;
  const std::string id = "climate.zuhause_zone_1_circuit_0_climate";
  proto::EntityState e = entity(id, proto::EntityKind::Climate, "Zuhause", "auto");
  e.current_temperature = 206;
  e.target_temperature = 210;
  e.hvac_action = "idle";
  board.apply_snapshot({e});
  auto command = board.set_target(id, 203);
  REQUIRE(command);
  CHECK(command->service == "climate.set_temperature");
  CHECK(command->data.find("temperature")->as_double() == doctest::Approx(20.5));
  CHECK(board.face(id)->target == 205);
  CHECK(text::climate::soll(board.face(id)->target) == "Soll 20,5\xC2\xB0");
  board.on_ack(command->request_id, false);
  CHECK(board.face(id)->target == 210);

  auto mode = board.set_mode(id, "heat");
  REQUIRE(mode);
  CHECK(mode->service == "climate.set_hvac_mode");
  CHECK(mode->data.find("hvac_mode")->as_string() == "heat");
  CHECK(board.face(id)->mode == "heat");
  CHECK(text::climate::mode_pill(board.face(id)->mode) == "HEIZEN");
  board.on_ack(mode->request_id, false);
  CHECK(board.face(id)->mode == "auto");
}

TEST_CASE("climate: a drag holds the finger across a delta, unavailable does not take commands") {
  ClimateBoard board;
  const std::string id = "climate.a";
  proto::EntityState e = entity(id, proto::EntityKind::Climate, "A", "heat");
  e.target_temperature = 200;
  board.apply_snapshot({e});
  board.begin_drag(id);
  board.preview(id, 233);
  CHECK(board.face(id)->target == 235);
  board.apply_delta({e});
  CHECK(board.face(id)->target == 235);
  board.end_drag(id);
  CHECK(board.face(id)->target == 200);

  e.state = "unavailable";
  board.apply_delta({e});
  CHECK(board.face(id)->unavailable);
  CHECK_FALSE(board.set_target(id, 210));
  CHECK_FALSE(board.set_mode(id, "off"));
}

TEST_CASE("panel: a scene tile runs its scene, a TODO id stays inert") {
  model::WidgetSpec tile;
  tile.id = "sz";
  tile.kind = "scene";
  tile.entity = {model::EntityRef::Kind::One, {"scene.film"}};
  CHECK(panel::scene_target(tile) == "scene.film");
  tile.entity.ids = {"TODO.scene_film"};
  CHECK_FALSE(panel::scene_target(tile).has_value());
}

TEST_CASE("panel: each pill of a scene bar runs its own scene") {
  model::WidgetSpec bar;
  bar.kind = "scene_bar";
  bar.entity = {model::EntityRef::Kind::Many, {"scene.a", "scene.b", "TODO.scene_c", "scene.d", "scene.e"}};
  CHECK(panel::scene_target(bar, 0) == "scene.a");
  CHECK(panel::scene_target(bar, 1) == "scene.b");
  CHECK_FALSE(panel::scene_target(bar, 2).has_value());
  CHECK(panel::scene_target(bar, 4) == "scene.e");
  CHECK_FALSE(panel::scene_target(bar, 5).has_value());
  CHECK_FALSE(panel::scene_target(bar, -1).has_value());
}

TEST_CASE("panel: cover buttons and actions") {
  model::WidgetSpec small;
  small.kind = "cover";
  small.w = 1;
  small.entity = {model::EntityRef::Kind::One, {"cover.kuche"}};
  CHECK(panel::cover_buttons(small).empty());
  auto covers_of = [](CoverMotion m) {
    return std::map<std::string, CoverFace>{{"cover.kuche", CoverFace{"cover.kuche", m, std::nullopt}}};
  };
  CHECK(panel::cover_action(small, covers_of(CoverMotion::Open))->op == CoverOp::Close);
  CHECK(panel::cover_action(small, covers_of(CoverMotion::Closed))->op == CoverOp::Open);
  CHECK(panel::cover_action(small, covers_of(CoverMotion::Closing))->op == CoverOp::Stop);
  CHECK_FALSE(panel::cover_action(small, covers_of(CoverMotion::Unavailable)).has_value());
  CHECK_FALSE(panel::cover_action(small, {}).has_value());

  model::WidgetSpec wide = small;
  wide.w = 2;
  wide.entity.ids = {"cover.esstisch"};
  CHECK(panel::cover_buttons(wide) == std::vector<CoverOp>{CoverOp::Open, CoverOp::Stop, CoverOp::Close});
  std::map<std::string, CoverFace> open{{"cover.esstisch", CoverFace{"cover.esstisch", CoverMotion::Open, 100}}};
  CHECK(panel::cover_action(wide, open, 0)->op == CoverOp::Open);
  CHECK(panel::cover_action(wide, open, 1)->op == CoverOp::Stop);
  CHECK(panel::cover_action(wide, open, 2)->op == CoverOp::Close);
  CHECK_FALSE(panel::cover_action(wide, open, 3).has_value());
  CHECK_FALSE(panel::cover_action(wide, open, -1).has_value());

  // the buttons option picks and orders the buttons; only unknown names fall back to the default
  wide.options.set("buttons", json::Value::array({json::Value::string("close"), json::Value::string("open"),
                                                  json::Value::string("bogus")}));
  CHECK(panel::cover_buttons(wide) == std::vector<CoverOp>{CoverOp::Close, CoverOp::Open});
  wide.options = json::Value::object();
  wide.options.set("buttons", json::Value::array({json::Value::string("bogus")}));
  CHECK(panel::cover_buttons(wide).size() == 3);
}

TEST_CASE("panel: a cover group runs the operation on every member, a TODO id does nothing") {
  model::WidgetSpec group;
  group.kind = "cover_group";
  group.w = 2;
  group.entity = {model::EntityRef::Kind::Many, {"cover.kuche", "cover.esstisch", "cover.wohnen_links"}};
  CHECK(panel::cover_buttons(group) == std::vector<CoverOp>{CoverOp::Open, CoverOp::Close});
  std::map<std::string, CoverFace> covers;
  for (const std::string& id : group.entity.ids) covers[id] = CoverFace{id, CoverMotion::Open, 100};
  auto action = panel::cover_action(group, covers, 1);
  REQUIRE(action);
  CHECK(action->op == CoverOp::Close);
  CHECK(action->entity_ids == group.entity.ids);

  model::WidgetSpec todo;
  todo.kind = "cover";
  todo.w = 1;
  todo.entity = {model::EntityRef::Kind::One, {"TODO.cover_kuche"}};
  std::map<std::string, CoverFace> todo_covers{{"TODO.cover_kuche", CoverFace{"TODO.cover_kuche", CoverMotion::Open, std::nullopt}}};
  CHECK_FALSE(panel::cover_action(todo, todo_covers).has_value());
}

TEST_CASE("panel: dimmer presets and the slider") {
  model::WidgetSpec light;
  light.kind = "light";
  CHECK(panel::large_presets(light) == std::vector<int>{0, 50, 100});
  CHECK(panel::overlay_presets(light) == std::vector<int>{0, 25, 50, 75, 100});
  light.options.set("presets", json::Value::array({json::Value::integer(10), json::Value::integer(90)}));
  CHECK(panel::large_presets(light) == std::vector<int>{10, 90});
  CHECK(panel::brightness_at(100, 500, 100) == 255);
  CHECK(panel::brightness_at(100, 500, 500) == 0);
  CHECK(panel::brightness_at(100, 500, 300) == 127);
  CHECK(panel::brightness_at(100, 500, 0) == 255);
  CHECK(panel::brightness_at(100, 500, 900) == 0);
  CHECK(panel::opens_details("climate"));
  CHECK(panel::opens_details("sensor"));
  CHECK(panel::opens_details("binary_sensor"));
  CHECK_FALSE(panel::opens_details("scene"));
  CHECK(panel::opens_assistant("habitat"));
  CHECK(panel::opens_assistant("assistant"));
  CHECK_FALSE(panel::opens_assistant("clock"));
}
