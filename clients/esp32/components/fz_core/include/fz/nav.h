// Which page is showing, plus the slider overlay and the details sheet. Idle returns to the
// template's home page and closes both. Touch time is supplied by the caller. Ported from
// PanelNav.kt.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "fz/model.h"

namespace fz::client {

class PanelNav {
 public:
  const model::FrameTemplate* frame_template() const { return template_ ? &*template_ : nullptr; }
  const std::string& page_id() const { return page_id_; }
  bool overview() const { return overview_; }
  const std::optional<std::string>& overlay_key() const { return overlay_key_; }
  const std::optional<std::string>& details_key() const { return details_key_; }

  // A new template: keeps the page when it still exists, else goes home. Closes what no longer
  // exists.
  void apply_template(const model::FrameTemplate& next);
  std::int64_t timeout_ms() const;
  void touch(std::int64_t now) { last_touch_ms_ = now; }
  bool idle_due(std::int64_t now) const;
  // Home, overlay closed, details closed. True when anything changed.
  bool go_idle();

  void open_page(const std::string& id);
  void open_overview();
  void open_heat(const std::string& entity_id);
  void open_overlay(const std::string& key);
  void close_overlay() { overlay_key_.reset(); }
  void open_details(const std::string& key);
  void close_details() { details_key_.reset(); }

 private:
  std::optional<model::FrameTemplate> template_;
  std::string page_id_ = "home";
  bool overview_ = false;
  std::optional<std::string> overlay_key_;
  std::optional<std::string> details_key_;
  std::int64_t last_touch_ms_ = 0;
};

}  // namespace fz::client
