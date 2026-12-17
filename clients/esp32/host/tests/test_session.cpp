// The session against a scripted hub: the rules of HubSocket.kt and FrameActivity.kt.
#include <algorithm>
#include <set>

#include "doctest.h"
#include "fz/session.h"
#include "support.h"

using namespace fz;
using namespace fz::client;

namespace {

// Plays the hub: numbers its messages from 1 like the real one.
struct ScriptedHub {
  proto::SeqGate gate;
  std::string text(const proto::Message& message) {
    proto::Envelope envelope;
    envelope.seq = gate.issue();
    envelope.message = message;
    return proto::serialize(envelope);
  }
  std::string raw_with_seq(const proto::Message& message, std::int64_t seq) {
    proto::Envelope envelope;
    envelope.seq = seq;
    envelope.message = message;
    return proto::serialize(envelope);
  }
};

SessionConfig panel() {
  SessionConfig c;
  c.frame_id = "wand-7zoll";
  c.app_version = "0.1.0";
  c.screen = {1024, 600};
  return c;
}

proto::EntityState light_state(const std::string& id, const std::string& state, std::optional<int> brightness = std::nullopt) {
  proto::EntityState e;
  e.id = id;
  e.kind = proto::EntityKind::Light;
  e.name = id;
  e.state = state;
  e.brightness = brightness;
  return e;
}

std::vector<Action> sends(const std::vector<Action>& actions) {
  std::vector<Action> out;
  for (const Action& a : actions) {
    if (a.kind == Action::Kind::Send) out.push_back(a);
  }
  return out;
}

bool has_kind(const std::vector<Action>& actions, Action::Kind kind) {
  return std::any_of(actions.begin(), actions.end(), [&](const Action& a) { return a.kind == kind; });
}

template <class T>
const T* find_event(const std::vector<Event>& events) {
  for (const Event& e : events) {
    if (const T* hit = std::get_if<T>(&e)) return hit;
  }
  return nullptr;
}

proto::Snapshot snapshot_of(std::vector<proto::EntityState> entities) {
  proto::Snapshot s;
  s.entities = std::move(entities);
  s.layout_id = "default";
  return s;
}

// The 7 inch template of the repository, as the hub would send it.
proto::Config wall_config(bool with_profile = true) {
  proto::Config c;
  c.night_mode = proto::NightMode::Auto;
  if (with_profile) c.profile = "wall-1024x600";
  auto doc = json::parse(support::read(support::repo("protocol/templates/wand-7zoll.json")));
  REQUIRE(doc.ok);
  // the wire never carries `profile` inside the template
  auto& members = doc.value.members();
  members.erase(std::remove_if(members.begin(), members.end(), [](const auto& m) { return m.first == "profile"; }), members.end());
  c.template_json = doc.value;
  return c;
}

// Connect and play the hub's greeting.
void greet(Session& s, ScriptedHub& hub, const std::vector<proto::EntityState>& entities = {}) {
  s.begin_connect();
  s.connection_opened();
  s.on_text(hub.text(snapshot_of(entities)));
  s.on_text(hub.text(wall_config()));
}

}  // namespace

TEST_CASE("session: dialing says connecting, opening sends hello with the features") {
  Session s(panel());
  CHECK(s.link() == Link::Disconnected);
  CHECK(s.profile().id == "wall-1024x600");  // chosen from the screen before the hub says anything
  s.begin_connect();
  CHECK(s.link() == Link::Connecting);
  s.connection_opened();
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 1);
  auto hello = proto::parse(sent[0].text);
  REQUIRE_MESSAGE(hello.ok(), hello.error);
  CHECK(hello.envelope->seq == 1);
  const auto& body = std::get<proto::Hello>(hello.envelope->message);
  CHECK(body.frame_id == "wand-7zoll");
  CHECK(body.screen == proto::Screen{1024, 600});
  CHECK(body.features == std::vector<std::string>{"layout_profile", "rest", "entity_units", "audio_out",
                                                 "ota", "assets"});
}

