#include <algorithm>
#include <filesystem>
#include <set>

#include "doctest.h"
#include "fz/proto.h"
#include "support.h"

using namespace fz;

namespace {

const char* const kFixtures[] = {
    "ack.json",     "ack_ok.json",       "alert.json",         "assistant.json",
    "calendar.json", "command.json",     "config.json",        "entity_delta.json",
    "error.json",   "event.json",        "forecast.json",      "hello.json",
    "message_ack.json", "message_clear.json", "message_show.json", "pair.json",
    "paired.json", "pairing_expired.json", "pairing_failed.json", "pairing_pending.json",
    "play_sound.json", "snapshot.json",   "speak_done.json",   "speak_start.json",  "theme.json",
};

bool from_frame(const std::string& type) {
  return type == "hello" || type == "command" || type == "pair" || type == "event" ||
         type == "message_ack";
}

std::string expected_type(const std::string& name) {
  return name == "ack_ok.json" ? "ack" : name.substr(0, name.size() - 5);
}

}  // namespace

TEST_CASE("fixtures: the directory has exactly the files this test knows") {
  std::set<std::string> found;
  for (const auto& entry : std::filesystem::directory_iterator(support::repo("protocol/fixtures"))) {
    if (entry.path().extension() == ".json") found.insert(entry.path().filename().string());
  }
  std::set<std::string> expected(std::begin(kFixtures), std::end(kFixtures));
  CHECK(found == expected);
}

TEST_CASE("fixtures: every message parses and writes back to the same JSON") {
  for (const char* name : kFixtures) {
    CAPTURE(name);
    std::string raw = support::read(support::repo(std::string("protocol/fixtures/") + name));
    auto parsed = proto::parse(raw);
    REQUIRE_MESSAGE(parsed.ok(), parsed.error);
    CHECK(std::string(proto::type_name(parsed.envelope->message)) == expected_type(name));
    CHECK(parsed.envelope->v == 1);
    CHECK(parsed.envelope->seq >= 1);

    auto original = json::parse(raw);
    REQUIRE(original.ok);
    CHECK(proto::to_json(*parsed.envelope) == original.value);

    // And through text, to catch number formatting.
    auto again = proto::parse(proto::serialize(*parsed.envelope));
    REQUIRE_MESSAGE(again.ok(), again.error);
    CHECK(proto::to_json(*again.envelope) == original.value);
  }
}

TEST_CASE("fixtures: parse_from_hub refuses what only a frame sends") {
  for (const char* name : kFixtures) {
    CAPTURE(name);
    std::string raw = support::read(support::repo(std::string("protocol/fixtures/") + name));
    auto result = proto::parse_from_hub(raw);
    if (from_frame(expected_type(name))) {
      CHECK_FALSE(result.ok());
      CHECK(result.error == "wrong_direction");
    } else {
      CHECK_MESSAGE(result.ok(), result.error);
    }
  }
}

TEST_CASE("fixtures: the values the shared fixtures promise") {
  auto hello = proto::parse(support::read(support::repo("protocol/fixtures/hello.json")));
  const auto& h = std::get<proto::Hello>(hello.envelope->message);
  CHECK(h.frame_id == "panel-kitchen");
  CHECK(h.screen == proto::Screen{1280, 800});
  REQUIRE(h.features.size() == 1);
  CHECK(h.features[0] == proto::kFeatureLayoutProfile);

  auto snap = proto::parse(support::read(support::repo("protocol/fixtures/snapshot.json")));
  const auto& s = std::get<proto::Snapshot>(snap.envelope->message);
  REQUIRE(s.entities.size() == 4);
  CHECK(s.entities[1].kind == proto::EntityKind::Cover);
  CHECK(s.entities[1].position == 70);
  CHECK(s.entities[2].kind == proto::EntityKind::Sensor);
  CHECK(s.entities[2].state == "21.5");
  CHECK(s.entities[2].unit == "°C");
  CHECK(s.entities[2].device_class == "temperature");
  CHECK(s.entities[3].kind == proto::EntityKind::BinarySensor);
  CHECK(!s.entities[3].unit.has_value());
  CHECK(s.entities[3].device_class == "door");
  CHECK(s.layout_id == "default");

  auto config = proto::parse(support::read(support::repo("protocol/fixtures/config.json")));
  const auto& c = std::get<proto::Config>(config.envelope->message);
  CHECK(c.profile == "wall-1280x800");
  REQUIRE(c.template_json.has_value());
  CHECK(c.template_json->find("frame_id")->as_string() == "panel-kitchen");

  auto forecast = proto::parse(support::read(support::repo("protocol/fixtures/forecast.json")));
  const auto& f = std::get<proto::Forecast>(forecast.envelope->message);
  CHECK(f.reports[0].temperature == 140);
  CHECK(f.reports[0].daily[0].temperature == 152);
  CHECK(f.reports[0].daily[0].low == 80);
}

