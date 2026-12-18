// The panel app: wires the session with the hub, the navigation, the calendar filters, the
// assistant tile and the view, and puts the view on an LVGL screen. Port of FrameActivity.kt. It
// runs on the one task that touches LVGL; the transport feeds the Session, and tick() picks up
// what changed.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "fz/assistant.h"
#include "fz/calendar.h"
#include "fz/controls.h"
#include "fz/motion_doc.h"
#include "fz/nav.h"
#include "fz/rest.h"
#include "fz/session.h"
#include "fz/theme.h"
#include "fz/time.h"
#include "fz/ui/fonts.h"
#include "fz/ui/painter.h"
#include "fz/ui/panel_view.h"
#include "fz/ui/renderer.h"
#include "fz/ui/settings_view.h"
#include "fz/ui/lvgl_private.h"

namespace fz::ui {

class App {
 public:
  App(client::Session& session, Fonts& fonts, motion::AssistantMotion motion, time::Zone zone,
      const theme::Theme& theme = theme::builtin());
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  // Draw with `renderer` instead of one object that paints everything. Before attach(); not owned.
  void set_renderer(Renderer* renderer) { renderer_ = renderer; }
  // Put the panel on `parent` (a screen): one object that draws everything and takes the touches,
  // or, with a renderer, the renderer's objects and a touch layer on top of them.
  void attach(lv_obj_t* parent);
  lv_obj_t* object() { return object_; }

  // Once per loop with a monotonic `now` and the wall clock: takes the session's events, runs
  // idle and the assistant, and invalidates what has to be drawn again. Returns how many ms the
  // caller may wait before the next tick.
  std::int64_t tick(std::int64_t now, std::int64_t wall);

  // Touches in panel px. The LVGL object calls these; tests and the screenshot tool may too.
  void touch_down(float x, float y, std::int64_t now);
  void touch_move(float x, float y, std::int64_t now);
  void touch_up(float x, float y, bool cancel, std::int64_t now);
  void touch_long(std::int64_t now);

  PanelView& view() { return view_; }
  client::PanelNav& nav() { return nav_; }
  client::AssistantController& assistant() { return assistant_; }
  // Blink, saccades and wander of the eyes. Off for pictures that have to be the same every run.
  void set_idle_motion(bool on) { idle_motion_ = on; }
  // Called on a long press on the rail background: the settings of the device.
  void set_on_settings(std::function<void()> callback) { on_settings_ = std::move(callback); }
  // Open the settings overlay (device settings + pairing keypad). Called on the rail long press
  // and on the "Einstellungen" entry on the overview.
  void open_settings();
  // Device info shown read-only in the settings form; call once after config load.
  void set_device_info(std::string frame_id, std::string hub_url, int brightness) {
    frame_id_ = std::move(frame_id);
    hub_url_ = std::move(hub_url);
    brightness_ = brightness;
  }
  // Settings form callbacks: backlight percent (also saved by the caller) and Wi-Fi reset.
  void set_on_brightness(std::function<void(int)> callback) { on_brightness_ = std::move(callback); }
  void set_on_wifi_reset(std::function<void()> callback) { on_wifi_reset_ = std::move(callback); }
  // Called when the assistant is tapped and there is no message to ack (tap-to-talk).
  void set_on_voice_tap(std::function<void()> callback) { on_voice_tap_ = std::move(callback); }
  // Called when the hub sends play_sound: play it on the speaker (quiet hours may mute it).
  void set_on_sound(std::function<void(const proto::PlaySound&)> callback) { on_sound_ = std::move(callback); }
  // Called when the hub starts / ends a speak announcement (speak_start / speak_done).
  void set_on_speak_started(std::function<void(const proto::SpeakStart&)> callback) { on_speak_started_ = std::move(callback); }
  void set_on_speak_ended(std::function<void()> callback) { on_speak_ended_ = std::move(callback); }
  // Called with the backlight percent (1 to 100) when it changes: the panel sleeps dim, a touch in
  // quiet hours half bright, a takeover at full brightness.
  void set_on_backlight(std::function<void(int)> callback) { on_backlight_ = std::move(callback); }
  client::Rest& rest() { return rest_; }

 private:
  void handle(const std::vector<Intent>& intents, std::int64_t now);
  void refresh(std::int64_t now);
  void invalidate();
  void place_assistant(std::int64_t now);
  void apply_template(std::int64_t now);
  void configure_rest();
  // What the assistant and the screen do for a rest event; true when the picture changed.
  bool apply_rest(client::RestEvent event, std::int64_t now);
  void update_backlight();
  void update_pairing_status();
  static void on_event(lv_event_t* e);

  client::Session& session_;
  Fonts& fonts_;
  IconCache icons_;
  PanelView view_;
  client::PanelNav nav_;
  calendar::CalendarFilters filters_;
  client::AssistantController assistant_;
  client::SliderThrottle light_throttle_;
  client::SliderThrottle heat_throttle_;
  client::Rest rest_;
  std::function<void()> on_settings_;
  std::function<void(int)> on_brightness_;
  std::function<void()> on_wifi_reset_;
  std::string frame_id_;
  std::string hub_url_;
  int brightness_ = 100;
  std::function<void()> on_voice_tap_;
  std::function<void(const proto::PlaySound&)> on_sound_;
  std::function<void(const proto::SpeakStart&)> on_speak_started_;
  std::function<void()> on_speak_ended_;
  std::function<void(int)> on_backlight_;
  int backlight_ = -1;
  bool swallow_ = false;  // the touch in progress only woke the panel
  Renderer* renderer_ = nullptr;
  lv_obj_t* object_ = nullptr;
  SettingsView settings_;
  ConfirmView confirm_;
  std::optional<Intent> pending_confirm_;
  std::int64_t now_ = 0;
  std::int64_t wall_ = 0;
  std::int64_t minute_ = -1;
  std::set<std::string> flashing_;
  std::string assistant_setup_;  // the tile options last applied to the rig
  bool started_ = false;
  bool idle_motion_ = true;
};

}  // namespace fz::ui