TEST_CASE("session: the snapshot makes it connected, the config brings the template") {
  Session s(panel());
  ScriptedHub hub;
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  s.take_events();
  s.on_text(hub.text(snapshot_of({light_state("light.a", "on")})));
  CHECK(s.link() == Link::Connected);
  CHECK(s.entity_count() == 1);
  auto events = s.take_events();
  const LinkChanged* link = find_event<LinkChanged>(events);
  REQUIRE(link != nullptr);
  CHECK(link->link == Link::Connected);
  CHECK(link->entities == 1);
  CHECK(s.frame_template() == nullptr);

  s.on_text(hub.text(wall_config()));
  REQUIRE(s.frame_template() != nullptr);
  CHECK(s.frame_template()->frame_id == "wand-7zoll");
  events = s.take_events();
  const ConfigApplied* applied = find_event<ConfigApplied>(events);
  REQUIRE(applied != nullptr);
  CHECK(applied->template_changed);
  CHECK(applied->profile_id == "wall-1024x600");
}

TEST_CASE("session: live_set_ready after snapshot then config; clears on reconnect") {
  Session s(panel());
  ScriptedHub hub;
  CHECK_FALSE(s.live_set_ready());
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  CHECK_FALSE(s.live_set_ready());
  s.on_text(hub.text(snapshot_of({light_state("light.a", "on")})));
  CHECK_FALSE(s.live_set_ready());
  s.on_text(hub.text(wall_config()));
  CHECK(s.live_set_ready());
  s.begin_connect();
  CHECK_FALSE(s.live_set_ready());
}

TEST_CASE("session: a delta merges, a snapshot replaces") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub, {light_state("light.a", "on"), light_state("light.b", "off")});
  proto::EntityDelta delta;
  delta.entities = {light_state("light.b", "on"), light_state("light.c", "on")};
  s.on_text(hub.text(delta));
  CHECK(s.entity_count() == 3);
  CHECK(s.entity("light.b")->state == "on");
  s.on_text(hub.text(snapshot_of({light_state("light.a", "off")})));
  CHECK(s.entity_count() == 1);
  CHECK(s.entity("light.c") == nullptr);
}

TEST_CASE("session: a toggle sends a command, an error ack reverts it") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub, {light_state("light.kueche_spots", "off")});
  const model::WidgetSpec spots = [&] {
    model::WidgetSpec w;
    w.id = "spots";
    w.kind = "light";
    w.entity.kind = model::EntityRef::Kind::One;
    w.entity.ids = {"light.kueche_spots"};
    return w;
  }();
  // the wall template has TODO ids; use a template with the real one
  model::FrameTemplate t;
  t.frame_id = "x";
  model::PageSpec page;
  page.id = "home";
  page.title = "Home";
  page.widgets = {spots};
  t.pages = {page};
  s.tiles().apply_template(t);
  s.tiles().apply_snapshot({light_state("light.kueche_spots", "off")});
  s.take_actions();

  CHECK(s.toggle(spots));
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 1);
  auto parsed = proto::parse(sent[0].text);
  REQUIRE(parsed.ok());
  CHECK(parsed.envelope->seq == 2);  // hello was 1
  const auto& command = std::get<proto::Command>(parsed.envelope->message);
  CHECK(command.service == "light.turn_on");
  CHECK(s.tiles().face(spots)->on);

  proto::Ack ack;
  ack.request_id = command.request_id;
  ack.ok = false;
  ack.error = "home_assistant_unavailable";
  s.on_text(hub.text(ack));
  CHECK_FALSE(s.tiles().face(spots)->on);
  CHECK(find_event<AckReceived>(s.take_events()) != nullptr);
}

TEST_CASE("session: a gesture with no socket reverts at once") {
  Session s(panel());
  model::WidgetSpec w;
  w.id = "k";
  w.kind = "light";
  w.entity.kind = model::EntityRef::Kind::One;
  w.entity.ids = {"light.k"};
  model::FrameTemplate t;
  t.frame_id = "x";
  model::PageSpec page;
  page.id = "home";
  page.title = "Home";
  page.widgets = {w};
  t.pages = {page};
  s.tiles().apply_template(t);
  CHECK_FALSE(s.toggle(w));
  CHECK_FALSE(s.tiles().face(w)->on);
}

