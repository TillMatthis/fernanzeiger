// Protocol v1 messages: parse, build, and the per-direction sequence gate.
//
// Strict on purpose, like the hub and the Android frame. Unknown fields are rejected, `null` is
// rejected for an optional field, and only version 1 is read. `protocol/fixtures/` is the shared
// proof; the host tests run every file in it.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "fz/json.h"
#include "fz/psram_alloc.h"

namespace fz::proto {

constexpr int kProtocolVersion = 1;
constexpr const char* kCallService = "call_service";
// hello.features
constexpr const char* kFeatureLayoutProfile = "layout_profile";
constexpr const char* kFeatureRest = "rest";
constexpr const char* kFeatureEntityUnits = "entity_units";
constexpr const char* kFeatureAudioOut = "audio_out";
constexpr const char* kFeatureOta = "ota";
constexpr const char* kFeatureAssets = "assets";

enum class EntityKind { Light, Switch, Sensor, BinarySensor, Climate, Scene, Cover, Fan, Todo };
enum class AlertLevel { Info, Nudge, Urgent };
enum class MessagePriority { Info, Normal, Important, Critical };
enum class MessageSurface { Badge, Bubble, Takeover };
enum class ClearReason { Ack, Expired, Deleted, Replaced };
enum class ClockMode { Auto, Large, Small, Hidden };
enum class NightMode { Auto, On, Off };
enum class ErrorCode {
  VersionMismatch,
  InconsistentVersion,
  ReservedSeq,
  Malformed,
  UnknownType,
  UnknownCommand,
  WrongDirection,
  SeqGap,
  NotPaired,
};

// The text on the wire, e.g. "binary_sensor".
const char* wire(EntityKind value);
const char* wire(AlertLevel value);
const char* wire(MessagePriority value);
const char* wire(MessageSurface value);
const char* wire(ClearReason value);
const char* wire(ClockMode value);
const char* wire(NightMode value);
const char* wire(ErrorCode value);

struct Screen {
  int width = 0;
  int height = 0;
  bool operator==(const Screen& other) const {
    return width == other.width && height == other.height;
  }
};

struct Hello {
  std::string frame_id;
  std::string app_version;
  int protocol_version = kProtocolVersion;
  Screen screen;
  std::vector<std::string> features;
  // The token the hub issued after pairing. Empty on the first join, which
  // then sets `pair` instead.
  std::optional<std::string> token;
  // Ask the hub to start pairing this frame.
  bool pair = false;
};

struct Command {
  std::string request_id;
  std::string name;
  std::string entity_id;
  std::string service;
  json::Value data = json::Value::object();
  // The user confirmed this call on the frame. Required for critical services.
  bool confirm = false;
};

// Frame → hub: answer to `pairing_pending` with the one-time code the hub's
// admin frontend showed.
struct Pair {
  std::string code;
};

// Hub → frame: the `hello` with `pair` started a pending approval.
struct PairingPending {
  std::int64_t expires_in_s = 0;
};

// Hub → frame: a wrong `pair` code.
struct PairingFailed {
  std::string reason;
  std::uint32_t attempts_left = 0;
};

// Hub → frame: pairing succeeded; the token is sent exactly once.
struct Paired {
  std::string token;
};

// Hub → frame: the pending entry expired; the frame is unpaired again.
struct PairingExpired {};

/// Ack error for a critical service call sent without `confirm`.
constexpr const char* kCriticalNeedsConfirm = "critical_needs_confirm";

/// Critical house actions: locks, alarms, garage doors, vehicles. Mirrors the
/// hub's gate (hub server session.rs `is_critical_service_call`).
bool is_critical_entity(std::string_view entity_id);
bool is_critical_service(std::string_view service, std::string_view entity_id);

struct EntityState {
  // Lasting entity graph strings live in PSRAM on ESP (Phase F item 3).
  fz::String id;
  EntityKind kind = EntityKind::Light;
  fz::String name;
  fz::String state;
  std::optional<int> brightness;           // 0..255
  std::optional<int> current_temperature;  // tenths of a degree: 206 is 20.6
  std::optional<int> target_temperature;
  std::optional<fz::String> hvac_action;
  std::optional<int> position;  // cover, 0 closed .. 100 open
  std::optional<fz::String> unit;          // sensor: "°C", "%", "W"
  std::optional<fz::String> device_class;  // sensor, binary_sensor: "temperature", "door"
};

struct Snapshot {
  std::vector<EntityState> entities;
  std::string layout_id;
};

struct EntityDelta {
  std::vector<EntityState> entities;
};

struct Ack {
  std::string request_id;
  bool ok = false;
  std::optional<std::string> error;
};

struct Alert {
  AlertLevel level = AlertLevel::Info;
  std::string title;
  std::string text;
  std::optional<std::int64_t> ttl_ms;
};

struct Config {
  NightMode night_mode = NightMode::Auto;
  // The screen profile the hub chose. Sent only to a client that listed `layout_profile`.
  std::optional<std::string> profile;
  // The frame template as received. `model::parse_template` reads it.
  std::optional<json::Value> template_json;
};

struct ForecastSlot {
  std::string at;
  std::optional<int> temperature;  // tenths
  std::string condition;
  std::optional<int> precipitation;
  std::optional<int> low;  // tenths
};

struct ForecastReport {
  std::string entity_id;
  std::string condition;
  std::optional<int> temperature;  // tenths
  std::optional<std::string> unit;
  std::vector<ForecastSlot> daily;
  std::vector<ForecastSlot> hourly;
};

struct Forecast {
  std::vector<ForecastReport> reports;
};

struct CalendarEvent {
  std::string entity_id;
  std::string summary;
  std::int64_t start_ms = 0;
  std::int64_t end_ms = 0;
  bool all_day = false;
};

struct Calendar {
  std::vector<CalendarEvent> events;
};

struct Theme {
  std::string id;
  std::string background;  // #rrggbb
  std::string foreground;
  std::string accent;
};

struct Look {
  double x = 0;  // 0..1
  double y = 0;
};

struct Assistant {
  std::optional<std::string> preset;
  std::optional<std::string> sequence;
  std::optional<Look> look;
  std::optional<ClockMode> clock;
};

struct MessageShow {
  std::string id;
  std::string text;
  std::optional<std::string> title;
  MessagePriority priority = MessagePriority::Normal;
  MessageSurface surface = MessageSurface::Bubble;
  std::string sender;
  std::optional<std::int64_t> show_ms;
  int unread = 0;
  std::optional<std::string> eyes;
  bool coalesced = false;
};

struct MessageClear {
  std::string id;
  ClearReason reason = ClearReason::Ack;
};

struct MessageAck {
  std::string id;
};

// Hub → frame: play a built-in sound (design/sounds) on the speaker.
struct PlaySound {
  std::string sound;
  std::optional<MessagePriority> priority;
};

// Hub → frame: a spoken announcement starts. Binary PCM frames (s16le, 16 kHz
// mono) follow on the socket until SpeakDone. Only sent to audio_out frames.
struct SpeakStart {
  std::optional<std::string> text;
};

// Hub → frame: the last binary PCM frame of a SpeakStart was sent.
struct SpeakDone {};

struct Event {
  std::string name;  // "tap"
  std::string widget_id;
};

struct Error {
  ErrorCode code = ErrorCode::Malformed;
  std::string text;
  std::optional<int> peer_v;
};

using Message = std::variant<Hello, Command, Pair, Snapshot, EntityDelta, Ack, Alert, Config, Forecast,
                             Calendar, Theme, Assistant, MessageShow, MessageClear, MessageAck,
                             PlaySound, SpeakStart, SpeakDone, Event, Error, PairingPending,
                             PairingFailed, Paired, PairingExpired>;

// "hello", "snapshot", ...
const char* type_name(const Message& message);

struct Envelope {
  int v = kProtocolVersion;
  std::int64_t seq = 1;
  Message message;
};

struct ParseResult {
  std::optional<Envelope> envelope;
  std::string error;  // set when there is no envelope
  bool ok() const { return envelope.has_value(); }
};

// Read one envelope in either direction (fixtures round-trip through this).
ParseResult parse(std::string_view raw);

// Read a message the hub sent. A message that only a frame sends (`hello`, `command`, `event`,
// `message_ack`) is "wrong_direction" before its body is read.
ParseResult parse_from_hub(std::string_view raw);

json::Value to_json(const Envelope& envelope);
std::string serialize(const Envelope& envelope);

// Per-direction sequence counter. The first value is 1. A gap or a replay leaves it where it was.
class SeqGate {
 public:
  std::int64_t peek() const { return next_; }
  std::int64_t issue() { return next_++; }
  bool observe(std::int64_t seq) {
    if (seq != next_) return false;
    ++next_;
    return true;
  }

 private:
  std::int64_t next_ = 1;
};

// Delay before the next dial: doubles until the cap, a successful open resets it.
class ReconnectBackoff {
 public:
  static constexpr std::int64_t kInitialMs = 1000;
  static constexpr int kFactor = 2;
  static constexpr std::int64_t kCapMs = 30000;

  std::int64_t next_delay_ms() {
    std::int64_t delay = current_;
    std::int64_t grown = current_ * kFactor;
    current_ = grown > kCapMs ? kCapMs : grown;
    return delay;
  }
  void reset() { current_ = kInitialMs; }

 private:
  std::int64_t current_ = kInitialMs;
};

}  // namespace fz::proto
