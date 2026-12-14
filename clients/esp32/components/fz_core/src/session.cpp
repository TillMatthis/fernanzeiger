#include "fz/session.h"

#include <algorithm>

namespace fz::client {

namespace {
constexpr int kNormalClose = 1000;
}

Session::Session(SessionConfig config)
    : config_(std::move(config)),
      profile_(&model::Profiles::builtin().for_screen(config_.screen.width, config_.screen.height)) {}

void Session::refresh_live_set_ready() {
  live_set_ready_ = saw_snapshot_ && saw_config_;
}

void Session::begin_connect() {
  hold_ = false;
  gates_ = Gates();
  entities_.clear();
  open_ = false;
  settled_ = false;
  saw_snapshot_ = false;
  saw_config_ = false;
  live_set_ready_ = false;
  speaking_ = false;
  publish(Link::Connecting);
}

void Session::connection_opened() {
  open_ = true;
  backoff_.reset();
  pairing_pending_ = false;
  proto::Hello hello;
  hello.frame_id = config_.frame_id;
  hello.app_version = config_.app_version;
  hello.screen = config_.screen;
  hello.features = config_.features;
  // With a paired token the hello authenticates. Without one it asks to pair;
  // the hub answers `pairing_pending` and waits for the user's approval.
  if (config_.frame_token) {
    hello.token = config_.frame_token;
  } else {
    hello.pair = true;
  }
  if (!send(hello)) settle(true);
}

void Session::connection_closed() {
  open_ = false;
  saw_snapshot_ = false;
  saw_config_ = false;
  live_set_ready_ = false;
  speaking_ = false;
  settle(!hold_);
}

void Session::stop() {
  hold_ = true;
  bool was_open = open_;
  open_ = false;
  if (was_open) close(kNormalClose, "bye");
  settled_ = true;
  publish(Link::Disconnected);
}

bool Session::send(const proto::Message& message) {
  if (!open_) return false;
  proto::Envelope envelope;
  envelope.v = proto::kProtocolVersion;
  envelope.seq = gates_.outbound.issue();
  envelope.message = message;
  Action action;
  action.kind = Action::Kind::Send;
  action.text = proto::serialize(envelope);
  actions_.push_back(std::move(action));
  return true;
}

void Session::close(int code, const char* reason) {
  Action action;
  action.kind = Action::Kind::Close;
  action.code = code;
  action.text = reason;
  actions_.push_back(std::move(action));
}

void Session::publish(Link next) {
  link_ = next;
  events_.push_back(LinkChanged{next, next == Link::Connected ? entity_count() : 0});
  if (next != Link::Connected) {
    tiles_.drop_pending();
    scenes_.drop_pending();
    climate_.drop_pending();
  }
}

void Session::settle(bool reconnect) {
  if (settled_) return;
  settled_ = true;
  open_ = false;
  publish(Link::Disconnected);
  if (!reconnect) return;
  Action action;
  action.kind = Action::Kind::Dial;
  action.delay_ms = backoff_.next_delay_ms();
  actions_.push_back(std::move(action));
}

void Session::on_text(std::string_view text) {
  if (!open_) return;
  proto::ParseResult parsed = proto::parse_from_hub(text);
  if (!parsed.ok()) {
    if (parsed.error.find("unsupported protocol version") != std::string::npos) {
      hold_ = true;
      close(kNormalClose, "version");
      settle(false);
    } else if (parsed.error == "wrong_direction") {
      close(kNormalClose, "wrong_direction");
      settle(true);
    }
    // Anything else the hub sent that does not read is ignored, as on Android.
    return;
  }
  if (!gates_.inbound.observe(parsed.envelope->seq)) {
    close(kNormalClose, "seq_gap");
    settle(true);
    return;
  }
  handle(*parsed.envelope);
}

void Session::on_binary(const std::uint8_t* data, std::size_t len) {
  if (!open_ || !speaking_ || speak_sink_ == nullptr) return;
  speak_sink_(data, len);
}

void Session::set_speak_sink(std::function<void(const std::uint8_t*, std::size_t)> sink) {
  speak_sink_ = std::move(sink);
}

void Session::handle(const proto::Envelope& envelope) {
  struct Handler {
    Session& s;
    void operator()(const proto::Snapshot& m) {
      s.entities_ = m.entities;
      s.tiles_.apply_snapshot(m.entities);
      s.scenes_.apply_snapshot(m.entities);
      s.covers_.apply_snapshot(m.entities);
      s.sensors_.apply_snapshot(m.entities);
      s.climate_.apply_snapshot(m.entities);
      s.saw_snapshot_ = true;
      s.refresh_live_set_ready();
      s.publish(Link::Connected);
      s.events_.push_back(EntitiesChanged{});
    }
    void operator()(const proto::EntityDelta& m) {
      for (const proto::EntityState& incoming : m.entities) {
        auto it = std::find_if(s.entities_.begin(), s.entities_.end(),
                               [&](const proto::EntityState& e) { return e.id == incoming.id; });
        if (it == s.entities_.end()) {
          s.entities_.push_back(incoming);
        } else {
          *it = incoming;
        }
      }
      s.tiles_.apply_delta(m.entities);
      s.scenes_.apply_delta(m.entities);
      s.covers_.apply_delta(m.entities);
      s.sensors_.apply_delta(m.entities);
      s.climate_.apply_delta(m.entities);
      s.publish(Link::Connected);
      s.events_.push_back(EntitiesChanged{});
    }
    void operator()(const proto::Config& m) { s.apply_config(m); }
    void operator()(const proto::Forecast& m) {
      s.forecast_ = m;
      s.events_.push_back(ForecastReceived{m});
    }
    void operator()(const proto::Calendar& m) {
      s.calendar_ = m;
      s.events_.push_back(CalendarReceived{m});
    }
    void operator()(const proto::Ack& m) {
      s.tiles_.on_ack(m.request_id, m.ok);
      s.climate_.on_ack(m.request_id, m.ok);
      s.scenes_.on_ack(m.request_id, m.ok);
      s.events_.push_back(AckReceived{m});
    }
    void operator()(const proto::Assistant& m) { s.events_.push_back(AssistantCue{m}); }
    void operator()(const proto::MessageShow& m) { s.events_.push_back(MessageShown{m}); }
    void operator()(const proto::MessageClear& m) { s.events_.push_back(MessageCleared{m}); }
    void operator()(const proto::PlaySound& m) { s.events_.push_back(SoundCue{m}); }
    void operator()(const proto::SpeakStart& m) {
      s.speaking_ = true;
      s.events_.push_back(SpeakStarted{m});
    }
    void operator()(const proto::SpeakDone&) {
      s.speaking_ = false;
      s.events_.push_back(SpeakEnded{});
    }
    void operator()(const proto::Alert& m) { s.events_.push_back(AlertReceived{m}); }
    void operator()(const proto::Theme& m) { s.events_.push_back(ThemeReceived{m}); }
    void operator()(const proto::PairingPending& m) {
      s.pairing_pending_ = true;
      s.events_.push_back(PairingPendingReceived{m.expires_in_s});
    }
    void operator()(const proto::PairingFailed& m) {
      s.events_.push_back(PairingFailedReceived{m.reason, m.attempts_left});
    }
    void operator()(const proto::Paired& m) {
      s.pairing_pending_ = false;
      s.config_.frame_token = m.token;
      if (s.on_paired_) s.on_paired_(m.token);
      s.events_.push_back(PairedReceived{});
    }
    void operator()(const proto::PairingExpired&) {
      s.pairing_pending_ = false;
      s.events_.push_back(PairingExpiredReceived{});
    }
    void operator()(const proto::Error& m) {
      if (m.code == proto::ErrorCode::VersionMismatch || m.code == proto::ErrorCode::InconsistentVersion) {
        s.hold_ = true;
        s.close(kNormalClose, proto::wire(m.code));
        s.settle(false);
      } else if (m.code == proto::ErrorCode::NotPaired) {
        // The hub requires pairing and this frame has no valid token: stop
        // reconnecting and let the settings page drive the pairing flow.
        s.pairing_pending_ = false;
        s.hold_ = true;
        s.close(kNormalClose, proto::wire(m.code));
        s.settle(false);
        s.events_.push_back(NotPairedReceived{});
      }
    }
    // Frame-to-hub messages cannot get here: parse_from_hub refuses them.
    void operator()(const proto::Hello&) {}
    void operator()(const proto::Command&) {}
    void operator()(const proto::Pair&) {}
    void operator()(const proto::MessageAck&) {}
    void operator()(const proto::Event&) {}
  };
  std::visit(Handler{*this}, envelope.message);
}

bool Session::apply_template(const json::Value& json, const model::Profile& profile, std::string* reason) {
  model::TemplateResult parsed = model::parse_template(json, profile);
  if (!parsed.value) {
    if (reason != nullptr) *reason = parsed.error;
    return false;
  }
  template_ = std::move(parsed.value);
  tiles_.apply_template(*template_);
  // The hub sends the snapshot before the config, so a light the new template adds already has
  // a state here; without this it would show off until its next change.
  tiles_.apply_delta(entities_);
  return true;
}

void Session::apply_config(const proto::Config& config) {
  night_mode_ = config.night_mode;
  if (config.profile) {
    if (const model::Profile* named = model::Profiles::builtin().find(*config.profile)) {
      profile_ = named;
    } else {
      events_.push_back(TemplateRejected{"unknown profile " + *config.profile});
      return;
    }
  }
  bool changed = false;
  if (config.template_json) {
    std::string reason;
    if (apply_template(*config.template_json, *profile_, &reason)) {
      changed = true;
    } else {
      // The frame keeps the template it has.
      events_.push_back(TemplateRejected{reason});
    }
  }
  saw_config_ = true;
  refresh_live_set_ready();
  events_.push_back(ConfigApplied{night_mode_, profile_->id, changed});
}

bool Session::send_command(const proto::Command& command) { return send(command); }

bool Session::toggle(const model::WidgetSpec& widget, bool confirm) {
  std::optional<proto::Command> command = tiles_.toggle(widget);
  if (!command) return false;
  command->confirm = confirm;
  if (send(*command)) return true;
  tiles_.on_ack(command->request_id, false);
  return false;
}

bool Session::commit_brightness(const std::string& entity_id, int brightness) {
  std::optional<proto::Command> command = tiles_.commit_brightness(entity_id, brightness);
  if (!command) return false;
  if (send(*command)) return true;
  tiles_.on_ack(command->request_id, false);
  return false;
}

bool Session::activate_scene(const std::string& entity_id, std::int64_t now_ms) {
  proto::Command command = scenes_.activate(entity_id, now_ms);
  if (send(command)) return true;
  scenes_.on_ack(command.request_id, false);
  return false;
}

bool Session::cover_command(CoverOp op, const std::vector<std::string>& entity_ids, bool confirm) {
  bool all = !entity_ids.empty();
  for (const std::string& id : entity_ids) {
    proto::Command command = covers_.command(op, id);
    command.confirm = confirm;
    all = send(command) && all;
  }
  return all;
}

bool Session::set_climate_target(const std::string& entity_id, int tenths) {
  std::optional<proto::Command> command = climate_.set_target(entity_id, tenths);
  if (!command) return false;
  if (send(*command)) return true;
  climate_.on_ack(command->request_id, false);
  return false;
}

bool Session::set_climate_mode(const std::string& entity_id, const std::string& mode) {
  std::optional<proto::Command> command = climate_.set_mode(entity_id, mode);
  if (!command) return false;
  if (send(*command)) return true;
  climate_.on_ack(command->request_id, false);
  return false;
}

bool Session::send_tap(const std::string& widget_id) {
  proto::Event event;
  event.name = "tap";
  event.widget_id = widget_id;
  return send(event);
}

bool Session::send_message_ack(const std::string& id) {
  proto::MessageAck ack;
  ack.id = id;
  return send(ack);
}

bool Session::send_pair(const std::string& code) {
  proto::Pair pair;
  pair.code = code;
  return send(pair);
}

const proto::EntityState* Session::entity(std::string_view id) const {
  for (const proto::EntityState& e : entities_) {
    if (e.id == id) return &e;
  }
  return nullptr;
}

std::optional<Cache> Session::export_cache() const {
  if (!template_) return std::nullopt;
  return Cache{profile_->id, model::dump_template(*template_)};
}

bool Session::import_cache(const Cache& cache) {
  const model::Profile* named = model::Profiles::builtin().find(cache.profile_id);
  if (named == nullptr) return false;
  json::ParseResult doc = json::parse(cache.template_json);
  if (!doc.ok) return false;
  if (!apply_template(doc.value, *named, nullptr)) return false;
  profile_ = named;
  return true;
}

std::vector<Action> Session::take_actions() {
  std::vector<Action> out;
  out.swap(actions_);
  return out;
}

std::vector<Event> Session::take_events() {
  std::vector<Event> out;
  out.swap(events_);
  return out;
}

}  // namespace fz::client