TEST_CASE("session: losing the link drops optimistic state and asks to dial again, with backoff") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_actions();
  s.connection_closed();
  CHECK(s.link() == Link::Disconnected);
  auto actions = s.take_actions();
  REQUIRE(actions.size() == 1);
  CHECK(actions[0].kind == Action::Kind::Dial);
  CHECK(actions[0].delay_ms == 1000);

  // the dial fails twice before it opens
  s.begin_connect();
  s.connection_closed();
  CHECK(s.take_actions()[0].delay_ms == 2000);
  s.begin_connect();
  s.connection_closed();
  CHECK(s.take_actions()[0].delay_ms == 4000);
  // an open resets it
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  s.connection_closed();
  CHECK(s.take_actions()[0].delay_ms == 1000);
}

TEST_CASE("session: the cached template survives the link") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  REQUIRE(s.frame_template() != nullptr);
  s.connection_closed();
  CHECK(s.frame_template() != nullptr);  // drawn from the cache while the hub is away
}

TEST_CASE("session: a sequence gap closes the socket and dials again") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_actions();
  proto::EntityDelta delta;
  delta.entities = {light_state("light.a", "on")};
  s.on_text(hub.raw_with_seq(delta, 9));
  auto actions = s.take_actions();
  CHECK(has_kind(actions, Action::Kind::Close));
  CHECK(has_kind(actions, Action::Kind::Dial));
  CHECK(s.link() == Link::Disconnected);
  CHECK(s.entity("light.a") == nullptr);
  // The transport reports the close that follows; nothing more is asked of it.
  s.connection_closed();
  CHECK(s.take_actions().empty());
}

TEST_CASE("session: a version error ends the session without a redial") {
  Session s(panel());
  ScriptedHub hub;
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  proto::Error error;
  error.code = proto::ErrorCode::VersionMismatch;
  error.text = "unsupported protocol version";
  error.peer_v = 2;
  s.on_text(hub.text(error));
  auto actions = s.take_actions();
  CHECK(has_kind(actions, Action::Kind::Close));
  CHECK_FALSE(has_kind(actions, Action::Kind::Dial));
  CHECK(s.held());
  CHECK(s.link() == Link::Disconnected);

  // a text with another version does the same
  Session t(panel());
  t.begin_connect();
  t.connection_opened();
  t.take_actions();
  t.on_text(R"({"t":"snapshot","v":2,"seq":1,"body":{}})");
  CHECK(t.held());
  CHECK_FALSE(has_kind(t.take_actions(), Action::Kind::Dial));
}

TEST_CASE("session: a frame-only message from the hub closes the socket and dials again") {
  Session s(panel());
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  s.on_text(R"({"t":"hello","v":1,"seq":1,"body":null})");
  auto actions = s.take_actions();
  CHECK(has_kind(actions, Action::Kind::Close));
  CHECK(has_kind(actions, Action::Kind::Dial));
}

TEST_CASE("session: text that does not read is ignored") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_actions();
  s.take_events();
  s.on_text("not json");
  s.on_text(R"({"t":"nope","v":1,"seq":3,"body":{}})");
  CHECK(s.take_actions().empty());
  CHECK(s.link() == Link::Connected);
}

TEST_CASE("session: stop holds the link") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_actions();
  s.stop();
  CHECK(s.held());
  CHECK(s.link() == Link::Disconnected);
  auto actions = s.take_actions();
  CHECK(has_kind(actions, Action::Kind::Close));
  s.connection_closed();
  CHECK_FALSE(has_kind(s.take_actions(), Action::Kind::Dial));
}

TEST_CASE("session: a template that does not fit the profile is rejected and the old one stays") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_events();
  proto::Config bad = wall_config();
  // 6x4 grid widget on the 5x3 profile
  auto doc = json::parse(R"({"version":1,"frame_id":"other","pages":[{"id":"p","title":"P","type":"grid","widgets":[{"id":"w","kind":"light","entity_id":null,"col":0,"row":0,"w":6,"h":4}]}],"rail":[],"idle":{"home_page":"p"},"night":{"lux_on":1,"lux_off":2,"delay_s":3}})");
  REQUIRE(doc.ok);
  bad.template_json = doc.value;
  s.on_text(hub.text(bad));
  CHECK(s.frame_template()->frame_id == "wand-7zoll");
  auto events = s.take_events();
  REQUIRE(find_event<TemplateRejected>(events) != nullptr);
  CHECK(find_event<TemplateRejected>(events)->reason.find("has size 6x4") != std::string::npos);
  const ConfigApplied* applied = find_event<ConfigApplied>(events);
  REQUIRE(applied != nullptr);
  CHECK_FALSE(applied->template_changed);
}

