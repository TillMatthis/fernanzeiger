// A scripted hub for the host tools and image tests: it greets a real client::Session with the
// messages the hub would send (snapshot, config with profile and template, forecast, calendar),
// with entity states, weather and events that exercise every widget. The time is fixed at
// Thursday, 15 October 2026, 11:07 in Berlin, so pictures are the same on every run.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "fz/json.h"
#include "fz/model.h"
#include "fz/proto.h"
#include "fz/session.h"
#include "fz/time.h"

namespace demo {

using namespace fz;

inline time::Zone zone() { return time::Zone::central_europe(); }
inline std::int64_t at(int day, int hour, int minute) { return time::ms_from_civil(2026, 10, day, hour, minute, 0, 0, zone()); }
inline std::int64_t wall() { return at(15, 11, 7); }

inline proto::EntityState entity(const std::string& id, proto::EntityKind kind, const std::string& name, const std::string& state) {
  proto::EntityState e;
  e.id = id;
  e.kind = kind;
  e.name = name;
  e.state = state;
  return e;
}

inline std::vector<proto::EntityState> entities() {
  using K = proto::EntityKind;
  std::vector<proto::EntityState> out;
  auto light = [&](const std::string& id, const std::string& name, bool on, std::optional<int> brightness) {
    proto::EntityState e = entity(id, K::Light, name, on ? "on" : "off");
    e.brightness = brightness;
    out.push_back(e);
  };
  light("light.essentials_gu10_7", "Küche Spots", true, 178);
  light("light.itius_e27_rgbw", "Esstisch", true, 102);
  light("light.essentials_gu10_8", "Stehlampe", false, 0);
  // Ground-floor room groups (kueche-flur / wand-7zoll-hochkant).
  light("light.flur", "Flur", true, 160);
  light("light.auffahrt", "Auffahrt", false, 0);
  light("light.wohnzimmer", "Wohnzimmer", true, 120);
  light("light.esszimmer", "Esszimmer", true, 102);
  light("light.kueche", "Küche", true, 178);
  light("light.buero", "Büro", false, 0);
  out.push_back(entity("switch.kueche_decke", K::Switch, "Küche Decke", "on"));
  out.push_back(entity("switch.sonoff_1002199870_1", K::Switch, "Küche Decke", "on"));
  out.push_back(entity("switch.sonoff_10020c9579_1", K::Switch, "Küche Arbeit", "off"));
  out.push_back(entity("switch.sonoff_10021936c7_1", K::Switch, "Wohnen Decke", "off"));
  out.push_back(entity("switch.sonoff_1002198678_1", K::Switch, "Wohnen Wand", "unavailable"));
  auto cover = [&](const std::string& id, const std::string& state, std::optional<int> position) {
    proto::EntityState e = entity(id, K::Cover, id, state);
    e.position = position;
    out.push_back(e);
  };
  cover("cover.kuche", "open", 70);
  cover("cover.esstisch", "closed", 0);
  cover("cover.wohnen_links", "closing", 40);
  cover("cover.flur", "open", 100);
  cover("cover.auffahrt", "closed", 0);
  cover("cover.buero", "open", 80);
  auto sensor = [&](const std::string& id, const std::string& name, const std::string& state, const char* unit,
                    const char* device_class) {
    proto::EntityState e = entity(id, K::Sensor, name, state);
    if (unit != nullptr) e.unit = unit;
    if (device_class != nullptr) e.device_class = device_class;
    out.push_back(e);
  };
  sensor("sensor.flur_temperatur", "Flur Temperatur", "21.54", "\xC2\xB0" "C", "temperature");
  sensor("sensor.luftfeuchte", "Luftfeuchte", "48", "%", "humidity");
  sensor("sensor.leistung", "Leistung", "1523.4", "W", "power");
  sensor("sensor.verbrauch", "Verbrauch", "12.345", "kWh", "energy");
  sensor("sensor.heizmodus", "Heizmodus", "Heizen", nullptr, nullptr);
  sensor("sensor.ausgefallen", "Au\xC3\x9F" "ensensor", "unavailable", "\xC2\xB0" "C", "temperature");
  out.push_back(entity("binary_sensor.haustuer", K::BinarySensor, "Haust\xC3\xBC" "r", "on"));
  out.back().device_class = "door";
  out.push_back(entity("binary_sensor.bewegung", K::BinarySensor, "Flur Bewegung", "off"));
  out.back().device_class = "motion";
  for (auto [id, name] : std::vector<std::pair<std::string, std::string>>{
           {"scene.morgen", "Guten Morgen"}, {"scene.essen", "Essen"}, {"scene.film", "Film"},
           {"scene.alles_aus", "Alles aus"}, {"scene.nacht", "Nacht"},
           {"scene.eg_morgen", "Guten Morgen"}, {"scene.eg_essen", "Essen"}, {"scene.eg_film", "Film"},
           {"scene.eg_alles_aus", "Alles aus"}, {"scene.eg_nacht", "Nacht"}}) {
    out.push_back(entity(id, K::Scene, name, "unknown"));
  }
  for (const std::string& id : {std::string("climate.zuhause"), std::string("climate.zuhause_zone_1_circuit_0_climate")}) {
    proto::EntityState c = entity(id, K::Climate, "Zuhause", "heat");
    c.current_temperature = 206;
    c.target_temperature = 210;
    c.hvac_action = "heating";
    out.push_back(c);
  }
  return out;
}

inline proto::ForecastSlot slot(const std::string& at, int temperature, const std::string& condition, std::optional<int> low = std::nullopt) {
  proto::ForecastSlot s;
  s.at = at;
  s.temperature = temperature;
  s.condition = condition;
  s.low = low;
  return s;
}

inline proto::Forecast forecast() {
  proto::ForecastReport r;
  r.entity_id = "weather.forecast_home";
  r.condition = "cloudy";
  r.temperature = 142;
  r.unit = "\xC2\xB0" "C";
  r.daily = {slot("2026-10-15", 152, "cloudy", 80), slot("2026-10-16", 138, "rainy", 90), slot("2026-10-17", 121, "partlycloudy", 60),
             slot("2026-10-18", 117, "sunny", 40)};
  r.hourly = {slot("2026-10-15T12:00:00+02:00", 145, "cloudy"), slot("2026-10-15T15:00:00+02:00", 132, "rainy"),
              slot("2026-10-15T18:00:00+02:00", 118, "rainy")};
  proto::Forecast f;
  f.reports = {r};
  return f;
}

inline proto::CalendarEvent event(const std::string& entity, const std::string& summary, std::int64_t start, std::int64_t end,
                                  bool all_day = false) {
  proto::CalendarEvent e;
  e.entity_id = entity;
  e.summary = summary;
  e.start_ms = start;
  e.end_ms = end;
  e.all_day = all_day;
  return e;
}

inline proto::Calendar calendar() {
  auto utc = [](int day) { return time::ms_from_civil(2026, 10, day, 0, 0, 0, 0, time::Zone::utc()); };
  proto::Calendar c;
  c.events = {
      event("calendar.stundenplan", "Schule", at(15, 7, 45), at(15, 13, 15)),
      event("calendar.familie", "Zahnarzt Lena", at(15, 14, 0), at(15, 15, 0)),
      event("calendar.familie", "Schwimmen", at(15, 16, 30), at(15, 17, 30)),
      event("calendar.martina_arbeit", "Sp\xC3\xA4tdienst", at(15, 13, 0), at(15, 21, 0)),
      event("calendar.stundenplan", "Schule", at(12, 7, 45), at(12, 13, 15)),
      event("calendar.stundenplan", "Schule", at(13, 7, 45), at(13, 12, 30)),
      event("calendar.stundenplan", "Schule", at(14, 7, 45), at(14, 13, 15)),
      event("calendar.martina_arbeit", "Fr\xC3\xBC" "hdienst", at(13, 6, 0), at(13, 14, 0)),
      event("calendar.familie", "Elternabend", at(13, 19, 0), at(13, 20, 30)),
      event("calendar.familie", "Fu\xC3\x9F" "ball", at(14, 17, 0), at(14, 18, 30)),
      event("calendar.familie", "Oma kommt", at(17, 15, 0), at(17, 18, 0)),
      event("calendar.familie", "Herbstferien", utc(16), utc(19), true),
  };
  return c;
}

// Plays the hub: numbers its messages from 1 like the real one.
struct Hub {
  proto::SeqGate gate;
  std::string text(const proto::Message& message) {
    proto::Envelope envelope;
    envelope.seq = gate.issue();
    envelope.message = message;
    return proto::serialize(envelope);
  }
};

// The template file as the hub sends it: without `profile`.
inline json::Value wire_template(const std::string& text) {
  json::ParseResult doc = json::parse(text);
  json::Value::Object& members = doc.value.members();
  members.erase(std::remove_if(members.begin(), members.end(), [](const auto& m) { return m.first == "profile"; }),
                members.end());
  return doc.value;
}

inline client::SessionConfig panel(const std::string& frame_id, int width, int height) {
  client::SessionConfig c;
  c.frame_id = frame_id;
  c.app_version = "0.1.0";
  c.screen = {width, height};
  return c;
}

// Connect and play the greeting: snapshot, config with the template, forecast, calendar.
inline void greet(client::Session& s, Hub& hub, const std::string& template_text, const std::string& profile_id) {
  s.begin_connect();
  s.connection_opened();
  proto::Snapshot snapshot;
  snapshot.entities = entities();
  snapshot.layout_id = "default";
  s.on_text(hub.text(snapshot));
  proto::Config config;
  config.profile = profile_id;
  config.template_json = wire_template(template_text);
  s.on_text(hub.text(config));
  s.on_text(hub.text(forecast()));
  s.on_text(hub.text(calendar()));
  s.take_actions();
}

}  // namespace demo
