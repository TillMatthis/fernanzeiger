// State, animation and touch of the panel: the FrameView.kt half of PanelView.
#include <algorithm>
#include <cmath>

#include "fz/text.h"
#include "fz/ui/panel_view.h"

namespace fz::ui {

namespace {

constexpr float kPressDim = 0.7f;
constexpr float kSlop = 24.0f;

float mix(std::int64_t now, std::int64_t start, float from, float to, std::int64_t duration) {
  float t = panel::progress(now, start, duration);
  return from + (to - from) * t;
}

bool starts_with(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

}  // namespace

Rect PanelView::settings_button_rect() const {
  const Rect content = profile_->content();
  return {content.left, content.bottom - 76.0f, content.right, content.bottom - 16.0f};
}

PanelView::PanelView(const model::Profile& profile, const theme::Theme& theme, time::Zone zone)
    : profile_(&profile), theme_(theme), type_(&theme.type("regular")), zone_(zone), sheets_(panel::sheets(profile)) {}

void PanelView::set_profile(const model::Profile& profile) {
  profile_ = &profile;
  type_ = &theme_.type(profile.type_scale == model::TypeScale::Regular ? "regular" : "regular");
  sheets_ = panel::sheets(profile);
}

Rect PanelView::tile_box(const model::WidgetSpec& w) const { return profile_->rect(w.col, w.row, w.w, w.h); }

void PanelView::set_picture(Picture next, std::int64_t now) {
  bool moved = next.page_id != picture_.page_id || next.overview != picture_.overview;
  if (moved && picture_.frame_template != nullptr) {
    fade_from_ = picture_;
    fade_start_ = now;
  }
  std::optional<std::string> prev_overlay = picture_.overlay_key, prev_details = picture_.details_key;
  picture_ = std::move(next);
  latch_overlay(prev_overlay, picture_.overlay_key, now);
  latch_details(prev_details, picture_.details_key, now);
}

void PanelView::latch_overlay(const std::optional<std::string>& prev, const std::optional<std::string>& next,
                              std::int64_t now) {
  if (prev == next) return;
  float current = overlay_reveal(now);
  overlay_from_ = overlay_drawn_ ? current : 0.0f;
  overlay_start_ = now;
  if (next) {
    overlay_drawn_ = next;
    overlay_to_ = 1.0f;
  } else {
    overlay_to_ = 0.0f;
  }
}

void PanelView::latch_details(const std::optional<std::string>& prev, const std::optional<std::string>& next,
                              std::int64_t now) {
  if (prev == next) return;
  float current = details_reveal(now);
  details_from_ = details_drawn_ ? current : 0.0f;
  details_start_ = now;
  if (next) {
    details_drawn_ = next;
    details_to_ = 1.0f;
  } else {
    details_to_ = 0.0f;
  }
}

float PanelView::overlay_reveal(std::int64_t now) const {
  std::int64_t duration = overlay_to_ >= overlay_from_ ? panel::kOverlayInMs : panel::kOverlayOutMs;
  return mix(now, overlay_start_, overlay_from_, overlay_to_, duration);
}

float PanelView::details_reveal(std::int64_t now) const {
  return mix(now, details_start_, details_from_, details_to_, panel::kOverlayInMs);
}

void PanelView::press_toward(const std::optional<std::string>& key, float target, std::int64_t now) {
  press_from_ = press_alpha(now);
  press_to_ = target;
  press_start_ = now;
  press_key_ = key;
}

void PanelView::release_press(std::int64_t now) {
  press_from_ = press_alpha(now);
  press_to_ = 1.0f;
  press_start_ = now;
}

float PanelView::press_alpha(std::int64_t now) {
  float t = panel::progress(now, press_start_, panel::kPressMs);
  float value = press_from_ + (press_to_ - press_from_) * t;
  if (t >= 1.0f && press_to_ == 1.0f) press_key_.reset();
  return value;
}

bool PanelView::animating(std::int64_t now) {
  if (fade_from_ && panel::progress(now, fade_start_, panel::kFadeMs) < 1.0f) return true;
  if (overlay_drawn_) {
    float r = overlay_reveal(now);
    if (std::fabs(r - overlay_to_) > 0.01f) return true;
    if (overlay_to_ == 0.0f && r <= 0.01f) overlay_drawn_.reset();
  }
  if (details_drawn_) {
    float r = details_reveal(now);
    if (std::fabs(r - details_to_) > 0.01f) return true;
    if (details_to_ == 0.0f && r <= 0.01f) details_drawn_.reset();
  }
  if (press_key_ && panel::progress(now, press_start_, panel::kPressMs) < 1.0f) return true;
  return false;
}

std::optional<Rect> PanelView::assistant_box() const {
  if (picture_.night_face) return night_box();
  const model::FrameTemplate* t = picture_.frame_template;
  if (t == nullptr || picture_.overview || picture_.overlay_key || picture_.details_key) return std::nullopt;
  const model::PageSpec* page = t->page(picture_.page_id);
  if (page == nullptr) return std::nullopt;
  for (const model::WidgetSpec& w : page->widgets) {
    if (panel::opens_assistant(w.kind)) return tile_box(w);
  }
  return std::nullopt;
}

Rect PanelView::night_box() const {
  // The assistant keeps its home-page tile: eyes to the corner, big clock. Nothing else of the page.
  if (const model::FrameTemplate* t = picture_.frame_template) {
    if (const model::PageSpec* home = t->page(t->idle.home_page)) {
      for (const model::WidgetSpec& w : home->widgets) {
        if (panel::opens_assistant(w.kind)) return tile_box(w);
      }
    }
  }
  // A template with no assistant tile on its home page: as wide as the grid and as tall as the habitat
  // is, in the middle.
  Rect grid = profile_->rect(0, 0, profile_->grid.cols, profile_->grid.rows);
  float height = grid.height();
  if (assistant_ != nullptr) {
    const motion::HabitatSpec& habitat = assistant_->rig().doc().habitat;
    if (habitat.ref_w > 0.0f) height = std::min(height, grid.width() * habitat.ref_h / habitat.ref_w);
  }
  float middle = static_cast<float>(profile_->height) / 2.0f;
  return {grid.left, middle - height / 2.0f, grid.right, middle + height / 2.0f};
}

float PanelView::heat_at(const Rect& slider, float y) const {
  float span = std::max(slider.bottom - slider.top, 1.0f);
  return static_cast<float>(text::climate::from_fraction(std::clamp((slider.bottom - y) / span, 0.0f, 1.0f)));
}

// ---- touch ----

std::vector<Intent> PanelView::down(float x, float y, std::int64_t now) {
  std::vector<Intent> out;
  out.push_back(Intent(Intent::Kind::Touch));
  down_x_ = x;
  down_y_ = y;
  tap_key_.reset();
  tap_action_ = {};
  tap_intent_.reset();
  slider_entity_.reset();
  heat_drag_ = false;
  rail_background_ = false;
  skip_click_ = false;
  if (takeover_) {
    tap_key_ = "takeover";
    return out;
  }
  const model::FrameTemplate* t = picture_.frame_template;
  if (t == nullptr) {
    rail_background_ = profile_->rail.position != model::RailPosition::None && panel::contains(profile_->rail_box(), x, y);
    return out;
  }
  if (overlay_drawn_ && overlay_to_ > 0.0f) {
    on_overlay_down(x, y, out);
    return out;
  }
  if (details_drawn_ && details_to_ > 0.0f) {
    Rect panel = sheets_.details;
    if (panel::contains(sheets_.close(panel), x, y)) tap_key_ = "details-close";
    else if (!panel::contains(panel, x, y)) tap_key_ = "details-dismiss";
    return out;
  }
  for (const panel::RailSlot& slot : panel::rail(*t, *profile_)) {
    if (panel::contains(slot.box, x, y)) {
      tap_key_ = slot.overview ? std::string("__rail_overview") : "rail/" + slot.page;
      press_toward(tap_key_, kPressDim, now);
      return out;
    }
  }
  if (profile_->rail.position != model::RailPosition::None && panel::contains(profile_->rail_box(), x, y)) {
    rail_background_ = true;
    return out;
  }
  if (picture_.overview) {
    for (const panel::OverviewCard& card : panel::overview_cards(t->pages, *profile_)) {
      if (panel::contains(card.outer, x, y)) {
        tap_key_ = "overview/" + card.page->id;
        press_toward(tap_key_, kPressDim, now);
        break;
      }
    }
    if (!tap_key_.has_value() && panel::contains(settings_button_rect(), x, y)) {
      tap_key_ = "__settings";
      press_toward(tap_key_, kPressDim, now);
    }
    return out;
  }
  const model::PageSpec* page = t->page(picture_.page_id);
  if (page == nullptr) return out;
  for (auto it = page->widgets.rbegin(); it != page->widgets.rend(); ++it) {
    const model::WidgetSpec& w = *it;
    Rect box = tile_box(w);
    if (!panel::contains(box, x, y)) continue;
    std::string key = model::widget_key(page->id, w.id);
    if (panel::opens_assistant(w.kind)) {
      tap_key_ = key;
      return out;
    }
    if (w.kind == "climate") {
      if (w.entity.single() != nullptr) {
        tap_key_ = key;
        Intent heat{Intent::Kind::OpenHeat};
        heat.entity = *w.entity.single();
        tap_intent_ = heat;
        press_toward(key, kPressDim, now);
      }
      return out;
    }
    if (w.kind == "scene" || w.kind == "scene_bar") {
      int index = 0;
      if (w.kind == "scene_bar") {
        auto pills = panel::preset_boxes(box, static_cast<int>(w.entity.ids.size()));
        index = -1;
        for (std::size_t i = 0; i < pills.size(); ++i) {
          if (panel::contains(pills[i], x, y)) index = static_cast<int>(i);
        }
      }
      std::optional<std::string> target = index >= 0 ? panel::scene_target(w, index) : std::nullopt;
      if (target) {
        tap_key_ = key;
        Intent scene{Intent::Kind::Scene};
        scene.entity = *target;
        tap_intent_ = scene;
        press_toward(key, kPressDim, now);
      }
      return out;
    }
    if (w.kind == "cover" || w.kind == "cover_group") {
      std::vector<client::CoverOp> buttons = panel::cover_buttons(w);
      int button = -1;
      if (!buttons.empty()) {
        auto pills = panel::preset_boxes(box, static_cast<int>(buttons.size()));
        for (std::size_t i = 0; i < pills.size(); ++i) {
          if (panel::contains(pills[i], x, y)) button = static_cast<int>(i);
        }
      }
      std::optional<panel::CoverAction> action =
          buttons.empty() || button >= 0 ? panel::cover_action(w, picture_.feed.covers, button) : std::nullopt;
      if (action) {
        tap_key_ = key;
        Intent cover{Intent::Kind::Cover};
        cover.op = action->op;
        cover.entities = action->entity_ids;
        tap_intent_ = cover;
        press_toward(key, kPressDim, now);
      }
      return out;
    }
    std::optional<std::string> climate_id = w.option_text("climate");
    if (w.kind == "weather" && climate_id && w.h >= 2 && panel::contains(panel::climate_band(box), x, y)) {
      tap_key_ = "heat-open/" + *climate_id;
      return out;
    }
    if (w.kind == "calendar" && (w.option_text("mode") == std::string("week") || w.w >= 6)) {
      std::vector<calendar::CalChip> chips{{calendar::kAll, "Alle", "", page->title}};
      for (const auto& c : calendar::chips(*page, t->calendars)) chips.push_back(c);
      auto pills = panel::week_pills(box, static_cast<int>(chips.size()));
      for (std::size_t i = 0; i < pills.size(); ++i) {
        if (panel::contains(pills[i], x, y)) {
          tap_key_ = "filter/" + page->id + "/" + chips[i].id;
          return out;
        }
      }
    }
    auto face = picture_.faces.find(key);
    bool dimmer = face != picture_.faces.end() && face->second.dimmer;
    bool unavailable = face != picture_.faces.end() && face->second.unavailable;
    panel::TileAction action = panel::tile_action(w, box, dimmer, unavailable, x, y);
    if (action.kind != panel::TileAction::Kind::None) {
      tap_key_ = key;
      tap_action_ = action;
      press_toward(key, kPressDim, now);
      return out;
    }
    // A tile with no tap, a sensor, still takes the long press that opens its details.
    if (w.kind == "sensor" || w.kind == "binary_sensor") {
      tap_key_ = key;
      return out;
    }
  }
  return out;
}

void PanelView::on_overlay_down(float x, float y, std::vector<Intent>& out) {
  const std::string& key = *overlay_drawn_;
  if (starts_with(key, "heat/")) {
    on_heat_down(key.substr(5), x, y, out);
    return;
  }
  const model::WidgetSpec* w = picture_.frame_template->widget(key);
  if (w == nullptr) return;
  Rect panel = sheets_.overlay;
  if (panel::contains(sheets_.close(panel), x, y)) {
    tap_key_ = "overlay-close";
    return;
  }
  if (!panel::contains(panel, x, y)) {
    tap_key_ = "overlay-dismiss";
    return;
  }
  Rect slider = sheets_.slider();
  if (panel::contains(slider, x, y)) {
    if (w->entity.single() == nullptr) return;
    slider_entity_ = *w->entity.single();
    Intent start{Intent::Kind::DragStart};
    start.entity = *slider_entity_;
    out.push_back(start);
    Intent value{Intent::Kind::Brightness};
    value.entity = *slider_entity_;
    value.value = panel::brightness_at(slider.top, slider.bottom, y);
    out.push_back(value);
    return;
  }
  std::vector<int> presets = panel::overlay_presets(*w);
  auto boxes = sheets_.preset_boxes(static_cast<int>(presets.size()));
  for (std::size_t i = 0; i < boxes.size(); ++i) {
    if (panel::contains(boxes[i], x, y)) {
      tap_key_ = "overlay-preset";
      Intent preset{Intent::Kind::Preset};
      preset.widget = w;
      preset.value = presets[i];
      tap_intent_ = preset;
    }
  }
}

void PanelView::on_heat_down(const std::string& entity, float x, float y, std::vector<Intent>& out) {
  Rect panel = sheets_.overlay;
  if (panel::contains(sheets_.close(panel), x, y)) {
    tap_key_ = "overlay-close";
    return;
  }
  if (!panel::contains(panel, x, y)) {
    tap_key_ = "overlay-dismiss";
    return;
  }
  const auto& presets = text::climate::presets();
  const auto& modes = text::climate::modes();
  Rect slider = sheets_.heat_slider(static_cast<int>(presets.size()));
  if (panel::contains(slider, x, y)) {
    slider_entity_ = entity;
    heat_drag_ = true;
    Intent start{Intent::Kind::HeatDragStart};
    start.entity = entity;
    out.push_back(start);
    Intent value{Intent::Kind::HeatTarget};
    value.entity = entity;
    value.value = static_cast<int>(heat_at(slider, y));
    out.push_back(value);
    return;
  }
  auto preset_boxes = sheets_.heat_presets(static_cast<int>(presets.size()));
  for (std::size_t i = 0; i < preset_boxes.size(); ++i) {
    if (panel::contains(preset_boxes[i], x, y)) {
      tap_key_ = "heat-preset";
      Intent target{Intent::Kind::HeatTarget};
      target.entity = entity;
      target.value = presets[i].second;
      target.release = true;
      tap_intent_ = target;
      return;
    }
  }
  auto mode_boxes = sheets_.heat_modes(static_cast<int>(modes.size()));
  for (std::size_t i = 0; i < mode_boxes.size(); ++i) {
    if (panel::contains(mode_boxes[i], x, y)) {
      tap_key_ = "heat-mode";
      Intent mode{Intent::Kind::HeatMode};
      mode.entity = entity;
      mode.key = modes[i].second;
      tap_intent_ = mode;
      return;
    }
  }
}

std::vector<Intent> PanelView::move(float x, float y, std::int64_t now) {
  std::vector<Intent> out;
  if (slider_entity_ && heat_drag_) {
    Intent v{Intent::Kind::HeatTarget};
    v.entity = *slider_entity_;
    v.value = static_cast<int>(heat_at(sheets_.heat_slider(static_cast<int>(text::climate::presets().size())), y));
    out.push_back(v);
    return out;
  }
  if (slider_entity_) {
    Rect slider = sheets_.slider();
    Intent v{Intent::Kind::Brightness};
    v.entity = *slider_entity_;
    v.value = panel::brightness_at(slider.top, slider.bottom, y);
    out.push_back(v);
    return out;
  }
  if (tap_key_ && (std::fabs(x - down_x_) > kSlop || std::fabs(y - down_y_) > kSlop)) {
    tap_key_.reset();
    tap_action_ = {};
    tap_intent_.reset();
    release_press(now);
  }
  return out;
}

std::vector<Intent> PanelView::up(float x, float y, bool cancel, std::int64_t now) {
  std::vector<Intent> out;
  if (slider_entity_ && heat_drag_) {
    Intent v{Intent::Kind::HeatTarget};
    v.entity = *slider_entity_;
    v.value = static_cast<int>(heat_at(sheets_.heat_slider(static_cast<int>(text::climate::presets().size())), y));
    v.release = true;
    out.push_back(v);
    slider_entity_.reset();
    heat_drag_ = false;
  } else if (slider_entity_) {
    Rect slider = sheets_.slider();
    Intent v{Intent::Kind::Brightness};
    v.entity = *slider_entity_;
    v.value = panel::brightness_at(slider.top, slider.bottom, y);
    v.release = true;
    out.push_back(v);
    slider_entity_.reset();
  } else if (!cancel && !skip_click_) {
    dispatch_tap(x, y, out);
  }
  tap_key_.reset();
  tap_action_ = {};
  tap_intent_.reset();
  rail_background_ = false;
  skip_click_ = false;
  release_press(now);
  return out;
}

std::vector<Intent> PanelView::long_press(std::int64_t now) {
  std::vector<Intent> out;
  // LVGL reports a long press after a while held down even when the finger moves, so a slow drag of a
  // slider gets one: the drag goes on.
  if (slider_entity_) return out;
  skip_click_ = true;
  std::optional<std::string> key = tap_key_;
  tap_key_.reset();
  release_press(now);
  const model::FrameTemplate* t = picture_.frame_template;
  if (key && t != nullptr && !picture_.overlay_key && !picture_.details_key && !picture_.overview) {
    const model::WidgetSpec* w = t->widget(*key);
    if (w != nullptr && panel::opens_assistant(w->kind)) {
      out.push_back(Intent(Intent::Kind::AssistantLongPress));
      return out;
    }
    if (w != nullptr && panel::opens_details(w->kind)) {
      Intent details{Intent::Kind::OpenDetails};
      details.key = *key;
      out.push_back(details);
      return out;
    }
  }
  if (rail_background_) out.push_back(Intent(Intent::Kind::RailLongPress));
  return out;
}

void PanelView::dispatch_tap(float x, float y, std::vector<Intent>& out) {
  if (!tap_key_) return;
  const std::string key = *tap_key_;
  if (key == "takeover") {
    if (takeover_) {
      Intent ack{Intent::Kind::Ack};
      ack.entity = takeover_->id;
      out.push_back(ack);
    }
    return;
  }
  const model::FrameTemplate* t = picture_.frame_template;
  if (t == nullptr) return;
  if (key == "overlay-close" || key == "overlay-dismiss") {
    out.push_back(Intent(Intent::Kind::CloseOverlay));
    return;
  }
  if (key == "details-close" || key == "details-dismiss") {
    out.push_back(Intent(Intent::Kind::CloseDetails));
    return;
  }
  if (key == "overlay-preset" || key == "heat-preset" || key == "heat-mode") {
    if (tap_intent_) out.push_back(*tap_intent_);
    return;
  }
  if (key == "__rail_overview") {
    out.push_back(Intent(Intent::Kind::Overview));
    return;
  }
  if (key == "__settings") {
    out.push_back(Intent(Intent::Kind::RailLongPress));  // opens the settings overlay
    return;
  }
  if (starts_with(key, "heat-open/")) {
    Intent heat{Intent::Kind::OpenHeat};
    heat.entity = key.substr(10);
    out.push_back(heat);
    return;
  }
  if (starts_with(key, "filter/")) {
    std::string rest = key.substr(7);
    std::size_t slash = rest.find('/');
    if (slash != std::string::npos) {
      Intent filter{Intent::Kind::WeekFilter};
      filter.key = rest.substr(0, slash);
      filter.entity = rest.substr(slash + 1);
      out.push_back(filter);
    }
    return;
  }
  if (starts_with(key, "rail/") || starts_with(key, "overview/")) {
    Intent page{Intent::Kind::Page};
    page.key = key.substr(key.find('/') + 1);
    out.push_back(page);
    return;
  }
  const model::WidgetSpec* w = t->widget(key);
  if (w == nullptr || !panel::contains(tile_box(*w), x, y)) return;
  if (panel::opens_assistant(w->kind)) {
    Intent tap{Intent::Kind::AssistantTap};
    tap.key = w->id;
    out.push_back(tap);
    return;
  }
  if (tap_intent_) {
    out.push_back(*tap_intent_);
    return;
  }
  switch (tap_action_.kind) {
    case panel::TileAction::Kind::Toggle: {
      Intent toggle{Intent::Kind::Toggle};
      toggle.widget = w;
      out.push_back(toggle);
      break;
    }
    case panel::TileAction::Kind::Adjust: {
      Intent open{Intent::Kind::OpenOverlay};
      open.key = key;
      out.push_back(open);
      break;
    }
    case panel::TileAction::Kind::Preset: {
      Intent preset{Intent::Kind::Preset};
      preset.widget = w;
      preset.value = tap_action_.percent;
      out.push_back(preset);
      break;
    }
    case panel::TileAction::Kind::None:
      break;
  }
}

}  // namespace fz::ui
