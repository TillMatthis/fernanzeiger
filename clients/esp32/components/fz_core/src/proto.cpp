#include "fz/proto.h"

#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

namespace fz::proto {

namespace {

template <class E>
struct Named {
  E value;
  const char* text;
};

constexpr Named<EntityKind> kEntityKinds[] = {
    {EntityKind::Light, "light"},   {EntityKind::Switch, "switch"},
    {EntityKind::Sensor, "sensor"}, {EntityKind::BinarySensor, "binary_sensor"},
    {EntityKind::Climate, "climate"}, {EntityKind::Scene, "scene"},
    {EntityKind::Cover, "cover"},   {EntityKind::Fan, "fan"},
    {EntityKind::Todo, "todo"},
};
constexpr Named<AlertLevel> kAlertLevels[] = {
    {AlertLevel::Info, "info"}, {AlertLevel::Nudge, "nudge"}, {AlertLevel::Urgent, "urgent"}};
constexpr Named<MessagePriority> kPriorities[] = {{MessagePriority::Info, "info"},
                                                  {MessagePriority::Normal, "normal"},
                                                  {MessagePriority::Important, "important"},
                                                  {MessagePriority::Critical, "critical"}};
constexpr Named<MessageSurface> kSurfaces[] = {{MessageSurface::Badge, "badge"},
                                               {MessageSurface::Bubble, "bubble"},
                                               {MessageSurface::Takeover, "takeover"}};
constexpr Named<ClearReason> kReasons[] = {{ClearReason::Ack, "ack"},
                                           {ClearReason::Expired, "expired"},
                                           {ClearReason::Deleted, "deleted"},
                                           {ClearReason::Replaced, "replaced"}};
constexpr Named<ClockMode> kClockModes[] = {{ClockMode::Auto, "auto"},
                                            {ClockMode::Large, "large"},
                                            {ClockMode::Small, "small"},
                                            {ClockMode::Hidden, "hidden"}};
constexpr Named<NightMode> kNightModes[] = {
    {NightMode::Auto, "auto"}, {NightMode::On, "on"}, {NightMode::Off, "off"}};
constexpr Named<ErrorCode> kErrorCodes[] = {
    {ErrorCode::VersionMismatch, "version_mismatch"},
    {ErrorCode::InconsistentVersion, "inconsistent_version"},
    {ErrorCode::ReservedSeq, "reserved_seq"},
    {ErrorCode::Malformed, "malformed"},
    {ErrorCode::UnknownType, "unknown_type"},
    {ErrorCode::UnknownCommand, "unknown_command"},
    {ErrorCode::WrongDirection, "wrong_direction"},
    {ErrorCode::SeqGap, "seq_gap"},
    {ErrorCode::NotPaired, "not_paired"},
};

template <class E, std::size_t N>
const char* name_of(const Named<E> (&table)[N], E value) {
  for (const auto& entry : table) {
    if (entry.value == value) return entry.text;
  }
  return "";
}

template <class E, std::size_t N>
bool from_name(const Named<E> (&table)[N], std::string_view text, E& out) {
  for (const auto& entry : table) {
    if (text == entry.text) {
      out = entry.value;
      return true;
    }
  }
  return false;
}

// The first failure wins; every reader returns a neutral value once one has been recorded.
struct Err {
  std::string message;
  bool failed() const { return !message.empty(); }
  void fail(std::string text) {
    if (message.empty()) message = std::move(text);
  }
};

class Obj {
 public:
  Obj(const json::Value& value, Err& err, std::string_view label) : err_(err), label_(label) {
    if (!value.is_object()) {
      err_.fail(std::string(label) + " must be an object");
      return;
    }
    object_ = &value;
  }

  bool ok() const { return !err_.failed() && object_ != nullptr; }

  // Reject unknown fields and missing required ones.
  void fields(std::initializer_list<std::string_view> allowed,
              std::initializer_list<std::string_view> required) {
    if (!ok()) return;
    std::string unknown;
    for (const auto& member : object_->members()) {
      bool known = false;
      for (auto name : allowed) {
        if (member.first == name) known = true;
      }
      if (!known) {
        if (!unknown.empty()) unknown += ",";
        unknown += member.first;
      }
    }
    if (!unknown.empty()) {
      err_.fail("unknown fields " + unknown);
      return;
    }
    for (auto name : required) {
      if (!object_->has(name)) {
        err_.fail("missing fields " + std::string(name));
        return;
      }
    }
  }

  bool has(std::string_view key) const { return ok() && object_->has(key); }

  // An optional field must be omitted, not null.
  void deny_null(std::string_view key) {
    if (!ok()) return;
    const json::Value* value = object_->find(key);
    if (value != nullptr && value->is_null()) {
      err_.fail(std::string(key) + " must be omitted, not null");
    }
  }

  const json::Value* get(std::string_view key) {
    if (!ok()) return nullptr;
    const json::Value* value = object_->find(key);
    if (value == nullptr) err_.fail("missing fields " + std::string(key));
    return value;
  }

  std::string text(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return {};
    if (!value->is_string() || value->as_string().empty()) {
      err_.fail(std::string(key) + " must be a non-empty string");
      return {};
    }
    return to_std(value->as_string());
  }

  // Same as text(), kept on the protocol allocator (entity ids / names / state).
  fz::String text_psram(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return {};
    if (!value->is_string() || value->as_string().empty()) {
      err_.fail(std::string(key) + " must be a non-empty string");
      return {};
    }
    return value->as_string();
  }

