// Where the panel's code is, for finding a freeze: the app, the renderers and the board's loop
// record the stage they enter in one global string. The firmware prints it when its watchdog finds
// the UI task stopped (main/main.cpp); nothing else reads it. A write is one pointer store.
#pragma once

namespace fz::ui {

inline const char* volatile& breadcrumb_slot() {
  static const char* volatile where = "boot";
  return where;
}

inline void breadcrumb(const char* where) { breadcrumb_slot() = where; }

}  // namespace fz::ui
