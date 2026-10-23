// A renderer that builds the screen from LVGL objects of its own, in place of the app drawing
// everything in one object (docs/esp32-rendering.md). The app keeps the touch, the navigation and
// the view's state; the renderer brings its objects up to date from the view when that state
// changes, and moves the eyes when they move.
#pragma once

#include <cstdint>

#include "fz/ui/lvgl_private.h"

namespace fz::ui {

class PanelView;

class Renderer {
 public:
  virtual ~Renderer() = default;
  // Build the screen under `parent`. The app puts its touch layer on top afterwards.
  virtual void build(lv_obj_t* parent) = 0;
  // The view's state changed (picture, press, link, takeover, the minute): update the objects.
  virtual void sync(PanelView& view, std::int64_t now, std::int64_t wall) = 0;
  // Every tick: `moving` while the rig moves. A renderer that paints the eyes elsewhere shows the
  // finished picture here, also after the rig has stopped.
  virtual void eyes(PanelView& view, std::int64_t now, bool moving) = 0;
};

}  // namespace fz::ui