namespace {

std::string wrap(const std::string& type, const std::string& body, int v = 1, int seq = 1) {
  return "{\"t\":\"" + type + "\",\"v\":" + std::to_string(v) + ",\"seq\":" + std::to_string(seq) +
         ",\"body\":" + body + "}";
}

void rejects(const std::string& raw, const std::string& needle = "") {
  CAPTURE(raw);
  auto result = proto::parse(raw);
  CHECK_FALSE(result.ok());
  if (!needle.empty()) CHECK(result.error.find(needle) != std::string::npos);
}

}  // namespace

TEST_CASE("proto: the envelope is strict") {
  rejects(R"({"t":"ack","v":1,"seq":1})", "missing fields body");
  rejects(R"({"t":"ack","v":1,"seq":1,"body":{},"extra":1})", "unknown fields extra");
  rejects(wrap("ack", R"({"request_id":"a","ok":true})", 2), "unsupported protocol version 2");
  rejects(wrap("ack", R"({"request_id":"a","ok":true})", 1, 0), "seq 0 is reserved");
  rejects(R"({"t":"ack","v":1.5,"seq":1,"body":{}})", "must be an integer");
  rejects(wrap("nope", "{}"), "unknown message type nope");
  rejects(wrap("ack", "null"), "body must be an object");
  rejects("not json");
}

TEST_CASE("proto: unknown fields and null are rejected, optional fields are optional") {
  rejects(wrap("ack", R"({"request_id":"a","ok":true,"x":1})"), "unknown fields x");
  rejects(wrap("ack", R"({"request_id":"a","ok":false,"error":null})"), "omitted, not null");
  rejects(wrap("ack", R"({"request_id":"a","ok":true,"error":"late"})"), "omitted when ok is true");
  rejects(wrap("ack", R"({"request_id":"a","ok":false})"), "required when ok is false");
  rejects(wrap("ack", R"({"request_id":"","ok":true})"), "non-empty");
  CHECK(proto::parse(wrap("ack", R"({"request_id":"a","ok":true})")).ok());
}

TEST_CASE("proto: hello") {
  const std::string base = R"("frame_id":"f","app_version":"1","protocol_version":1,"screen":{"width":1024,"height":600})";
  CHECK(proto::parse(wrap("hello", "{" + base + "}")).ok());
  CHECK(proto::parse(wrap("hello", "{" + base + R"(,"features":["layout_profile","other"]})")).ok());
  rejects(wrap("hello", "{" + base + R"(,"features":["a","a"]})"), "twice");
  rejects(wrap("hello", "{" + base + R"(,"features":[""]})"), "non-empty");
  rejects(wrap("hello", "{" + base + R"(,"features":"layout_profile"})"), "array");
  rejects(wrap("hello", "{" + base + R"(,"features":null})"), "omitted, not null");
  rejects(wrap("hello", R"({"frame_id":"f","app_version":"1","protocol_version":1,"screen":{"width":0,"height":600}})"), "positive");
  std::string many = "[";
  for (int i = 0; i < 33; ++i) many += (i ? ",\"f" : "\"f") + std::to_string(i) + "\"";
  many += "]";
  rejects(wrap("hello", "{" + base + ",\"features\":" + many + "}"), "too many");
}

TEST_CASE("proto: a hello written by this client reads back, with and without features") {
  proto::Envelope envelope;
  envelope.seq = 1;
  proto::Hello hello;
  hello.frame_id = "wand-7zoll";
  hello.app_version = "0.1.0";
  hello.screen = {1024, 600};
  envelope.message = hello;
  std::string plain = proto::serialize(envelope);
  CHECK(plain.find("features") == std::string::npos);

  hello.features = {proto::kFeatureLayoutProfile};
  envelope.message = hello;
  std::string text = proto::serialize(envelope);
  auto back = proto::parse(text);
  REQUIRE_MESSAGE(back.ok(), back.error);
  CHECK(std::get<proto::Hello>(back.envelope->message).features == hello.features);
}

TEST_CASE("proto: entities") {
  // An entity of a kind this build does not know is skipped; the rest of the message survives.
  auto result = proto::parse(wrap("snapshot", R"({"entities":[
      {"id":"vacuum.hall","kind":"vacuum","name":"Hall","state":"docked","battery":80},
      {"id":"light.kitchen","kind":"light","name":"Kitchen","state":"on","brightness":128}],
      "layout":{"id":"default"}})"));
  REQUIRE_MESSAGE(result.ok(), result.error);
  const auto& snap = std::get<proto::Snapshot>(result.envelope->message);
  REQUIRE(snap.entities.size() == 1);
  CHECK(snap.entities[0].id == "light.kitchen");
  CHECK(snap.entities[0].brightness == 128);

  auto delta = [](const std::string& entity) {
    return wrap("entity_delta", "{\"entities\":[" + entity + "]}");
  };
  rejects(delta(R"({"id":"cover.k","kind":"cover","name":"R","state":"open","position":101})"), "position");
  rejects(delta(R"({"id":"light.k","kind":"light","name":"K","state":"on","brightness":256})"), "brightness");
  rejects(delta(R"({"id":"light.k","kind":"light","name":"K","state":"on","brightness":null})"), "omitted, not null");
  rejects(delta(R"({"id":"light.k","kind":"light","name":"K","state":"on","extra":1})"), "unknown fields");
  rejects(delta(R"({"id":"light.k","kind":"light","name":"","state":"on"})"), "non-empty");
  // Temperatures arrive as degrees and are kept in tenths.
  auto climate = proto::parse(delta(R"({"id":"climate.k","kind":"climate","name":"K","state":"heat","current_temperature":20.6,"target_temperature":21,"hvac_action":"heating"})"));
  REQUIRE_MESSAGE(climate.ok(), climate.error);
  const auto& e = std::get<proto::EntityDelta>(climate.envelope->message).entities[0];
  CHECK(e.current_temperature == 206);
  CHECK(e.target_temperature == 210);
}

