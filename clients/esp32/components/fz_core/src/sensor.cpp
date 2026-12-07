#include "fz/sensor.h"

#include "fz/psram_alloc.h"

#include <cstdint>

#include "fz/text.h"

namespace fz::client {

void SensorBoard::apply_snapshot(const std::vector<proto::EntityState>& entities) {
  sensors_.clear();
  apply_delta(entities);
}

void SensorBoard::apply_delta(const std::vector<proto::EntityState>& entities) {
  for (const proto::EntityState& e : entities) {
    bool binary = e.kind == proto::EntityKind::BinarySensor;
    if (e.kind != proto::EntityKind::Sensor && !binary) continue;
    SensorFace face;
    face.entity_id = to_std(e.id);
    face.name = to_std(e.name);
    face.state = to_std(e.state);
    face.unit = e.unit ? std::optional<std::string>(to_std(*e.unit)) : std::nullopt;
    face.device_class = e.device_class ? std::optional<std::string>(to_std(*e.device_class)) : std::nullopt;
    face.binary = binary;
    sensors_[to_std(e.id)] = std::move(face);
  }
}

const SensorFace* SensorBoard::face(const std::string& entity_id) const {
  auto it = sensors_.find(entity_id);
  return it == sensors_.end() ? nullptr : &it->second;
}

namespace sensor {

namespace {

constexpr std::size_t kMaxDigits = 15;  // a state with more is shown as the text it is

struct Decimal {
  bool negative = false;
  std::int64_t scaled = 0;  // the digits without the point
  int scale = 0;            // digits after the point
};

std::int64_t pow10(int n) {
  std::int64_t out = 1;
  for (int i = 0; i < n; ++i) out *= 10;
  return out;
}

// -?digits(.digits)? and nothing else.
std::optional<Decimal> parse(std::string_view state) {
  Decimal out;
  std::size_t at = 0;
  if (at < state.size() && state[at] == '-') {
    out.negative = true;
    ++at;
  }
  std::size_t digits = 0;
  bool point = false;
  for (; at < state.size(); ++at) {
    char c = state[at];
    if (c == '.' && !point && digits > 0) {
      point = true;
      if (at + 1 >= state.size()) return std::nullopt;  // "5."
      continue;
    }
    if (c < '0' || c > '9') return std::nullopt;
    if (++digits > kMaxDigits) return std::nullopt;
    out.scaled = out.scaled * 10 + (c - '0');
    if (point) ++out.scale;
  }
  if (digits == 0) return std::nullopt;
  if (out.scaled == 0) out.negative = false;
  return out;
}

// `value` at `decimals` places, half away from zero.
Decimal round_to(Decimal value, int decimals) {
  if (value.scale > decimals) {
    std::int64_t divisor = pow10(value.scale - decimals);
    std::int64_t whole = value.scaled / divisor;
    if ((value.scaled % divisor) * 2 >= divisor) ++whole;
    value.scaled = whole;
  } else if (value.scale < decimals) {
    value.scaled *= pow10(decimals - value.scale);
  }
  value.scale = decimals;
  if (value.scaled == 0) value.negative = false;
  return value;
}

std::string show(const Decimal& value) {
  std::int64_t unit = pow10(value.scale);
  std::string whole = std::to_string(value.scaled / unit);
  std::string grouped;
  for (std::size_t i = 0; i < whole.size(); ++i) {
    if (i > 0 && (whole.size() - i) % 3 == 0) grouped += '.';
    grouped += whole[i];
  }
  std::string out = value.negative ? "-" : "";
  out += grouped;
  if (value.scale > 0) {
    std::string fraction = std::to_string(value.scaled % unit);
    out += ',';
    out += std::string(static_cast<std::size_t>(value.scale) - fraction.size(), '0');
    out += fraction;
  }
  return out;
}

bool unusable(const std::string& state) { return state.empty() || state == "unavailable" || state == "unknown"; }

struct Words {
  const char* on;
  const char* off;
};

Words binary_words(const std::optional<std::string>& device_class) {
  const std::string c = device_class.value_or("");
  if (c == "door" || c == "window" || c == "garage_door" || c == "opening" || c == "lock") return {"Offen", "Zu"};
  if (c == "motion" || c == "moving") return {"Bewegung", "Ruhe"};
  if (c == "occupancy") return {"Belegt", "Frei"};
  if (c == "moisture") return {"Nass", "Trocken"};
  if (c == "smoke") return {"Rauch", "OK"};
  if (c == "battery") return {"Schwach", "OK"};
  if (c == "connectivity") return {"Online", "Offline"};
  if (c == "problem") return {"Problem", "OK"};
  return {text::labels::kOn, text::labels::kOff};
}

}  // namespace

std::optional<std::string> number(std::string_view state, std::optional<int> decimals) {
  std::optional<Decimal> parsed = parse(state);
  if (!parsed) return std::nullopt;
  if (decimals) {
    int places = *decimals < 0 ? 0 : *decimals > 3 ? 3 : *decimals;
    return show(round_to(*parsed, places));
  }
  Decimal shown = round_to(*parsed, parsed->scale < 1 ? parsed->scale : 1);
  if (shown.scaled / pow10(shown.scale) >= 1000) shown = round_to(*parsed, 0);
  return show(shown);
}

SensorReading reading(const SensorFace* face, const std::optional<std::string>& unit, std::optional<int> decimals) {
  SensorReading out;
  if (face == nullptr || unusable(face->state)) {
    out.value = text::labels::kUnavailable;
    out.unavailable = true;
    return out;
  }
  if (face->binary) {
    Words words = binary_words(face->device_class);
    if (face->state == "on") {
      out.value = words.on;
      out.active = true;
    } else if (face->state == "off") {
      out.value = words.off;
    } else {
      out.value = text::labels::kUnavailable;
      out.unavailable = true;
    }
    return out;
  }
  std::optional<std::string> shown = number(face->state, decimals);
  out.value = shown ? *shown : face->state;
  out.unit = unit ? *unit : face->unit.value_or("");
  return out;
}

std::string icon(const SensorFace* face) {
  const std::string c = face != nullptr ? face->device_class.value_or("") : "";
  if (c == "temperature") return "thermometer";
  if (c == "humidity" || c == "moisture") return "droplet";
  if (c == "power" || c == "energy" || c == "voltage" || c == "current") return "zap";
  if (c == "illuminance") return "sun";
  if (c == "door" || c == "window" || c == "garage_door" || c == "opening" || c == "lock") return "door-open";
  if (c == "motion" || c == "moving" || c == "occupancy" || c == "presence") return "activity";
  return "gauge";
}

std::vector<std::string> detail_lines(const SensorFace* face, const SensorReading& reading) {
  std::vector<std::string> lines;
  std::string state = reading.value;
  if (!reading.unit.empty()) state += " " + reading.unit;
  lines.push_back(std::string(text::labels::kState) + ": " + state);
  if (face != nullptr && face->device_class) lines.push_back(std::string(text::labels::kClass) + ": " + *face->device_class);
  return lines;
}

float unit_gap(std::string_view unit) {
  if (unit == "%" || unit.substr(0, 2) == "\xC2\xB0") return 2.0f;  // ° is C2 B0 in UTF-8
  return 6.0f;
}

}  // namespace sensor

}  // namespace fz::client