TEST_CASE("session: an unknown profile id keeps what the frame has") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_events();
  proto::Config future = wall_config();
  future.profile = "room-480x320";
  s.on_text(hub.text(future));
  CHECK(s.profile().id == "wall-1024x600");
  CHECK(find_event<TemplateRejected>(s.take_events()) != nullptr);
}

TEST_CASE("session: a config without a template keeps the cached one, and night mode is stored") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  proto::Config bare;
  bare.night_mode = proto::NightMode::On;
  s.on_text(hub.text(bare));
  CHECK(s.night_mode() == proto::NightMode::On);
  CHECK(s.frame_template() != nullptr);
}

TEST_CASE("session: the cache round-trips") {
  Session first(panel());
  ScriptedHub hub;
  greet(first, hub);
  auto cache = first.export_cache();
  REQUIRE(cache.has_value());
  CHECK(cache->profile_id == "wall-1024x600");

  Session second(panel());
  CHECK(second.frame_template() == nullptr);
  REQUIRE(second.import_cache(*cache));
  REQUIRE(second.frame_template() != nullptr);
  CHECK(second.frame_template()->frame_id == "wand-7zoll");
  CHECK_FALSE(second.import_cache(Cache{"nope", cache->template_json}));
  CHECK_FALSE(second.import_cache(Cache{"wall-1024x600", "{"}));
  CHECK_FALSE(second.import_cache(Cache{"wall-1280x800", cache->template_json}));  // wrong grid for it
  CHECK(second.frame_template()->frame_id == "wand-7zoll");  // a failed import changes nothing
}

TEST_CASE("session: assistant cues, messages and acks reach the UI, and taps go out") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_actions();
  s.take_events();
  proto::Assistant cue;
  cue.preset = "freut_sich";
  s.on_text(hub.text(cue));
  proto::MessageShow show;
  show.id = "m1";
  show.text = "Door";
  show.sender = "api";
  show.unread = 1;
  s.on_text(hub.text(show));
  proto::PlaySound sound;
  sound.sound = "chime";
  sound.priority = proto::MessagePriority::Important;
  s.on_text(hub.text(sound));
  proto::SpeakStart speak;
  speak.text = "Hallo";
  s.on_text(hub.text(speak));
  s.on_text(hub.text(proto::SpeakDone{}));
  auto events = s.take_events();
  REQUIRE(find_event<AssistantCue>(events) != nullptr);
  CHECK(find_event<AssistantCue>(events)->cue.preset == "freut_sich");
  REQUIRE(find_event<MessageShown>(events) != nullptr);
  REQUIRE(find_event<SoundCue>(events) != nullptr);
  CHECK(find_event<SoundCue>(events)->sound.sound == "chime");
  REQUIRE(find_event<SpeakStarted>(events) != nullptr);
  CHECK(find_event<SpeakStarted>(events)->start.text.value_or("") == "Hallo");
  CHECK(find_event<SpeakEnded>(events) != nullptr);

  CHECK(s.send_tap("home/assistent"));
  CHECK(s.send_message_ack("m1"));
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 2);
  CHECK(std::get<proto::Event>(proto::parse(sent[0].text).envelope->message).widget_id == "home/assistent");
  CHECK(std::get<proto::MessageAck>(proto::parse(sent[1].text).envelope->message).id == "m1");
}

TEST_CASE("session: binary frames reach the speak sink only between speak_start and speak_done") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  s.take_actions();
  s.take_events();

  std::vector<std::uint8_t> heard;
  s.set_speak_sink([&](const std::uint8_t* d, std::size_t n) { heard.insert(heard.end(), d, d + n); });

  const std::uint8_t pcm[] = {1, 2, 3, 4};
  s.on_binary(pcm, sizeof(pcm));  // no speak_start yet: dropped
  CHECK_FALSE(s.speaking());
  CHECK(heard.empty());

  proto::SpeakStart speak;
  speak.text = "Hallo";
  s.on_text(hub.text(speak));
  CHECK(s.speaking());
  s.on_binary(pcm, sizeof(pcm));
  s.on_binary(pcm, sizeof(pcm));
  CHECK(heard == std::vector<std::uint8_t>({1, 2, 3, 4, 1, 2, 3, 4}));

  s.on_text(hub.text(proto::SpeakDone{}));
  CHECK_FALSE(s.speaking());
  s.on_binary(pcm, sizeof(pcm));  // after speak_done: dropped
  CHECK(heard.size() == 8);

  // a lost link mid-stream stops the sink as well
  s.on_text(hub.text(speak));
  CHECK(s.speaking());
  s.connection_closed();
  CHECK_FALSE(s.speaking());
  s.on_binary(pcm, sizeof(pcm));
  CHECK(heard.size() == 8);
}

