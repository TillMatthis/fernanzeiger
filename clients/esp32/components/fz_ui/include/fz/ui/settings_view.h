// The settings overlay of the panel: device settings (frame id, hub URL, backlight slider,
// Wi-Fi reset) plus the pairing code keypad, and a yes/no confirm dialog for critical actions
// (locks, garage, alarms). Opened from the "Einstellungen" entry on the overview (or a long
// press on the rail background as recovery). Drawn over the panel with the Painter; touches are
// hit-tested here first while it is open.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>
#include <string>

#include "fz/model.h"
#include "fz/theme.h"

namespace fz::ui {

using model::Rect;

class Painter;

class SettingsView {
 public:
  // Called with the typed code when "Senden" is tapped (pairing).
  std::function<void(const std::string& code)> on_send_pair;
  // Called when the overlay closes.
  std::function<void()> on_close;
  // Called when the backlight slider is tapped (percent 0..100).
  std::function<void(int percent)> on_brightness;
  // Called when "WLAN zurücksetzen" is tapped.
  std::function<void()> on_wifi_reset;

  bool is_open() const { return open_; }
  void open(int screen_w, int screen_h) {
    open_ = true;
    code_.clear();
    screen_w_ = screen_w;
    screen_h_ = screen_h;
  }
  void close() {
    open_ = false;
    code_.clear();
    if (on_close) on_close();
  }

  // Status line under the title, set by the app from session events.
  void set_status(std::string status) { status_ = std::move(status); }
  // Device info shown read-only in the form.
  void set_device_info(std::string frame_id, std::string hub_url, int brightness) {
    frame_id_ = std::move(frame_id);
    hub_url_ = std::move(hub_url);
    brightness_ = brightness;
  }
  const std::string& code() const { return code_; }

  // Returns true when the touch was consumed by the overlay.
  bool touch(float x, float y);
  void draw(Painter& p, const theme::Theme& theme, bool night) const;

 private:
  struct Key {
    Rect rect;
    char digit = 0;   // '0'..'9'
    int action = 0;  // 1 = backspace, 2 = send, 3 = close, 4 = wifi reset, 5 = pairing toggle
  };
  std::vector<Key> keys() const;  // keypad keys (only meaningful while pairing_)
  Rect panel_rect() const;
  Rect slider_track() const;
  Rect code_field() const;

  bool open_ = false;
  bool pairing_ = false;  // keypad visible
  std::string code_;
  std::string status_;
  std::string frame_id_;
  std::string hub_url_;
  int brightness_ = 100;
  int screen_w_ = 0;
  int screen_h_ = 0;
};

// A yes/no dialog, e.g. before a lock or garage command runs.
class ConfirmView {
 public:
  std::function<void(bool yes)> on_answer;

  bool is_open() const { return open_; }
  void show(std::string question, int screen_w, int screen_h) {
    open_ = true;
    question_ = std::move(question);
    screen_w_ = screen_w;
    screen_h_ = screen_h;
  }
  void answer(bool yes) {
    open_ = false;
    if (on_answer) on_answer(yes);
  }
  bool touch(float x, float y);
  void draw(Painter& p, const theme::Theme& theme, bool night) const;

 private:
  bool open_ = false;
  std::string question_;
  int screen_w_ = 0;
  int screen_h_ = 0;
};

}  // namespace fz::ui