  // A string that may be empty.
  std::string any_text(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return {};
    if (!value->is_string()) {
      err_.fail(std::string(key) + " must be a string");
      return {};
    }
    return to_std(value->as_string());
  }

  fz::String any_text_psram(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return {};
    if (!value->is_string()) {
      err_.fail(std::string(key) + " must be a string");
      return {};
    }
    return value->as_string();
  }

  std::int64_t integer(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return 0;
    return integral(key, *value);
  }

  int small_int(std::string_view key) {
    std::int64_t value = integer(key);
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
      err_.fail(std::string(key) + " is out of range");
      return 0;
    }
    return static_cast<int>(value);
  }

  bool boolean(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return false;
    if (!value->is_bool()) {
      err_.fail(std::string(key) + " must be a boolean");
      return false;
    }
    return value->as_bool();
  }

  // Tenths of a degree from a JSON number.
  int deci(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return 0;
    if (!value->is_number() || !std::isfinite(value->as_double())) {
      err_.fail(std::string(key) + " must be a number");
      return 0;
    }
    return static_cast<int>(std::lround(value->as_double() * 10.0));
  }

  double unit(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return 0;
    if (!value->is_number()) {
      err_.fail(std::string(key) + " must be a number");
      return 0;
    }
    double number = value->as_double();
    if (!std::isfinite(number) || number < 0.0 || number > 1.0) {
      err_.fail(std::string(key) + " must be between 0 and 1");
      return 0;
    }
    return number;
  }

  std::string color(std::string_view key) {
    std::string value = text(key);
    if (err_.failed()) return {};
    bool good = value.size() == 7 && value[0] == '#';
    for (std::size_t i = 1; good && i < value.size(); ++i) {
      char c = value[i];
      good = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }
    if (!good) {
      err_.fail(std::string(key) + " must be a #rrggbb color");
      return {};
    }
    return value;
  }

  template <class E, std::size_t N>
  E choice(std::string_view key, const Named<E> (&table)[N], const char* label) {
    E out = table[0].value;
    std::string value = text(key);
    if (err_.failed()) return out;
    if (!from_name(table, value, out)) {
      err_.fail(std::string("unknown ") + label + " " + value);
    }
    return out;
  }

  const json::Value::Array* array(std::string_view key) {
    const json::Value* value = get(key);
    if (value == nullptr) return nullptr;
    if (!value->is_array()) {
      err_.fail(std::string(key) + " must be an array");
      return nullptr;
    }
    return &value->items();
  }

  const json::Value* raw() const { return object_; }
  Err& err() { return err_; }

 private:
  std::int64_t integral(std::string_view key, const json::Value& value) {
    if (value.is_int()) return value.as_int();
    if (value.is_double()) {
      double number = value.as_double();
      if (std::isfinite(number) && std::floor(number) == number &&
          std::fabs(number) < 9.0e15) {
        return static_cast<std::int64_t>(number);
      }
    }
    err_.fail(std::string(key) + " must be an integer");
    return 0;
  }