TEST_CASE("session: it runs the whole recorded greeting from the fixtures") {
  // The fixtures are one message each, numbered as examples; play the hub-to-frame ones in
  // order with proper numbers and check nothing is refused.
  Session s(panel());
  ScriptedHub hub;
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  for (const char* name : {"snapshot", "entity_delta", "alert", "forecast", "calendar", "theme", "assistant",
                           "message_show", "message_clear", "play_sound", "speak_start", "speak_done", "ack_ok"}) {
    auto parsed = proto::parse(support::read(support::repo(std::string("protocol/fixtures/") + name + ".json")));
    REQUIRE_MESSAGE(parsed.ok(), name << ": " << parsed.error);
    s.on_text(hub.text(parsed.envelope->message));
    CHECK_MESSAGE(s.link() != Link::Disconnected, name);
  }
  CHECK(s.link() == Link::Connected);
  CHECK(s.take_actions().empty());
}

namespace {

proto::EntityState scene_state(const std::string& id) {
  proto::EntityState e;
  e.id = id;
  e.kind = proto::EntityKind::Scene;
  e.name = "Film";
  e.state = "unknown";
  return e;
}

proto::EntityState cover_state(const std::string& id, const std::string& state) {
  proto::EntityState e;
  e.id = id;
  e.kind = proto::EntityKind::Cover;
  e.name = id;
  e.state = state;
  return e;
}

proto::EntityState climate_state(const std::string& id, int target) {
  proto::EntityState e;
  e.id = id;
  e.kind = proto::EntityKind::Climate;
  e.name = id;
  e.state = "auto";
  e.target_temperature = target;
  return e;
}

proto::Command command_of(const Action& action) {
  auto parsed = proto::parse(action.text);
  REQUIRE_MESSAGE(parsed.ok(), parsed.error);
  return std::get<proto::Command>(parsed.envelope->message);
}

}  // namespace

TEST_CASE("session: scenes, covers and climate learn from snapshots and deltas") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub, {scene_state("scene.film"), cover_state("cover.kuche", "open"), climate_state("climate.a", 210)});
  CHECK(s.scenes().names().count("scene.film") == 1);
  REQUIRE(s.covers().face("cover.kuche") != nullptr);
  CHECK(s.covers().face("cover.kuche")->motion == CoverMotion::Open);
  REQUIRE(s.climate().face("climate.a").has_value());
  CHECK(s.climate().face("climate.a")->target == 210);

  proto::EntityDelta delta;
  delta.entities = {cover_state("cover.kuche", "closing")};
  s.on_text(hub.text(delta));
  CHECK(s.covers().face("cover.kuche")->motion == CoverMotion::Closing);
  s.on_text(hub.text(snapshot_of({light_state("light.a", "on")})));
  CHECK(s.covers().faces().empty());
  CHECK(s.scenes().names().empty());
}

TEST_CASE("session: a scene tap sends scene.turn_on, and without a socket the highlight goes out") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub, {scene_state("scene.film")});
  s.take_actions();
  CHECK(s.activate_scene("scene.film", 1000));
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 1);
  CHECK(command_of(sent[0]).service == "scene.turn_on");
  CHECK(command_of(sent[0]).entity_id == "scene.film");
  CHECK(s.scenes().flashing(1100) == std::set<std::string>{"scene.film"});

  Session offline(panel());
  CHECK_FALSE(offline.activate_scene("scene.film", 1000));
  CHECK(offline.scenes().flashing(1001).empty());
}