TEST_CASE("proto: assistant, theme, message_show") {
  rejects(wrap("assistant", "{}"), "needs preset");
  rejects(wrap("assistant", R"({"look":{"x":1.2,"y":0}})"), "between 0 and 1");
  rejects(wrap("assistant", R"({"clock":"huge"})"), "unknown clock");
  rejects(wrap("assistant", R"({"preset":null})"), "omitted, not null");
  CHECK(proto::parse(wrap("assistant", R"({"clock":"small"})")).ok());
  rejects(wrap("theme", R"({"id":"d","background":"#12151","foreground":"#e8f0e6","accent":"#c4d4bc"})"), "#rrggbb");
  rejects(wrap("message_show", R"({"id":"m","text":"t","priority":"urgent","surface":"bubble","sender":"s","unread":1})"), "unknown priority");
  rejects(wrap("event", R"({"name":"swipe","widget_id":"w"})"), "unknown event name");
}

TEST_CASE("proto: play_sound") {
  auto ok = proto::parse(wrap("play_sound", R"({"sound":"chime","priority":"important"})"));
  REQUIRE_MESSAGE(ok.ok(), ok.error);
  const auto& ps = std::get<proto::PlaySound>(ok.envelope->message);
  CHECK(ps.sound == "chime");
  REQUIRE(ps.priority.has_value());
  CHECK(*ps.priority == proto::MessagePriority::Important);
  // Round trip.
  auto again = proto::parse(proto::serialize(*ok.envelope));
  REQUIRE(again.ok());
  CHECK(proto::to_json(*again.envelope) == proto::to_json(*ok.envelope));
  // Priority is optional.
  auto bare = proto::parse(wrap("play_sound", R"({"sound":"tick"})"));
  REQUIRE(bare.ok());
  CHECK(!std::get<proto::PlaySound>(bare.envelope->message).priority.has_value());
  rejects(wrap("play_sound", "{}"), "sound");
  rejects(wrap("play_sound", R"({"sound":""})"), "empty");
  rejects(wrap("play_sound", R"({"sound":"x","priority":"loud"})"), "unknown priority");
  rejects(wrap("play_sound", R"({"sound":"x","priority":null})"), "omitted, not null");  rejects(wrap("play_sound", R"({"sound":"x","priority":null})"), "omitted, not null");
}

TEST_CASE("proto: speak_start / speak_done") {
  auto ok = proto::parse(wrap("speak_start", R"({"text":"Hallo"})"));
  REQUIRE_MESSAGE(ok.ok(), ok.error);
  const auto& start = std::get<proto::SpeakStart>(ok.envelope->message);
  REQUIRE(start.text.has_value());
  CHECK(*start.text == "Hallo");
  auto again = proto::parse(proto::serialize(*ok.envelope));
  REQUIRE(again.ok());
  CHECK(proto::to_json(*again.envelope) == proto::to_json(*ok.envelope));
  auto bare = proto::parse(wrap("speak_start", "{}"));
  REQUIRE(bare.ok());
  CHECK(!std::get<proto::SpeakStart>(bare.envelope->message).text.has_value());
  auto done = proto::parse(wrap("speak_done", "{}"));
  REQUIRE(done.ok());
  CHECK(std::holds_alternative<proto::SpeakDone>(done.envelope->message));
  rejects(wrap("speak_start", R"({"text":null})"), "omitted, not null");
  rejects(wrap("speak_start", R"({"text":5})"), "must be a non-empty string");
}

TEST_CASE("proto: SeqGate starts at 1 and refuses gaps and replays") {
  proto::SeqGate gate;
  CHECK(gate.peek() == 1);
  CHECK_FALSE(gate.observe(2));
  CHECK(gate.peek() == 1);
  CHECK(gate.observe(1));
  CHECK_FALSE(gate.observe(1));
  CHECK(gate.observe(2));
  CHECK(gate.issue() == 3);
  CHECK(gate.issue() == 4);
}

TEST_CASE("proto: backoff doubles to the cap and resets") {
  proto::ReconnectBackoff backoff;
  std::int64_t last = 0;
  for (std::int64_t expected : {1000, 2000, 4000, 8000, 16000, 30000, 30000}) {
    last = backoff.next_delay_ms();
    CHECK(last == expected);
  }
  backoff.reset();
  CHECK(backoff.next_delay_ms() == 1000);
}
