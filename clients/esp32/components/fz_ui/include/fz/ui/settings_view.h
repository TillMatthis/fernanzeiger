// The settings overlay of the panel: pairing code keypad plus a yes/no confirm
// dialog for critical actions (locks, garage, alarms). Opened by a long press
// on the rail background. Drawn over the panel with the Painter; touches are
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
  const std::string& code() const { return code_; }

  // Returns true when the touch was consumed by the overlay.
  bool touch(float x, float y);
  void draw(Painter& p, const theme::Theme& theme, bool night) const;

 private:
  struct Key {
    Rect rect;
    char digit = 0;   // '0'..'9'
    int action = 0;   // 1 = backspace, 2 = send, 3 = close
  };
  std::vector<Key> keys() const;

  bool open_ = false;
  std::string code_;
  std::string status_;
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