TEST_CASE("session: a cover group sends one command per member") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub, {cover_state("cover.a", "open"), cover_state("cover.b", "open")});
  s.take_actions();
  CHECK(s.cover_command(CoverOp::Close, {"cover.a", "cover.b"}));
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 2);
  CHECK(command_of(sent[0]).service == "cover.close_cover");
  CHECK(command_of(sent[0]).entity_id == "cover.a");
  CHECK(command_of(sent[1]).entity_id == "cover.b");
  CHECK_FALSE(s.cover_command(CoverOp::Close, {}));
  Session offline(panel());
  CHECK_FALSE(offline.cover_command(CoverOp::Open, {"cover.a"}));
}

TEST_CASE("session: climate changes are optimistic, roll back on an error ack and on a lost link") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub, {climate_state("climate.a", 210)});
  s.take_actions();
  CHECK(s.set_climate_target("climate.a", 203));
  CHECK(s.climate().face("climate.a")->target == 205);
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 1);
  proto::Command command = command_of(sent[0]);
  CHECK(command.service == "climate.set_temperature");
  proto::Ack ack;
  ack.request_id = command.request_id;
  ack.ok = false;
  ack.error = "home_assistant_unavailable";
  s.on_text(hub.text(ack));
  CHECK(s.climate().face("climate.a")->target == 210);

  CHECK(s.set_climate_mode("climate.a", "heat"));
  CHECK(s.climate().face("climate.a")->mode == "heat");
  s.connection_closed();  // nobody will ack it now
  CHECK(s.climate().face("climate.a")->mode == "auto");
  CHECK_FALSE(s.set_climate_target("climate.a", 220));
  CHECK(s.climate().face("climate.a")->target == 210);
  CHECK_FALSE(s.set_climate_target("climate.unknown", 220));
}

TEST_CASE("session: the last forecast and calendar replace the ones before") {
  Session s(panel());
  ScriptedHub hub;
  greet(s, hub);
  proto::Forecast forecast;
  forecast.reports.push_back(proto::ForecastReport{"weather.home", "sunny", 150, std::nullopt, {}, {}});
  s.on_text(hub.text(forecast));
  REQUIRE(s.forecast().reports.size() == 1);
  CHECK(s.forecast().reports[0].condition == "sunny");
  CHECK(find_event<ForecastReceived>(s.take_events()) != nullptr);
  forecast.reports[0].condition = "rainy";
  s.on_text(hub.text(forecast));
  CHECK(s.forecast().reports[0].condition == "rainy");

  proto::Calendar calendar;
  proto::CalendarEvent event;
  event.entity_id = "calendar.familie";
  event.summary = "Schule";
  calendar.events = {event};
  s.on_text(hub.text(calendar));
  REQUIRE(s.calendar().events.size() == 1);
  s.on_text(hub.text(proto::Calendar{}));
  CHECK(s.calendar().events.empty());
}

TEST_CASE("session: a template that arrives after the snapshot shows the states the snapshot had") {
  Session s(panel());
  ScriptedHub hub;
  s.begin_connect();
  s.connection_opened();
  proto::EntityState spots = light_state("light.kueche_spots", "on", 178);
  s.on_text(hub.text(snapshot_of({spots})));
  // the config with a template that has this light comes second, as from the real hub
  proto::Config c = wall_config();
  auto& page = const_cast<json::Value&>(c.template_json->find("pages")->items()[0]);
  auto& widgets = const_cast<json::Value::Array&>(page.find("widgets")->items());
  for (json::Value& w : widgets) {
    if (w.find("id")->as_string() == "licht_gruppe_1") {
      for (auto& m : w.members()) {
        if (m.first == "entity_id") m.second = json::Value::string("light.kueche_spots");
      }
    }
  }
  s.on_text(hub.text(c));
  REQUIRE(s.frame_template() != nullptr);
  auto faces = s.tiles().faces(s.frame_template());
  REQUIRE(faces.count("home/licht_gruppe_1") == 1);
  CHECK(faces["home/licht_gruppe_1"].on);
  CHECK(faces["home/licht_gruppe_1"].dimmer);
  CHECK(faces["home/licht_gruppe_1"].brightness == 178);
}