  Err& err_;
  std::string label_;
  const json::Value* object_ = nullptr;
};

constexpr std::size_t kMaxFeatures = 32;

// ---- parse ----

Hello parse_hello(const json::Value& body, Err& err) {
  Hello out;
  Obj obj(body, err, "body");
  obj.fields({"frame_id", "app_version", "protocol_version", "screen", "features", "token", "pair"},
             {"frame_id", "app_version", "protocol_version", "screen"});
  obj.deny_null("features");
  obj.deny_null("token");
  if (!obj.ok()) return out;
  out.frame_id = obj.text("frame_id");
  out.app_version = obj.text("app_version");
  out.protocol_version = obj.small_int("protocol_version");
  if (const json::Value* screen = obj.get("screen")) {
    Obj s(*screen, err, "screen");
    s.fields({"width", "height"}, {"width", "height"});
    out.screen.width = s.small_int("width");
    out.screen.height = s.small_int("height");
    if (!err.failed() && out.screen.width < 1) err.fail("width must be positive");
    if (!err.failed() && out.screen.height < 1) err.fail("height must be positive");
  }
  if (obj.has("features")) {
    if (const json::Value::Array* items = obj.array("features")) {
      if (items->size() > kMaxFeatures) err.fail("too many features");
      for (const json::Value& item : *items) {
        if (err.failed()) break;
        if (!item.is_string() || item.as_string().empty()) {
          err.fail("features must hold non-empty strings");
          break;
        }
        for (const std::string& seen : out.features) {
          if (seen == item.as_string()) err.fail("features lists " + seen + " twice");
        }
        out.features.push_back(to_std(item.as_string()));
      }
    }
  }
  if (obj.has("token")) {
    std::string token = obj.text("token");
    if (token.empty() || token.size() > 128) err.fail("token must be 1..=128 characters");
    if (!err.failed()) out.token = std::move(token);
  }
  if (obj.has("pair")) out.pair = obj.boolean("pair");
  return out;
}

Pair parse_pair(const json::Value& body, Err& err) {
  Pair out;
  Obj obj(body, err, "body");
  obj.fields({"code"}, {"code"});
  if (!obj.ok()) return out;
  out.code = obj.text("code");
  if (out.code.empty() || out.code.size() > 8) err.fail("code must be 1..=8 characters");
  return out;
}

PairingPending parse_pairing_pending(const json::Value& body, Err& err) {
  PairingPending out;
  Obj obj(body, err, "body");
  obj.fields({"expires_in_s"}, {"expires_in_s"});
  if (!obj.ok()) return out;
  out.expires_in_s = obj.integer("expires_in_s");
  if (!err.failed() && out.expires_in_s <= 0) err.fail("expires_in_s must be positive");
  return out;
}

PairingFailed parse_pairing_failed(const json::Value& body, Err& err) {
  PairingFailed out;
  Obj obj(body, err, "body");
  obj.fields({"reason", "attempts_left"}, {"reason", "attempts_left"});
  if (!obj.ok()) return out;
  out.reason = obj.text("reason");
  out.attempts_left = static_cast<std::uint32_t>(obj.integer("attempts_left"));
  return out;
}

Paired parse_paired(const json::Value& body, Err& err) {
  Paired out;
  Obj obj(body, err, "body");
  obj.fields({"token"}, {"token"});
  if (!obj.ok()) return out;
  out.token = obj.text("token");
  if (out.token.empty()) err.fail("token must not be empty");
  return out;
}

PairingExpired parse_pairing_expired(const json::Value& body, Err& err) {
  PairingExpired out;
  Obj obj(body, err, "body");
  obj.fields({}, {});
  return out;
}

Command parse_command(const json::Value& body, Err& err) {
  Command out;
  Obj obj(body, err, "body");
  obj.fields({"request_id", "name", "entity_id", "service", "data", "confirm"},
             {"request_id", "name", "entity_id", "service", "data"});
  obj.deny_null("confirm");
  if (!obj.ok()) return out;
  out.request_id = obj.text("request_id");
  out.name = obj.text("name");
  out.entity_id = obj.text("entity_id");
  out.service = obj.text("service");
  if (const json::Value* data = obj.get("data")) {
    if (!data->is_object()) {
      err.fail("data must be an object");
    } else {
      out.data = *data;
    }
  }
  if (obj.has("confirm")) out.confirm = obj.boolean("confirm");
  return out;
}

std::vector<EntityState> parse_entities(Obj& body, Err& err) {
  std::vector<EntityState> out;
  const json::Value::Array* items = body.array("entities");
  if (items == nullptr) return out;
  for (const json::Value& item : *items) {
    if (err.failed()) break;
    Obj entity(item, err, "entity");
    if (!entity.ok()) break;
    // An entity of a kind this build does not know is skipped, not the whole message.
    const json::Value* kind_value = item.find("kind");
    if (kind_value == nullptr || !kind_value->is_string() || kind_value->as_string().empty()) {
      err.fail("kind must be a non-empty string");
      break;
    }
    EntityKind kind;
    if (!from_name(kEntityKinds, kind_value->as_string(), kind)) continue;
    entity.fields({"id", "kind", "name", "state", "brightness", "position", "current_temperature",
                   "target_temperature", "hvac_action", "unit", "device_class"},
                  {"id", "kind", "name", "state"});
    for (const char* key : {"brightness", "position", "current_temperature", "target_temperature",
                            "hvac_action", "unit", "device_class"}) {
      entity.deny_null(key);
    }
    EntityState state;
    state.id = entity.text_psram("id");
    state.kind = kind;
    state.name = entity.text_psram("name");
    state.state = entity.any_text_psram("state");
    if (entity.has("brightness")) {
      int value = entity.small_int("brightness");
      if (!err.failed() && (value < 0 || value > 255)) err.fail("brightness is out of range");
      state.brightness = value;
    }
    if (entity.has("position")) {
      int value = entity.small_int("position");
      if (!err.failed() && (value < 0 || value > 100)) err.fail("position is out of range");
      state.position = value;
    }
    if (entity.has("current_temperature")) state.current_temperature = entity.deci("current_temperature");
    if (entity.has("target_temperature")) state.target_temperature = entity.deci("target_temperature");
    if (entity.has("hvac_action")) state.hvac_action = entity.text_psram("hvac_action");
    if (entity.has("unit")) state.unit = entity.text_psram("unit");
    if (entity.has("device_class")) state.device_class = entity.text_psram("device_class");
    out.push_back(std::move(state));
  }
  return out;
}

Snapshot parse_snapshot(const json::Value& body, Err& err) {
  Snapshot out;
  Obj obj(body, err, "body");
  obj.fields({"entities", "layout"}, {"entities", "layout"});
  if (!obj.ok()) return out;
  out.entities = parse_entities(obj, err);
  if (const json::Value* layout = obj.get("layout")) {
    Obj l(*layout, err, "layout");
    l.fields({"id"}, {"id"});
    out.layout_id = l.text("id");
  }
  return out;
}

EntityDelta parse_entity_delta(const json::Value& body, Err& err) {
  EntityDelta out;
  Obj obj(body, err, "body");
  obj.fields({"entities"}, {"entities"});
  if (!obj.ok()) return out;
  out.entities = parse_entities(obj, err);
  return out;
}

Ack parse_ack(const json::Value& body, Err& err) {
  Ack out;
  Obj obj(body, err, "body");
  obj.fields({"request_id", "ok", "error"}, {"request_id", "ok"});
  obj.deny_null("error");
  if (!obj.ok()) return out;
  out.request_id = obj.text("request_id");
  out.ok = obj.boolean("ok");
  if (obj.has("error")) out.error = obj.text("error");
  if (!err.failed() && out.ok && out.error) err.fail("ack error must be omitted when ok is true");
  if (!err.failed() && !out.ok && !out.error) err.fail("ack error is required when ok is false");
  return out;
}

Alert parse_alert(const json::Value& body, Err& err) {
  Alert out;
  Obj obj(body, err, "body");
  obj.fields({"level", "title", "text", "ttl_ms"}, {"level", "title", "text"});
  obj.deny_null("ttl_ms");
  if (!obj.ok()) return out;
  out.level = obj.choice("level", kAlertLevels, "alert level");
  out.title = obj.text("title");
  out.text = obj.text("text");
  if (obj.has("ttl_ms")) out.ttl_ms = obj.integer("ttl_ms");
  return out;
}

Config parse_config(const json::Value& body, Err& err) {
  Config out;
  Obj obj(body, err, "body");
  obj.fields({"night_mode", "template", "profile"}, {"night_mode"});
  obj.deny_null("template");
  obj.deny_null("profile");
  if (!obj.ok()) return out;
  out.night_mode = obj.choice("night_mode", kNightModes, "night_mode");
  if (obj.has("profile")) out.profile = obj.text("profile");
  if (const json::Value* tmpl = body.find("template")) {
    if (!tmpl->is_object()) {
      err.fail("template must be an object");
    } else {
      out.template_json = *tmpl;
    }
  }
  return out;
}

std::vector<ForecastSlot> parse_slots(const json::Value& list, Err& err) {
  std::vector<ForecastSlot> out;
  if (!list.is_array()) {
    err.fail("slots must be an array");
    return out;
  }
  for (const json::Value& item : list.items()) {
    if (err.failed()) break;
    Obj slot(item, err, "slot");
    slot.fields({"at", "temperature", "low", "condition", "precipitation"}, {"at"});
    for (const char* key : {"temperature", "low", "precipitation"}) slot.deny_null(key);
    if (!slot.ok()) break;
    ForecastSlot parsed;
    parsed.at = slot.text("at");
    if (slot.has("temperature")) parsed.temperature = slot.deci("temperature");
    if (slot.has("low")) parsed.low = slot.deci("low");
    if (slot.has("condition")) parsed.condition = slot.any_text("condition");
    if (slot.has("precipitation")) parsed.precipitation = slot.small_int("precipitation");
    out.push_back(std::move(parsed));
  }
  return out;
}

Forecast parse_forecast(const json::Value& body, Err& err) {
  Forecast out;
  Obj obj(body, err, "body");
  obj.fields({"reports"}, {"reports"});
  if (!obj.ok()) return out;
  const json::Value::Array* reports = obj.array("reports");
  if (reports == nullptr) return out;
  for (const json::Value& item : *reports) {
    if (err.failed()) break;
    Obj report(item, err, "report");
    report.fields({"entity_id", "condition", "temperature", "unit", "daily", "hourly"},
                  {"entity_id"});
    for (const char* key : {"temperature", "unit", "condition"}) report.deny_null(key);
    if (!report.ok()) break;
    ForecastReport parsed;
    parsed.entity_id = report.text("entity_id");
    if (report.has("condition")) parsed.condition = report.any_text("condition");
    if (report.has("temperature")) parsed.temperature = report.deci("temperature");
    if (report.has("unit")) parsed.unit = report.text("unit");
    if (const json::Value* daily = item.find("daily")) parsed.daily = parse_slots(*daily, err);
    if (const json::Value* hourly = item.find("hourly")) parsed.hourly = parse_slots(*hourly, err);
    out.reports.push_back(std::move(parsed));
  }
  return out;
}

Calendar parse_calendar(const json::Value& body, Err& err) {
  Calendar out;
  Obj obj(body, err, "body");
  obj.fields({"events"}, {"events"});
  if (!obj.ok()) return out;
  const json::Value::Array* events = obj.array("events");
  if (events == nullptr) return out;
  for (const json::Value& item : *events) {
    if (err.failed()) break;
    Obj event(item, err, "event");
    event.fields({"entity_id", "summary", "start_ms", "end_ms", "all_day"},
                 {"entity_id", "summary", "start_ms", "end_ms", "all_day"});
    if (!event.ok()) break;
    CalendarEvent parsed;
    parsed.entity_id = event.text("entity_id");
    parsed.summary = event.text("summary");
    parsed.start_ms = event.integer("start_ms");
    parsed.end_ms = event.integer("end_ms");
    parsed.all_day = event.boolean("all_day");
    out.events.push_back(std::move(parsed));
  }
  return out;
}

Theme parse_theme(const json::Value& body, Err& err) {
  Theme out;
  Obj obj(body, err, "body");
  obj.fields({"id", "background", "foreground", "accent"},
             {"id", "background", "foreground", "accent"});
  if (!obj.ok()) return out;
  out.id = obj.text("id");
  out.background = obj.color("background");
  out.foreground = obj.color("foreground");
  out.accent = obj.color("accent");
  return out;
}

Assistant parse_assistant(const json::Value& body, Err& err) {
  Assistant out;
  Obj obj(body, err, "body");
  obj.fields({"preset", "sequence", "look", "clock"}, {});
  for (const char* key : {"preset", "sequence", "look", "clock"}) obj.deny_null(key);
  if (!obj.ok()) return out;
  if (obj.has("preset")) out.preset = obj.text("preset");
  if (obj.has("sequence")) out.sequence = obj.text("sequence");
  if (obj.has("look")) {
    if (const json::Value* look = obj.get("look")) {
      Obj point(*look, err, "look");
      point.fields({"x", "y"}, {"x", "y"});
      Look parsed;
      parsed.x = point.unit("x");
      parsed.y = point.unit("y");
      out.look = parsed;
    }
  }
  if (obj.has("clock")) out.clock = obj.choice("clock", kClockModes, "clock");
  if (!err.failed() && !out.preset && !out.sequence && !out.look && !out.clock) {
    err.fail("assistant needs preset, sequence, look, or clock");
  }
  return out;
}

MessageShow parse_message_show(const json::Value& body, Err& err) {
  MessageShow out;
  Obj obj(body, err, "body");
  obj.fields({"id", "text", "title", "priority", "surface", "sender", "show_ms", "unread", "eyes",
              "coalesced"},
             {"id", "text", "priority", "surface", "sender", "unread"});
  for (const char* key : {"title", "show_ms", "eyes"}) obj.deny_null(key);
  if (!obj.ok()) return out;
  out.id = obj.text("id");
  out.text = obj.text("text");
  if (obj.has("title")) out.title = obj.text("title");
  out.priority = obj.choice("priority", kPriorities, "priority");
  out.surface = obj.choice("surface", kSurfaces, "surface");
  out.sender = obj.text("sender");
  if (obj.has("show_ms")) out.show_ms = obj.integer("show_ms");
  out.unread = obj.small_int("unread");
  if (obj.has("eyes")) out.eyes = obj.text("eyes");
  if (obj.has("coalesced")) out.coalesced = obj.boolean("coalesced");
  return out;
}

MessageClear parse_message_clear(const json::Value& body, Err& err) {
  MessageClear out;
  Obj obj(body, err, "body");
  obj.fields({"id", "reason"}, {"id", "reason"});
  if (!obj.ok()) return out;
  out.id = obj.text("id");
  out.reason = obj.choice("reason", kReasons, "reason");
  return out;
}

PlaySound parse_play_sound(const json::Value& body, Err& err) {
  PlaySound out;
  Obj obj(body, err, "body");
  obj.fields({"sound", "priority"}, {"sound"});
  obj.deny_null("priority");
  if (!obj.ok()) return out;
  out.sound = obj.text("sound");
  if (!err.failed() && out.sound.empty()) err.fail("sound must not be empty");
  if (!err.failed() && out.sound.size() > 64) err.fail("sound id is too long");
  if (obj.has("priority")) out.priority = obj.choice("priority", kPriorities, "priority");
  return out;
}

SpeakStart parse_speak_start(const json::Value& body, Err& err) {
  SpeakStart out;
  Obj obj(body, err, "body");
  obj.fields({"text"}, {});
  obj.deny_null("text");
  if (!obj.ok()) return out;
  if (obj.has("text")) {
    std::string text = obj.text("text");
    if (text.size() > 4096) {
      err.fail("text is too long");
      return out;
    }
    out.text = std::move(text);
  }
  return out;
}

SpeakDone parse_speak_done(const json::Value& body, Err& err) {
  SpeakDone out;
  Obj obj(body, err, "body");
  obj.fields({}, {});
  return out;
}

MessageAck parse_message_ack(const json::Value& body, Err& err) {
  MessageAck out;
  Obj obj(body, err, "body");
  obj.fields({"id"}, {"id"});
  if (!obj.ok()) return out;
  out.id = obj.text("id");
  return out;
}

Event parse_event(const json::Value& body, Err& err) {
  Event out;
  Obj obj(body, err, "body");
  obj.fields({"name", "widget_id"}, {"name", "widget_id"});
  if (!obj.ok()) return out;
  out.name = obj.text("name");
  if (!err.failed() && out.name != "tap") err.fail("unknown event name " + out.name);
  out.widget_id = obj.text("widget_id");
  return out;
}

Error parse_error(const json::Value& body, Err& err) {
  Error out;
  Obj obj(body, err, "body");
  obj.fields({"code", "text", "peer_v"}, {"code", "text"});
  obj.deny_null("peer_v");
  if (!obj.ok()) return out;
  out.code = obj.choice("code", kErrorCodes, "error code");
  out.text = obj.text("text");
  if (obj.has("peer_v")) out.peer_v = obj.small_int("peer_v");
  return out;
}

ParseResult failure(std::string text) {
  ParseResult result;
  result.error = std::move(text);
  return result;
}

ParseResult parse_document(const json::Value& root, bool from_hub) {
  Err err;
  Obj envelope(root, err, "envelope");
  envelope.fields({"t", "v", "seq", "body"}, {"t", "v", "seq", "body"});
  if (err.failed()) return failure(err.message);
  std::int64_t version = envelope.integer("v");
  if (err.failed()) return failure(err.message);
  if (version != kProtocolVersion) {
    return failure("unsupported protocol version " + std::to_string(version));
  }
  std::string type = envelope.text("t");
  if (err.failed()) return failure(err.message);
  if (from_hub &&
      (type == "hello" || type == "command" || type == "pair" || type == "event" ||
       type == "message_ack")) {
    return failure("wrong_direction");
  }
  std::int64_t seq = envelope.integer("seq");
  if (err.failed()) return failure(err.message);
  if (seq < 1) return failure("seq 0 is reserved");
  const json::Value* body = root.find("body");
  if (body == nullptr || !body->is_object()) return failure("body must be an object");

  Envelope out;
  out.v = static_cast<int>(version);
  out.seq = seq;
  if (type == "hello") {
    out.message = parse_hello(*body, err);
  } else if (type == "command") {
    out.message = parse_command(*body, err);
  } else if (type == "pair") {
    out.message = parse_pair(*body, err);
  } else if (type == "pairing_pending") {
    out.message = parse_pairing_pending(*body, err);
  } else if (type == "pairing_failed") {
    out.message = parse_pairing_failed(*body, err);
  } else if (type == "paired") {
    out.message = parse_paired(*body, err);
  } else if (type == "pairing_expired") {
    out.message = parse_pairing_expired(*body, err);
  } else if (type == "snapshot") {
    out.message = parse_snapshot(*body, err);
  } else if (type == "entity_delta") {
    out.message = parse_entity_delta(*body, err);
  } else if (type == "ack") {
    out.message = parse_ack(*body, err);
  } else if (type == "alert") {
    out.message = parse_alert(*body, err);
  } else if (type == "config") {
    out.message = parse_config(*body, err);
  } else if (type == "theme") {
    out.message = parse_theme(*body, err);
  } else if (type == "forecast") {
    out.message = parse_forecast(*body, err);
  } else if (type == "calendar") {
    out.message = parse_calendar(*body, err);
  } else if (type == "assistant") {
    out.message = parse_assistant(*body, err);
  } else if (type == "event") {
    out.message = parse_event(*body, err);
  } else if (type == "message_show") {
    out.message = parse_message_show(*body, err);
  } else if (type == "message_clear") {
    out.message = parse_message_clear(*body, err);
  } else if (type == "message_ack") {
    out.message = parse_message_ack(*body, err);
  } else if (type == "play_sound") {
    out.message = parse_play_sound(*body, err);
  } else if (type == "speak_start") {
    out.message = parse_speak_start(*body, err);
  } else if (type == "speak_done") {
    out.message = parse_speak_done(*body, err);
  } else if (type == "error") {
    out.message = parse_error(*body, err);
  } else {
    return failure("unknown message type " + type);
  }
  if (err.failed()) return failure(err.message);
  ParseResult result;
  result.envelope = std::move(out);
  return result;
}

// ---- write ----

json::Value text_value(std::string_view text) { return json::Value::string(text); }

// 206 -> 20.6, 140 -> 14
json::Value deci_value(int tenths) {
  if (tenths % 10 == 0) return json::Value::integer(tenths / 10);
  return json::Value::number(tenths / 10.0);
}

json::Value entities_value(const std::vector<EntityState>& entities) {
  json::Value list = json::Value::array();
  for (const EntityState& e : entities) {
    json::Value obj = json::Value::object();
    obj.set("id", text_value(e.id));
    obj.set("kind", text_value(wire(e.kind)));
    obj.set("name", text_value(e.name));
    obj.set("state", text_value(e.state));
    if (e.brightness) obj.set("brightness", json::Value::integer(*e.brightness));
    if (e.position) obj.set("position", json::Value::integer(*e.position));
    if (e.current_temperature) obj.set("current_temperature", deci_value(*e.current_temperature));
    if (e.target_temperature) obj.set("target_temperature", deci_value(*e.target_temperature));
    if (e.hvac_action) obj.set("hvac_action", text_value(*e.hvac_action));
    if (e.unit) obj.set("unit", text_value(*e.unit));
    if (e.device_class) obj.set("device_class", text_value(*e.device_class));
    list.push(std::move(obj));
  }
  return list;
}

json::Value slots_value(const std::vector<ForecastSlot>& slots) {
  json::Value list = json::Value::array();
  for (const ForecastSlot& s : slots) {
    json::Value obj = json::Value::object();
    obj.set("at", text_value(s.at));
    if (s.temperature) obj.set("temperature", deci_value(*s.temperature));
    if (s.low) obj.set("low", deci_value(*s.low));
    if (!s.condition.empty()) obj.set("condition", text_value(s.condition));
    if (s.precipitation) obj.set("precipitation", json::Value::integer(*s.precipitation));
    list.push(std::move(obj));
  }
  return list;
}

struct BodyWriter {
  json::Value operator()(const Hello& m) const {
    json::Value obj = json::Value::object();
    obj.set("frame_id", text_value(m.frame_id));
    obj.set("app_version", text_value(m.app_version));
    obj.set("protocol_version", json::Value::integer(m.protocol_version));
    json::Value screen = json::Value::object();
    screen.set("width", json::Value::integer(m.screen.width));
    screen.set("height", json::Value::integer(m.screen.height));
    obj.set("screen", std::move(screen));
    if (!m.features.empty()) {
      json::Value list = json::Value::array();
      for (const std::string& feature : m.features) list.push(text_value(feature));
      obj.set("features", std::move(list));
    }
    if (m.token) obj.set("token", text_value(*m.token));
    if (m.pair) obj.set("pair", json::Value::boolean(true));
    return obj;
  }
  json::Value operator()(const Command& m) const {
    json::Value obj = json::Value::object();
    obj.set("request_id", text_value(m.request_id));
    obj.set("name", text_value(m.name));
    obj.set("entity_id", text_value(m.entity_id));
    obj.set("service", text_value(m.service));
    obj.set("data", m.data);
    if (m.confirm) obj.set("confirm", json::Value::boolean(true));
    return obj;
  }
  json::Value operator()(const Pair& m) const {
    json::Value obj = json::Value::object();
    obj.set("code", text_value(m.code));
    return obj;
  }
  json::Value operator()(const PairingPending& m) const {
    json::Value obj = json::Value::object();
    obj.set("expires_in_s", json::Value::integer(m.expires_in_s));
    return obj;
  }
  json::Value operator()(const PairingFailed& m) const {
    json::Value obj = json::Value::object();
    obj.set("reason", text_value(m.reason));
    obj.set("attempts_left", json::Value::integer(m.attempts_left));
    return obj;
  }
  json::Value operator()(const Paired& m) const {
    json::Value obj = json::Value::object();
    obj.set("token", text_value(m.token));
    return obj;
  }
  json::Value operator()(const PairingExpired&) const { return json::Value::object(); }
  json::Value operator()(const Snapshot& m) const {
    json::Value obj = json::Value::object();
    obj.set("entities", entities_value(m.entities));
    json::Value layout = json::Value::object();
    layout.set("id", text_value(m.layout_id));
    obj.set("layout", std::move(layout));
    return obj;
  }
  json::Value operator()(const EntityDelta& m) const {
    json::Value obj = json::Value::object();
    obj.set("entities", entities_value(m.entities));
    return obj;
  }
  json::Value operator()(const Ack& m) const {
    json::Value obj = json::Value::object();
    obj.set("request_id", text_value(m.request_id));
    obj.set("ok", json::Value::boolean(m.ok));
    if (m.error) obj.set("error", text_value(*m.error));
    return obj;
  }
  json::Value operator()(const Alert& m) const {
    json::Value obj = json::Value::object();
    obj.set("level", text_value(wire(m.level)));
    obj.set("title", text_value(m.title));
    obj.set("text", text_value(m.text));
    if (m.ttl_ms) obj.set("ttl_ms", json::Value::integer(*m.ttl_ms));
    return obj;
  }
  json::Value operator()(const Config& m) const {
    json::Value obj = json::Value::object();
    obj.set("night_mode", text_value(wire(m.night_mode)));
    if (m.profile) obj.set("profile", text_value(*m.profile));
    if (m.template_json) obj.set("template", *m.template_json);
    return obj;
  }
  json::Value operator()(const Forecast& m) const {
    json::Value obj = json::Value::object();
    json::Value list = json::Value::array();
    for (const ForecastReport& r : m.reports) {
      json::Value report = json::Value::object();
      report.set("entity_id", text_value(r.entity_id));
      if (!r.condition.empty()) report.set("condition", text_value(r.condition));
      if (r.temperature) report.set("temperature", deci_value(*r.temperature));
      if (r.unit) report.set("unit", text_value(*r.unit));
      report.set("daily", slots_value(r.daily));
      report.set("hourly", slots_value(r.hourly));
      list.push(std::move(report));
    }
    obj.set("reports", std::move(list));
    return obj;
  }
  json::Value operator()(const Calendar& m) const {
    json::Value obj = json::Value::object();
    json::Value list = json::Value::array();
    for (const CalendarEvent& e : m.events) {
      json::Value event = json::Value::object();
      event.set("entity_id", text_value(e.entity_id));
      event.set("summary", text_value(e.summary));
      event.set("start_ms", json::Value::integer(e.start_ms));
      event.set("end_ms", json::Value::integer(e.end_ms));
      event.set("all_day", json::Value::boolean(e.all_day));
      list.push(std::move(event));
    }
    obj.set("events", std::move(list));
    return obj;
  }
  json::Value operator()(const Theme& m) const {
    json::Value obj = json::Value::object();
    obj.set("id", text_value(m.id));
    obj.set("background", text_value(m.background));
    obj.set("foreground", text_value(m.foreground));
    obj.set("accent", text_value(m.accent));
    return obj;
  }
  json::Value operator()(const Assistant& m) const {
    json::Value obj = json::Value::object();
    if (m.preset) obj.set("preset", text_value(*m.preset));
    if (m.sequence) obj.set("sequence", text_value(*m.sequence));
    if (m.look) {
      json::Value look = json::Value::object();
      look.set("x", json::Value::number(m.look->x));
      look.set("y", json::Value::number(m.look->y));
      obj.set("look", std::move(look));
    }
    if (m.clock) obj.set("clock", text_value(wire(*m.clock)));
    return obj;
  }
  json::Value operator()(const MessageShow& m) const {
    json::Value obj = json::Value::object();
    obj.set("id", text_value(m.id));
    obj.set("text", text_value(m.text));
    if (m.title) obj.set("title", text_value(*m.title));
    obj.set("priority", text_value(wire(m.priority)));
    obj.set("surface", text_value(wire(m.surface)));
    obj.set("sender", text_value(m.sender));
    if (m.show_ms) obj.set("show_ms", json::Value::integer(*m.show_ms));
    obj.set("unread", json::Value::integer(m.unread));
    if (m.eyes) obj.set("eyes", text_value(*m.eyes));
    if (m.coalesced) obj.set("coalesced", json::Value::boolean(true));
    return obj;
  }
  json::Value operator()(const MessageClear& m) const {
    json::Value obj = json::Value::object();
    obj.set("id", text_value(m.id));
    obj.set("reason", text_value(wire(m.reason)));
    return obj;
  }
  json::Value operator()(const PlaySound& m) const {
    json::Value obj = json::Value::object();
    obj.set("sound", text_value(m.sound));
    if (m.priority) obj.set("priority", text_value(wire(*m.priority)));
    return obj;
  }
  json::Value operator()(const SpeakStart& m) const {
    json::Value obj = json::Value::object();
    if (m.text) obj.set("text", text_value(*m.text));
    return obj;
  }
  json::Value operator()(const SpeakDone&) const { return json::Value::object(); }
  json::Value operator()(const MessageAck& m) const {
    json::Value obj = json::Value::object();
    obj.set("id", text_value(m.id));
    return obj;
  }
  json::Value operator()(const Event& m) const {
    json::Value obj = json::Value::object();
    obj.set("name", text_value(m.name));
    obj.set("widget_id", text_value(m.widget_id));
    return obj;
  }
  json::Value operator()(const Error& m) const {
    json::Value obj = json::Value::object();
    obj.set("code", text_value(wire(m.code)));
    obj.set("text", text_value(m.text));
    if (m.peer_v) obj.set("peer_v", json::Value::integer(*m.peer_v));
    return obj;
  }
};

}  // namespace

