// Runs design/widgets/conformance/sensor.json against fz::client::sensor. The Android runner is
// SensorConformanceTest.kt; design/widgets/sensor.md says what the cases mean.
#include <string>

#include "doctest.h"
#include "fz/json.h"
#include "fz/sensor.h"
#include "support.h"

using fz::json::Value;
using namespace fz::client;

namespace {

Value load() {
  auto parsed = fz::json::parse(support::read(support::repo("design/widgets/conformance/sensor.json")));
  REQUIRE_MESSAGE(parsed.ok, parsed.error);
  return std::move(parsed.value);
}

std::optional<int> decimals_of(const Value& node) {
  const Value* v = node.find("decimals");
  if (v == nullptr || v->is_null()) return std::nullopt;
  return static_cast<int>(v->as_double());
}

fz::proto::EntityState entity(const char* id, fz::proto::EntityKind kind, const char* state) {
  fz::proto::EntityState e;
  e.id = id;
  e.kind = kind;
  e.name = id;
  e.state = state;
  return e;
}

}  // namespace

TEST_CASE("sensor conformance: numbers") {
  Value file = load();
  const Value* numbers = file.find("numbers");
  REQUIRE(numbers != nullptr);
  CHECK(numbers->items().size() >= 30);
  for (const Value& c : numbers->items()) {
    const std::string state = fz::to_std(c.find("state")->as_string());
    std::optional<std::string> got = sensor::number(state, decimals_of(c));
    const Value* shows = c.find("shows");
    if (shows->is_null()) {
      CHECK_MESSAGE(!got.has_value(), "'" << state << "' is not a number, got " << got.value_or(""));
    } else {
      REQUIRE_MESSAGE(got.has_value(), "'" << state << "' is a number");
      CHECK_MESSAGE(*got == fz::to_std(shows->as_string()), "'" << state << "' shows " << *got);
    }
  }
}

TEST_CASE("sensor conformance: readings") {
  Value file = load();
  const Value* readings = file.find("readings");
  REQUIRE(readings != nullptr);
  CHECK(readings->items().size() >= 40);
  for (const Value& c : readings->items()) {
    const std::string name = fz::to_std(c.find("name")->as_string());
    SensorFace face;
    const SensorFace* shown = nullptr;
    if (!c.has("present") || c.find("present")->as_bool()) {
      face.entity_id = "sensor.test";
      face.binary = c.find("kind")->as_string() == "binary_sensor";
      face.state = fz::to_std(c.find("state")->as_string());
      if (const Value* v = c.find("unit")) face.unit = fz::to_std(v->as_string());
      if (const Value* v = c.find("device_class")) face.device_class = fz::to_std(v->as_string());
      shown = &face;
    }
    std::optional<std::string> unit;
    if (const Value* v = c.find("option_unit")) unit = fz::to_std(v->as_string());
    SensorReading got = sensor::reading(shown, unit, decimals_of(c));
    CHECK_MESSAGE(got.value == fz::to_std(c.find("value")->as_string()), name << ": value " << got.value);
    CHECK_MESSAGE(got.unit == fz::to_std(c.find("unit_shown")->as_string()), name << ": unit " << got.unit);
    CHECK_MESSAGE(got.active == c.find("active")->as_bool(), name << ": active");
    CHECK_MESSAGE(got.unavailable == c.find("unavailable")->as_bool(), name << ": unavailable");
  }
}

TEST_CASE("sensor conformance: icons and unit gaps") {
  Value file = load();
  for (const Value& c : file.find("icons")->items()) {
    SensorFace face;
    const Value* dc = c.find("device_class");
    if (!dc->is_null()) face.device_class = fz::to_std(dc->as_string());
    CHECK_MESSAGE(sensor::icon(&face) == fz::to_std(c.find("icon")->as_string()),
                  (dc->is_null() ? "none" : fz::to_std(dc->as_string())));
  }
  CHECK(sensor::icon(nullptr) == "gauge");
  for (const Value& c : file.find("gaps")->items()) {
    const std::string unit = fz::to_std(c.find("unit")->as_string());
    CHECK_MESSAGE(sensor::unit_gap(unit) == static_cast<float>(c.find("gap")->as_double()), unit);
  }
}

TEST_CASE("sensor board: a snapshot replaces, a delta merges, other kinds are ignored") {
  using fz::proto::EntityKind;
  SensorBoard board;
  auto temperature = entity("sensor.hall", EntityKind::Sensor, "21.5");
  temperature.unit = "\xC2\xB0" "C";
  temperature.device_class = "temperature";
  board.apply_snapshot({temperature, entity("binary_sensor.door", EntityKind::BinarySensor, "off"),
                        entity("light.kitchen", EntityKind::Light, "on")});
  CHECK(board.faces().size() == 2);
  REQUIRE(board.face("sensor.hall") != nullptr);
  CHECK(board.face("sensor.hall")->unit == std::string("\xC2\xB0" "C"));
  CHECK(!board.face("sensor.hall")->binary);
  REQUIRE(board.face("binary_sensor.door") != nullptr);
  CHECK(board.face("binary_sensor.door")->binary);
  CHECK(board.face("light.kitchen") == nullptr);

  auto warmer = entity("sensor.hall", EntityKind::Sensor, "22.0");
  board.apply_delta({warmer});
  CHECK(board.face("sensor.hall")->state == "22.0");
  CHECK(!board.face("sensor.hall")->unit.has_value());  // the hub sends the whole entity each time
  CHECK(board.face("binary_sensor.door") != nullptr);

  board.apply_snapshot({entity("sensor.other", EntityKind::Sensor, "1")});
  CHECK(board.faces().size() == 1);
  CHECK(board.face("sensor.hall") == nullptr);
}
