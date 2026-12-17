// The client's conversation with the hub, with no socket in it. The transport feeds in what
// happens (the socket opened, closed, a text frame arrived) and carries out what comes back
// (send this text, close with this code, dial again after this delay). Ported from HubSocket.kt and
// the wiring in FrameActivity.kt: the same rules for the sequence gates, the version errors, the
// reconnect backoff, the snapshot and delta handling, the cached template and the optimistic light
// and switch state.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "fz/boards.h"
#include "fz/controls.h"
#include "fz/model.h"
#include "fz/proto.h"
#include "fz/sensor.h"

namespace fz::client {

enum class Link { Connecting, Connected, Disconnected };

struct SessionConfig {
  std::string frame_id;
  std::string app_version;
  proto::Screen screen;
  std::vector<std::string> features = {proto::kFeatureLayoutProfile, proto::kFeatureRest,
                                       proto::kFeatureEntityUnits, proto::kFeatureAudioOut,
                                       proto::kFeatureOta, proto::kFeatureAssets};
  // The token the hub issued after pairing. Empty: the next `hello` asks to pair.
  std::optional<std::string> frame_token;
};

// What the transport has to do.
struct Action {
  enum class Kind { Send, Close, Dial } kind = Kind::Send;
  std::string text;             // Send: the text frame; Close: the reason
  int code = 0;                 // Close: the WebSocket close code
  std::int64_t delay_ms = 0;    // Dial: wait this long, then call begin_connect()
};

// What the UI may want to know. Taken with take_events().
struct LinkChanged {
  Link link;
  int entities;
};
struct EntitiesChanged {};
struct ConfigApplied {
  proto::NightMode night_mode;
  std::string profile_id;
  bool template_changed;
};
struct TemplateRejected {
  std::string reason;
};
struct ForecastReceived {
  proto::Forecast forecast;
};
struct CalendarReceived {
  proto::Calendar calendar;
};
struct AssistantCue {
  proto::Assistant cue;
};
struct MessageShown {
  proto::MessageShow message;
};
struct MessageCleared {
  proto::MessageClear clear;
};
struct SoundCue {
  proto::PlaySound sound;
};
struct SpeakStarted {
  proto::SpeakStart start;
};
struct SpeakEnded {};
struct AlertReceived {
  proto::Alert alert;
};
struct ThemeReceived {
  proto::Theme theme;
};
struct AckReceived {
  proto::Ack ack;
};
struct PairingPendingReceived {
  std::int64_t expires_in_s;
};
struct PairingFailedReceived {
  std::string reason;
  std::uint32_t attempts_left;
};
struct PairedReceived {};
struct PairingExpiredReceived {};
struct NotPairedReceived {};
using Event = std::variant<LinkChanged, EntitiesChanged, ConfigApplied, TemplateRejected,
                           ForecastReceived, CalendarReceived, AssistantCue, MessageShown,
                           MessageCleared, SoundCue, SpeakStarted, SpeakEnded, AlertReceived,
                           ThemeReceived, AckReceived, PairingPendingReceived, PairingFailedReceived,
                           PairedReceived, PairingExpiredReceived, NotPairedReceived>;

// What survives a restart: the last config the hub sent, so the panel can draw before it connects.
struct Cache {
  std::string profile_id;
  std::string template_json;
};

class Session {
 public:
  explicit Session(SessionConfig config);

  // ---- transport side ----
  // The transport is about to dial. Resets the gates and the entity list.
  void begin_connect();
  // The socket is open: sends `hello`.
  void connection_opened();
  // The socket is gone, however it ended. May ask for another dial.
  void connection_closed();
  // A text frame arrived.
  void on_text(std::string_view text);
  // A binary frame arrived. Forwarded to the speak sink only between SpeakStart and SpeakDone
  // (the hub streams s16le 16 kHz mono PCM that way); anything else is dropped.
  void on_binary(const std::uint8_t* data, std::size_t len);
  // Where SpeakStart…SpeakDone PCM goes. Cleared with a nullptr sink.
  void set_speak_sink(std::function<void(const std::uint8_t*, std::size_t)> sink);
  // True between SpeakStart and SpeakDone (also false after a disconnect mid-stream).
  bool speaking() const { return speaking_; }
  // The user stops the link (no reconnect).
  void stop();
  // The link was held by a version error, or by stop().
  bool held() const { return hold_; }

  std::vector<Action> take_actions();
  std::vector<Event> take_events();

  // ---- UI side ----
  Link link() const { return link_; }
  const std::string& frame_id() const { return config_.frame_id; }
  int entity_count() const { return static_cast<int>(entities_.size()); }
  const proto::EntityState* entity(std::string_view id) const;
  const std::vector<proto::EntityState>& entities() const { return entities_; }