const char* wire(EntityKind value) { return name_of(kEntityKinds, value); }
const char* wire(AlertLevel value) { return name_of(kAlertLevels, value); }
const char* wire(MessagePriority value) { return name_of(kPriorities, value); }
const char* wire(MessageSurface value) { return name_of(kSurfaces, value); }
const char* wire(ClearReason value) { return name_of(kReasons, value); }
const char* wire(ClockMode value) { return name_of(kClockModes, value); }
const char* wire(NightMode value) { return name_of(kNightModes, value); }
const char* wire(ErrorCode value) { return name_of(kErrorCodes, value); }

const char* type_name(const Message& message) {
  struct Namer {
    const char* operator()(const Hello&) const { return "hello"; }
    const char* operator()(const Command&) const { return "command"; }
    const char* operator()(const Pair&) const { return "pair"; }
    const char* operator()(const PairingPending&) const { return "pairing_pending"; }
    const char* operator()(const PairingFailed&) const { return "pairing_failed"; }
    const char* operator()(const Paired&) const { return "paired"; }
    const char* operator()(const PairingExpired&) const { return "pairing_expired"; }
    const char* operator()(const Snapshot&) const { return "snapshot"; }
    const char* operator()(const EntityDelta&) const { return "entity_delta"; }
    const char* operator()(const Ack&) const { return "ack"; }
    const char* operator()(const Alert&) const { return "alert"; }
    const char* operator()(const Config&) const { return "config"; }
    const char* operator()(const Forecast&) const { return "forecast"; }
    const char* operator()(const Calendar&) const { return "calendar"; }
    const char* operator()(const Theme&) const { return "theme"; }
    const char* operator()(const Assistant&) const { return "assistant"; }
    const char* operator()(const MessageShow&) const { return "message_show"; }
    const char* operator()(const MessageClear&) const { return "message_clear"; }
    const char* operator()(const MessageAck&) const { return "message_ack"; }
    const char* operator()(const PlaySound&) const { return "play_sound"; }
    const char* operator()(const SpeakStart&) const { return "speak_start"; }
    const char* operator()(const SpeakDone&) const { return "speak_done"; }
    const char* operator()(const Event&) const { return "event"; }
    const char* operator()(const Error&) const { return "error"; }
  };
  return std::visit(Namer{}, message);
}

