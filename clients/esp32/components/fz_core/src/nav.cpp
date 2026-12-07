#include "fz/nav.h"

namespace fz::client {

void PanelNav::apply_template(const model::FrameTemplate& next) {
  template_ = next;
  if (!overview_ && next.page(page_id_) == nullptr) page_id_ = next.idle.home_page;
  if (overlay_key_ && next.widget(*overlay_key_) == nullptr) overlay_key_.reset();
  if (details_key_ && next.widget(*details_key_) == nullptr) details_key_.reset();
}

std::int64_t PanelNav::timeout_ms() const {
  if (!template_) return 0;
  return static_cast<std::int64_t>(template_->idle.timeout_s) * 1000;
}

bool PanelNav::idle_due(std::int64_t now) const {
  std::int64_t timeout = timeout_ms();
  if (timeout <= 0) return false;
  return now - last_touch_ms_ >= timeout;
}

bool PanelNav::go_idle() {
  std::string home = template_ ? template_->idle.home_page : page_id_;
  bool changed = overview_ || overlay_key_ || details_key_ || page_id_ != home;
  overview_ = false;
  overlay_key_.reset();
  details_key_.reset();
  page_id_ = home;
  return changed;
}

void PanelNav::open_page(const std::string& id) {
  if (!template_ || template_->page(id) == nullptr) return;
  page_id_ = id;
  overview_ = false;
  overlay_key_.reset();
  details_key_.reset();
}

void PanelNav::open_overview() {
  if (!template_) return;
  overview_ = true;
  overlay_key_.reset();
  details_key_.reset();
}

void PanelNav::open_heat(const std::string& entity_id) {
  if (!template_ || entity_id.empty()) return;
  overlay_key_ = "heat/" + entity_id;
  details_key_.reset();
}

void PanelNav::open_overlay(const std::string& key) {
  if (!template_ || template_->widget(key) == nullptr) return;
  overlay_key_ = key;
  details_key_.reset();
}

void PanelNav::open_details(const std::string& key) {
  if (!template_ || template_->widget(key) == nullptr) return;
  details_key_ = key;
  overlay_key_.reset();
}

}  // namespace fz::client