TEST_CASE("session: without a token the hello asks to pair, and pairing completes") {
  Session s(panel());
  s.begin_connect();
  s.connection_opened();
  auto sent = sends(s.take_actions());
  REQUIRE(sent.size() == 1);
  auto hello = proto::parse(sent[0].text);
  REQUIRE(hello.ok());
  const auto& hello_body = std::get<proto::Hello>(hello.envelope->message);
  CHECK_FALSE(hello_body.token.has_value());
  CHECK(hello_body.pair);
  CHECK_FALSE(s.has_frame_token());

  ScriptedHub hub;
  s.on_text(hub.text(proto::PairingPending{600}));
  CHECK(s.pairing_pending());
  CHECK(find_event<PairingPendingReceived>(s.take_events()) != nullptr);

  // The user types the code on the settings page.
  CHECK(s.send_pair("123456"));
  auto sent_pair = sends(s.take_actions());
  REQUIRE(sent.size() == 1);
  auto pair_msg = proto::parse(sent_pair[0].text);
  REQUIRE(pair_msg.ok());
  CHECK(std::get<proto::Pair>(pair_msg.envelope->message).code == "123456");

  // Wrong code first: pairing_failed, still open.
  s.on_text(hub.text(proto::PairingFailed{"wrong_code", 4}));
  auto events = s.take_events();
  auto* failed = find_event<PairingFailedReceived>(events);
  REQUIRE(failed != nullptr);
  CHECK(failed->attempts_left == 4);

  // Right code: paired, the token is handed to the persist callback.
  std::string saved;
  s.set_on_paired([&](std::string token) { saved = token; });
  s.on_text(hub.text(proto::Paired{"0123456789abcdef0123456789abcdef"}));
  CHECK(find_event<PairedReceived>(s.take_events()) != nullptr);
  CHECK(saved == "0123456789abcdef0123456789abcdef");
  CHECK(s.has_frame_token());
  CHECK_FALSE(s.pairing_pending());

  // The next hello presents the token, no pair flag.
  s.begin_connect();
  s.connection_opened();
  auto sent2 = sends(s.take_actions());
  auto hello2 = proto::parse(sent2[0].text);
  const auto& body2 = std::get<proto::Hello>(hello2.envelope->message);
  REQUIRE(body2.token.has_value());
  CHECK(*body2.token == saved);
  CHECK_FALSE(body2.pair);
}

TEST_CASE("session: a not_paired error holds the link and tells the UI") {
  Session s(panel());
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  ScriptedHub hub;
  proto::Error err;
  err.code = proto::ErrorCode::NotPaired;
  err.text = "pairing required";
  s.on_text(hub.text(err));
  CHECK(find_event<NotPairedReceived>(s.take_events()) != nullptr);
  CHECK(s.held());
  // A close goes out, but no redial: the settings page drives pairing instead.
  auto actions = s.take_actions();
  CHECK_FALSE(has_kind(actions, Action::Kind::Dial));
}

TEST_CASE("session: pairing_expired returns the frame to unpaired") {
  Session s(panel());
  s.begin_connect();
  s.connection_opened();
  s.take_actions();
  ScriptedHub hub;
  s.on_text(hub.text(proto::PairingPending{600}));
  s.on_text(hub.text(proto::PairingExpired{}));
  CHECK(find_event<PairingExpiredReceived>(s.take_events()) != nullptr);
  CHECK_FALSE(s.pairing_pending());
  CHECK_FALSE(s.has_frame_token());
}

TEST_CASE("proto: critical services are lock, alarm, garage, vehicle") {
  CHECK(proto::is_critical_service("lock.unlock", "lock.haustuer"));
  CHECK(proto::is_critical_service("alarm_control_panel.alarm_arm_home", "alarm_control_panel.haus"));
  CHECK(proto::is_critical_service("cover.open", "cover.garage"));
  CHECK(proto::is_critical_service("cover.open", "cover.garagentor"));
  CHECK(proto::is_critical_service("light.turn_on", "auto.zuhause"));
  CHECK(proto::is_critical_service("cover.open", "cover.tor_einfahrt"));
  CHECK_FALSE(proto::is_critical_service("light.turn_on", "light.kueche"));
  CHECK_FALSE(proto::is_critical_service("light.turn_on", "light.auto_flk"));
  CHECK_FALSE(proto::is_critical_service("cover.open", "cover.haustuer"));
  CHECK_FALSE(proto::is_critical_service("cover.open", "cover.rolladen_wohnzimmer"));
}
