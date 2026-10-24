// Sensors and binary sensors as the sensor tile shows them. Ported to the Android frame as
// SensorBoard.kt; both run design/widgets/conformance/sensor.json.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fz/proto.h"

namespace fz::client {

struct SensorFace {
  std::string entity_id;
  std::string name;
  std::string state;  // Home Assistant's own text: "21.5", "on", "unavailable"
  std::optional<std::string> unit;
  std::optional<std::string> device_class;
  bool binary = false;
};

// The sensors and binary sensors the hub reported. They have no commands and nothing optimistic.
class SensorBoard {
 public:
  void apply_snapshot(const std::vector<proto::EntityState>& entities);
  void apply_delta(const std::vector<proto::EntityState>& entities);
  const std::map<std::string, SensorFace>& faces() const { return sensors_; }
  const SensorFace* face(const std::string& entity_id) const;

 private:
  std::map<std::string, SensorFace> sensors_;
};

// What a sensor tile shows.
struct SensorReading {
  std::string value;  // "21,5", "1.523", "Offen", "—"
  std::string unit;   // "°C"; empty for a word, a text state without a unit, and "—"
  bool active = false;       // a binary sensor that is on: the tile lights up
  bool unavailable = false;  // not reported, `unavailable` or `unknown`: the tile fades
};

namespace sensor {

// The state as a German number: "1523.4" is "1.523" and "21.5" is "21,5". `decimals` is
// options.decimals (0 to 3). Without it the state's own decimals count, at most one, and a
// value of 1000 or more has none. Nullopt when the state is not a plain decimal number.
std::optional<std::string> number(std::string_view state, std::optional<int> decimals);

// `unit` is options.unit: when present it replaces the entity's unit, and an empty one hides it.
SensorReading reading(const SensorFace* face, const std::optional<std::string>& unit,
                      std::optional<int> decimals);

// A Lucide name by device class: thermometer, droplet, zap, sun, door-open, activity, else gauge.
std::string icon(const SensorFace* face);

// The details sheet's lines for a sensor: "Zustand: 21,5 °C" and, when Home Assistant names
// one, "Klasse: temperature".
std::vector<std::string> detail_lines(const SensorFace* face, const SensorReading& reading);

// Pixels between the value and its unit: 2 for % and degrees, which hug the number, else 6.
float unit_gap(std::string_view unit);

}  // namespace sensor

}  // namespace fz::client
