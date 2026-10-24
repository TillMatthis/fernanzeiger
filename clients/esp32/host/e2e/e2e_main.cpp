// End to end: the C++ session against a real hub. The hub is started by run.sh with the template
// directory of the repository and an API token. Exit code 0 means every step held.
//
//   fz_e2e <port> <api-token>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "fz/session.h"
#include "net.h"

using namespace fz;
using namespace fz::client;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++failures;
}

// Feed texts to the session until `done()` or the socket gives up; carry out what it asks for.
template <class Done>
bool pump(Session& session, net::WebSocket& socket, Done done, int max_frames = 40) {
  for (int i = 0; i < max_frames && !done(); ++i) {
    auto text = socket.receive_text();
    if (!text) return done();
    session.on_text(*text);
    for (const Action& action : session.take_actions()) {
      if (action.kind == Action::Kind::Send) socket.send_text(action.text);
    }
  }
  return done();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: fz_e2e <port> <api-token>\n");
    return 2;
  }
  int port = std::atoi(argv[1]);
  std::string token = argv[2];
  const std::string host = "127.0.0.1";

  SessionConfig config;
  config.frame_id = "wand-7zoll";  // the hub has a template file with this name
  config.app_version = "e2e";
  config.screen = {1024, 600};
  Session session(config);

  net::WebSocket socket;
  if (!socket.open(host, port, "/frame")) {
    std::fprintf(stderr, "cannot open the socket\n");
    return 2;
  }
  session.begin_connect();
  session.connection_opened();
  for (const Action& action : session.take_actions()) {
    if (action.kind == Action::Kind::Send) socket.send_text(action.text);
  }

  bool configured = false;
  bool got = pump(session, socket, [&] {
    for (const Event& e : session.take_events()) {
      if (std::holds_alternative<ConfigApplied>(e)) configured = true;
    }
    return configured;
  });
  check(got, "the hub answers hello with a snapshot and a config");
  check(session.link() == Link::Connected, "the link is connected");
  check(session.profile().id == "wall-1024x600", "the profile is wall-1024x600");
  check(session.frame_template() != nullptr && session.frame_template()->frame_id == "wand-7zoll",
        "the template for this frame arrived and validates against the profile");
  if (session.frame_template() != nullptr) {
    check(session.frame_template()->page("home") != nullptr &&
              session.frame_template()->page("home")->widgets.size() == 4,
          "the home page has its four widgets");
  }

  // The hub lists us with our features.
  net::HttpResponse frames = net::http(host, port, "GET", "/api/v1/frames", token, "");
  check(frames.status == 200, "GET /api/v1/frames answers 200");
  auto doc = json::parse(frames.body);
  bool listed = false;
  if (doc.ok && doc.value.find("frames") != nullptr) {
    for (const json::Value& f : doc.value.find("frames")->items()) {
      const json::Value* id = f.find("id");
      const json::Value* features = f.find("features");
      if (id != nullptr && id->as_string() == "wand-7zoll" && features != nullptr && features->items().size() == 3 &&
          features->items()[0].as_string() == "layout_profile" && features->items()[1].as_string() == "rest" &&
          features->items()[2].as_string() == "entity_units") {
        listed = true;
      }
    }
  }
  check(listed, "the hub lists the frame with its features [layout_profile, rest, entity_units]");

  // An agent drives the panel: an assistant cue and a message.
  net::HttpResponse cue = net::http(host, port, "POST", "/api/v1/assistant", token, R"({"frame":"wand-7zoll","preset":"freut_sich"})");
  check(cue.status == 200, "POST /api/v1/assistant answers 200");
  std::string preset;
  pump(session, socket, [&] {
    for (const Event& e : session.take_events()) {
      if (const auto* a = std::get_if<AssistantCue>(&e)) preset = a->cue.preset.value_or("");
    }
    return !preset.empty();
  });
  check(preset == "freut_sich", "the assistant cue reaches the session");

  net::HttpResponse message = net::http(host, port, "POST", "/api/v1/messages", token,
                                        R"({"text":"The doorbell rang","priority":"normal","frame":"wand-7zoll"})");
  check(message.status == 200 || message.status == 201 || message.status == 202, "POST /api/v1/messages is accepted (" + std::to_string(message.status) + ")");
  std::string shown;
  pump(session, socket, [&] {
    for (const Event& e : session.take_events()) {
      if (const auto* m = std::get_if<MessageShown>(&e)) shown = m->message.text;
    }
    return !shown.empty();
  });
  check(shown == "The doorbell rang", "the message reaches the session");

  // A tap goes the other way and shows up on the hub's event stream count (no crash, still connected).
  session.send_tap("home/assistent");
  for (const Action& action : session.take_actions()) {
    if (action.kind == Action::Kind::Send) socket.send_text(action.text);
  }
  net::HttpResponse again = net::http(host, port, "GET", "/api/v1/frames", token, "");
  check(again.status == 200 && again.body.find("wand-7zoll") != std::string::npos, "the hub still lists the frame after the tap");

  socket.close();
  std::printf("%s\n", failures == 0 ? "e2e: all steps held" : "e2e: FAILED");
  return failures == 0 ? 0 : 1;
}