ParseResult parse(std::string_view raw) {
  json::ParseResult doc = json::parse(raw);
  if (!doc.ok) return failure(doc.error);
  return parse_document(doc.value, false);
}

ParseResult parse_from_hub(std::string_view raw) {
  json::ParseResult doc = json::parse(raw);
  if (!doc.ok) return failure(doc.error);
  return parse_document(doc.value, true);
}

json::Value to_json(const Envelope& envelope) {
  json::Value obj = json::Value::object();
  obj.set("t", json::Value::string(type_name(envelope.message)));
  obj.set("v", json::Value::integer(envelope.v));
  obj.set("seq", json::Value::integer(envelope.seq));
  obj.set("body", std::visit(BodyWriter{}, envelope.message));
  return obj;
}

std::string serialize(const Envelope& envelope) { return json::dump(to_json(envelope)); }

bool is_critical_entity(std::string_view entity_id) {
  std::string id;
  id.reserve(entity_id.size());
  for (char c : entity_id) id.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return id.rfind("lock.", 0) == 0 || id.rfind("alarm_control_panel.", 0) == 0 ||
         id.find("garage") != std::string::npos || id.find("auto.") != std::string::npos ||
         id.find("fahrzeug") != std::string::npos || id.find("tor.") != std::string::npos;
}

bool is_critical_service(std::string_view service, std::string_view entity_id) {
  std::string_view domain = service.substr(0, service.find('.'));
  if (domain == "lock" || domain == "alarm_control_panel") return true;
  if (is_critical_entity(entity_id)) return true;
  if (domain == "cover") {
    std::string id(entity_id);
    for (char& c : id) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (id.find("tor") != std::string::npos) return true;
  }
  return false;
}

}  // namespace fz::proto