  const model::FrameTemplate* frame_template() const { return template_ ? &*template_ : nullptr; }
  const model::Profile& profile() const { return *profile_; }
  proto::NightMode night_mode() const { return night_mode_; }

  // True after the first Snapshot and Config of this hub session (docs/esp32-memory-phase-f.md item 1).
  // Resets on begin_connect / disconnect. Voice must wait for this before dialing /audio.
  bool live_set_ready() const { return live_set_ready_; }

  TileBoard& tiles() { return tiles_; }
  const TileBoard& tiles() const { return tiles_; }
  SceneBoard& scenes() { return scenes_; }
  const SceneBoard& scenes() const { return scenes_; }
  CoverBoard& covers() { return covers_; }
  const CoverBoard& covers() const { return covers_; }
  SensorBoard& sensors() { return sensors_; }
  const SensorBoard& sensors() const { return sensors_; }
  ClimateBoard& climate() { return climate_; }
  const ClimateBoard& climate() const { return climate_; }
  // The last forecast and calendar the hub sent. Each message replaces the one before.
  const proto::Forecast& forecast() const { return forecast_; }
  const proto::Calendar& calendar() const { return calendar_; }

  // Light and switch gestures. They update the local state, then send the command. With no open
  // socket they revert at once and return false. `confirm` marks the command as user-confirmed;
  // the hub requires it for critical services (locks, alarms, garage, vehicles).
  bool toggle(const model::WidgetSpec& widget, bool confirm = false);
  bool commit_brightness(const std::string& entity_id, int brightness);
  // A scene lights up for a moment and runs. Reverts when it cannot be sent.
  bool activate_scene(const std::string& entity_id, std::int64_t now_ms);
  // One command per entity; a cover has no optimistic state, so nothing needs undoing.
  bool cover_command(CoverOp op, const std::vector<std::string>& entity_ids, bool confirm = false);
  bool set_climate_target(const std::string& entity_id, int tenths);
  bool set_climate_mode(const std::string& entity_id, const std::string& mode);
  // Any other command. False when it cannot be sent; the caller reverts what it changed.
  bool send_command(const proto::Command& command);
  bool send_tap(const std::string& widget_id);
  bool send_message_ack(const std::string& id);
  // Answer a `pairing_pending` with the code the user typed on the keypad.
  bool send_pair(const std::string& code);
  // Called once with the token when the hub answers `paired`. The caller persists it.
  void set_on_paired(std::function<void(std::string)> callback) { on_paired_ = std::move(callback); }
  // Pairing state for the settings page.
  bool has_frame_token() const { return config_.frame_token.has_value(); }
  bool pairing_pending() const { return pairing_pending_; }

  // ---- cache ----
  std::optional<Cache> export_cache() const;
  // Apply a cache from storage. False when it no longer reads or fits.
  bool import_cache(const Cache& cache);

 private:
  struct Gates {
    proto::SeqGate inbound;
    proto::SeqGate outbound;
  };

  bool socket_open() const { return open_; }
  bool send(const proto::Message& message);
  void settle(bool reconnect);
  void close(int code, const char* reason);
  void publish(Link next);
  void handle(const proto::Envelope& envelope);
  void apply_config(const proto::Config& config);
  bool apply_template(const json::Value& json, const model::Profile& profile, std::string* reason);

  SessionConfig config_;
  Link link_ = Link::Disconnected;
  bool open_ = false;
  bool hold_ = false;
  bool settled_ = true;
  Gates gates_;
  proto::ReconnectBackoff backoff_;
  std::vector<proto::EntityState> entities_;
  std::optional<model::FrameTemplate> template_;
  // Intentionally no retained template DOM — export_cache rebuilds JSON from FrameTemplate (Phase F item 3).
  const model::Profile* profile_;
  proto::NightMode night_mode_ = proto::NightMode::Auto;
  TileBoard tiles_;
  SceneBoard scenes_;
  CoverBoard covers_;
  SensorBoard sensors_;
  ClimateBoard climate_;
  proto::Forecast forecast_;
  proto::Calendar calendar_;
  std::vector<Action> actions_;
  std::vector<Event> events_;
  bool saw_snapshot_ = false;
  bool saw_config_ = false;
  bool live_set_ready_ = false;
  bool speaking_ = false;
  bool pairing_pending_ = false;
  std::function<void(const std::uint8_t*, std::size_t)> speak_sink_;
  std::function<void(std::string)> on_paired_;

  void refresh_live_set_ready();
};

}  // namespace fz::client
