// Drawing of the panel: the FramePainter.kt and FeedPainter.kt half of PanelView. Offsets inside a
// tile are Android's px relative to the tile box; screen positions come from the profile.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "fz/text.h"
#include "fz/ui/panel_view.h"

namespace fz::ui {

namespace {

using theme::Face;
using namespace fz::text;

TextStyle style(Face face, float size, Align align, float tracking, Color color, float alpha) {
  return TextStyle{face, size, align, tracking, color, alpha};
}

const icons::IconSet& icon_set() { return icons::IconSet::builtin(); }

std::string degrees_or_dash(const std::optional<int>& tenths) {
  return tenths ? climate::degrees(*tenths) + "\xC2\xB0" : std::string(labels::kUnavailable);
}

std::string two_digits(int v) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%02d", v);
  return buf;
}

std::string preset_label(int percent) {
  return percent <= 0 ? std::string(labels::kOff) : std::to_string(percent) + " %";
}

bool preset_active(const client::ControlFace* face, int percent) {
  if (face == nullptr || face->unavailable) return false;
  if (percent <= 0) return !face->on;
  return face->on && client::TileBoard::percent(face->brightness) == percent;
}

}  // namespace

// ---- the whole panel ----

void PanelView::draw(Painter& p, std::int64_t now, std::int64_t wall) {
  if (picture_.night_face) {
    // Asleep at night: black, only the assistant's tile (eyes to the corner, big clock). No rail,
    // no page. After sleep_close the pose freezes: no breath, no z.
    p.fill({0, 0, static_cast<float>(profile_->width), static_cast<float>(profile_->height)}, theme_.night.bg, 1.0f);
    model::WidgetSpec spec;
    spec.kind = "assistant";
    draw_assistant(p, spec, night_box(), now, wall, 1.0f, true);
    if (takeover_) draw_takeover(p);
    return;
  }
  p.fill({0, 0, static_cast<float>(profile_->width), static_cast<float>(profile_->height)}, theme_.day.bg, 1.0f);
  draw_rail(p);
  float fade = fade_from_ ? panel::progress(now, fade_start_, panel::kFadeMs) : 1.0f;
  if (fade < 1.0f && fade_from_) draw_body(p, *fade_from_, 1.0f - fade, now, wall);
  draw_body(p, picture_, fade_from_ ? fade : 1.0f, now, wall);
  if (fade >= 1.0f) fade_from_.reset();
  const model::FrameTemplate* t = picture_.frame_template;
  if (overlay_drawn_ && t != nullptr) {
    float reveal = overlay_reveal(now);
    if (overlay_drawn_->rfind("heat/", 0) == 0) draw_heat(p, overlay_drawn_->substr(5), reveal);
    else draw_overlay(p, *overlay_drawn_, reveal);
  }
  if (details_drawn_ && t != nullptr) draw_details(p, *details_drawn_, details_reveal(now));
  if (takeover_) draw_takeover(p);
}

void PanelView::draw_rail(Painter& p) {
  const model::Profile& pr = *profile_;
  if (pr.rail.position == model::RailPosition::None || pr.rail.size <= 0) return;
  Rect band = pr.rail_box();
  bool across = pr.rail_across();
  p.fill(band, theme_.day.rail, 1.0f);
  Color dot = link_ == client::Link::Connected    ? theme_.day.accent
              : link_ == client::Link::Connecting ? theme_.day.muted
                                                  : theme_.day.critical;
  // The link dot sits at the start of the rail, 12 px in: top centre of a left rail, left middle of
  // a top or bottom rail.
  if (across) p.circle(12.0f, (band.top + band.bottom) / 2.0f, 4.0f, dot, 1.0f);
  else p.circle(band.width() / 2.0f, 12.0f, 4.0f, dot, 1.0f);
  const model::FrameTemplate* t = picture_.frame_template;
  if (t == nullptr) return;
  float item = static_cast<float>(pr.rail.item);
  const float icon = 28.0f;
  for (const panel::RailSlot& slot : panel::rail(*t, pr)) {
    if (!p.visible(slot.box, 8.0f)) continue;
    bool active = slot.overview ? picture_.overview : !picture_.overview && slot.page == picture_.page_id;
    Color fg = active ? theme_.day.text : theme_.day.muted;
    if (active) {
      p.round(slot.box, static_cast<float>(theme_.shape.radius), theme_.day.surface2, 1.0f);
      // The accent mark sits on the rail's screen edge: the left edge of a left rail, the top edge
      // of a top rail, the bottom edge of a bottom rail.
      if (across) {
        float mark_left = slot.box.left + (item - 48.0f) / 2.0f;
        float edge = pr.rail.position == model::RailPosition::Top ? band.top : band.bottom - 4.0f;
        p.round({mark_left, edge, mark_left + 48, edge + 4}, 2, theme_.day.accent, 1.0f);
      } else {
        float mark_top = slot.box.top + (item - 48.0f) / 2.0f;
        p.round({0, mark_top, 4, mark_top + 48}, 2, theme_.day.accent, 1.0f);
      }
    }
    p.icon(icon_set().get(slot.icon), slot.box.left + (slot.box.width() - icon) / 2.0f, slot.box.top + item / 5.0f, icon,
           fg, 1.0f);
    TextStyle st = style(Face::Bold, type_->rail_label, Align::Center, type_->track_rail, fg, 1.0f);
    std::string label = p.fit(upper_de(slot.label), slot.box.width() - 8.0f, st);
    p.text(label, slot.box.left + slot.box.width() / 2.0f, slot.box.top + item * 0.8f, st);
  }
}

void PanelView::draw_body(Painter& p, const Picture& shot, float alpha, std::int64_t now, std::int64_t wall) {
  const model::FrameTemplate* t = shot.frame_template;
  if (t == nullptr) {
    if (alpha > 0.9f) draw_empty(p);
    return;
  }
  p.push_alpha(alpha);
  bool live = &shot == &picture_;
  if (shot.overview) {
    draw_overview(p, shot, now, wall);
  } else if (const model::PageSpec* page = t->page(shot.page_id)) {
    draw_page(p, *page, shot, live ? press_key_ : std::nullopt, press_alpha(now), now, wall, !live);
  } else {
    draw_empty(p);
  }
  p.pop_alpha();
}

void PanelView::draw_empty(Painter& p) {
  const model::Profile& pr = *profile_;
  float centre = static_cast<float>(pr.cell_x(0)) + static_cast<float>(pr.span(pr.grid.cols)) / 2.0f;
  Rect content = pr.content();
  p.text(labels::kEmpty, centre, (content.top + content.bottom) / 2.0f,
         style(Face::Regular, type_->body, Align::Center, 0, theme_.day.muted, 1.0f));
}

void PanelView::draw_page(Painter& p, const model::PageSpec& page, const Picture& shot,
                          const std::optional<std::string>& pressed, float press_alpha, std::int64_t now,
                          std::int64_t wall, bool miniature) {
  const Feed& feed = shot.feed;
  bool live_eyes = !miniature && !shot.overview && !shot.overlay_key && !shot.details_key;
  for (const model::WidgetSpec& w : page.widgets) {
    std::string key = model::widget_key(page.id, w.id);
    float alpha = pressed && key == *pressed ? press_alpha : 1.0f;
    Rect box = tile_box(w);
    if (!p.visible(box, 16.0f)) continue;  // not in the slice LVGL is drawing now
    const std::string& k = w.kind;
    if (k == "light" || k == "switch" || k == "room") {
      auto face = shot.faces.find(key);
      draw_control(p, w, box, face == shot.faces.end() ? nullptr : &face->second, alpha);
    } else if (k == "clock") {
      draw_clock(p, w, box, wall, alpha);
    } else if (k == "title") {
      draw_title(p, w, box, alpha);
    } else if (k == "weather") {
      draw_weather(p, w, box, feed, wall, alpha);
    } else if (k == "calendar") {
      draw_calendar(p, page, w, box, feed, wall, alpha);
    } else if (k == "climate") {
      draw_climate_tile(p, w, box, feed, alpha);
    } else if (panel::opens_assistant(k)) {
      draw_assistant(p, w, box, now, wall, alpha, live_eyes);
    } else if (k == "scene") {
      bool flash = w.entity.single() != nullptr && feed.flashing.count(*w.entity.single()) > 0;
      draw_scene(p, w, box, flash, alpha);
    } else if (k == "scene_bar") {
      draw_scene_bar(p, w, box, feed, alpha);
    } else if (k == "sensor" || k == "binary_sensor") {
      const client::SensorFace* face = w.entity.single() != nullptr ? feed.sensor(*w.entity.single()) : nullptr;
      draw_sensor(p, w, box, face, alpha);
    } else if (k == "cover" || k == "cover_group") {
      std::vector<const client::CoverFace*> members;
      for (const std::string& id : w.entity.ids) {
        auto it = feed.covers.find(id);
        members.push_back(it == feed.covers.end() ? nullptr : &it->second);
      }
      draw_cover(p, w, box, client::CoverBoard::aggregate(members), alpha);
    } else {
      draw_placeholder(p, w, box, alpha);
    }
  }
}

void PanelView::draw_overview(Painter& p, const Picture& shot, std::int64_t now, std::int64_t wall) {
  const model::FrameTemplate& t = *shot.frame_template;
  const model::Profile& pr = *profile_;
  float content_x = static_cast<float>(pr.cell_x(0));
  float content_r = content_x + static_cast<float>(pr.span(pr.grid.cols));
  float top = pr.content().top + static_cast<float>(pr.margin.y);
  p.text(labels::kOverview, content_x, top + 48.0f, style(Face::Display, type_->title, Align::Left, 0, theme_.day.text, 1));
  int hidden = static_cast<int>(std::count_if(t.pages.begin(), t.pages.end(), [](const auto& pg) { return pg.hidden; }));
  p.text(labels::overview_caption(static_cast<int>(t.pages.size()), hidden), content_r, top + 44.0f,
         style(Face::Regular, type_->body, Align::Right, 0, theme_.day.muted, 1));
  float radius = static_cast<float>(theme_.shape.radius), radius_sm = static_cast<float>(theme_.shape.radius_sm);
  for (const panel::OverviewCard& card : panel::overview_cards(t.pages, pr)) {
    if (!p.visible(card.outer, 8.0f)) continue;
    std::string key = "overview/" + card.page->id;
    float pressed = press_key_ && *press_key_ == key ? press_alpha(now) : 1.0f;
    p.push_alpha(pressed * (card.page->hidden ? 0.55f : 1.0f));
    p.round(card.outer, radius, theme_.day.surface, 1);
    p.round(card.preview, radius_sm, theme_.day.bg, 1);
    float scale = std::min(card.preview.width() / static_cast<float>(pr.span(pr.grid.cols)),
                           card.preview.height() / static_cast<float>(pr.span(pr.grid.rows)));
    p.push_clip(card.preview);
    p.push_transform(card.preview.left - scale * content_x, card.preview.top - scale * static_cast<float>(pr.cell_y(0)),
                     scale);
    draw_page(p, *card.page, shot, std::nullopt, 1, now, wall, true);
    p.pop_transform();
    p.pop_clip();
    if (card.page->hidden) p.dashed_round(card.preview, radius_sm, 2, 8, 6, theme_.day.muted, 1);
    float name_top = card.preview.bottom + 8.0f;
    TextStyle name = style(Face::Semi, type_->overview_name, Align::Left, 0, theme_.day.text, 1);
    // A hidden page's chip sits at the right of its name. A narrow card has no room for both: the
    // name gets the width, and the dashed preview and the faded card say "hidden".
    bool chip = card.page->hidden && card.outer.width() >= 200.0f;
    float name_max = card.page->hidden && !chip ? card.outer.width() - 24.0f : card.outer.width() * 0.62f;
    p.text(p.fit(card.page->title, name_max, name), card.outer.left + 12.0f, name_top + 18.0f, name);
    if (chip) draw_chip(p, upper_de(labels::kHidden), card.outer.right - 12.0f, name_top, 1);
    p.pop_alpha();
  }
  // Settings entry below the screen cards (not a view miniature).
  const Rect btn = settings_button_rect();
  float pressed = press_key_ && *press_key_ == "__settings" ? press_alpha(now) : 1.0f;
  p.push_alpha(pressed);
  p.round(btn, radius, theme_.day.surface, 1);
  TextStyle btn_style = style(Face::Semi, type_->body, Align::Center, 0, theme_.day.text, 1);
  p.text("Einstellungen", (btn.left + btn.right) / 2.0f, (btn.top + btn.bottom) / 2.0f + 8.0f, btn_style);
  p.pop_alpha();
}

// ---- sheets ----

void PanelView::draw_close(Painter& p, const Rect& panel) {
  Rect close = sheets_.close(panel);
  p.circle(close.left + 32.0f, close.top + 32.0f, 32.0f, theme_.day.surface2, 1);
  p.icon(icon_set().get("x"), close.left + 16.0f, close.top + 16.0f, 32.0f, theme_.day.text, 1);
}

void PanelView::draw_overlay(Painter& p, const std::string& key, float reveal) {
  if (reveal <= 0.01f) return;
  const model::PageSpec* page = nullptr;
  const model::WidgetSpec* w = picture_.frame_template->widget(key, &page);
  if (w == nullptr) return;
  auto face_it = picture_.faces.find(key);
  const client::ControlFace* face = face_it == picture_.faces.end() ? nullptr : &face_it->second;
  const model::Profile& pr = *profile_;
  p.fill({0, 0, static_cast<float>(pr.width), static_cast<float>(pr.height)}, theme_.backdrop,
         static_cast<float>(theme_.backdrop_alpha) / 255.0f * reveal);
  p.push_transform(0, panel::kSlidePx * (1.0f - reveal), 1);
  Rect panel = sheets_.overlay;
  float pad = static_cast<float>(theme_.shape.overlay_pad);
  p.round(panel, static_cast<float>(theme_.shape.radius), theme_.day.surface, 1);
  draw_close(p, panel);
  Rect close = sheets_.close(panel);
  const char* kind_word = w->kind == "switch" ? labels::kSwitch : labels::kLight;
  p.text(upper_de(page->title + " \xC2\xB7 " + kind_word), panel.left + pad, panel.top + 48.0f,
         style(Face::Bold, type_->label, Align::Left, type_->track_label, theme_.day.muted, 1));
  TextStyle title = style(Face::Display, type_->title, Align::Left, 0, theme_.day.text, 1);
  p.text(p.fit(w->option_text("label").value_or(w->label()), close.left - panel.left - 48.0f, title), panel.left + pad,
         panel.top + 96.0f, title);
  Rect slider = sheets_.slider();
  float fraction = std::clamp(static_cast<float>(face != nullptr ? face->brightness : 0) /
                                  static_cast<float>(client::kFullBrightness),
                              0.0f, 1.0f);
  float radius = static_cast<float>(theme_.shape.radius);
  p.round(slider, radius, theme_.day.surface2, 1);
  float fill_top = slider.bottom - slider.height() * fraction;
  p.push_clip({slider.left, fill_top, slider.right, slider.bottom});
  p.round(slider, radius, theme_.day.accent, 1);
  p.pop_clip();
  float knob = std::clamp(fill_top, slider.top + 12.0f, slider.bottom - 12.0f);
  p.round({slider.left + 40.0f, knob - 4.0f, slider.right - 40.0f, knob + 4.0f}, 4, theme_.day.ink, 1);
  float column = slider.right + 40.0f;
  p.text(upper_de(labels::kBrightness), column, slider.top + 18.0f,
         style(Face::Bold, type_->label, Align::Left, type_->track_label, theme_.day.muted, 1));
  bool unavailable = face != nullptr && face->unavailable;
  std::string number = unavailable ? std::string(labels::kUnavailable)
                                   : std::to_string(client::TileBoard::percent(face != nullptr ? face->brightness : 0));
  TextStyle big = style(Face::Semi, type_->value_xl, Align::Left, type_->track_value, theme_.day.text, 1);
  p.text(number, column, slider.top + 140.0f, big);
  if (!unavailable) {
    p.text("%", column + p.measure(number, big) + 8.0f, slider.top + 140.0f,
           style(Face::Semi, type_->unit_xl, Align::Left, 0, theme_.day.muted, 1));
  }
  std::vector<int> presets = panel::overlay_presets(*w);
  auto boxes = sheets_.preset_boxes(static_cast<int>(presets.size()));
  if (!boxes.empty()) {
    p.text(upper_de(labels::kPresets), column, boxes.front().top - 16.0f,
           style(Face::Bold, type_->label, Align::Left, type_->track_label, theme_.day.muted, 1));
  }
  for (std::size_t i = 0; i < boxes.size(); ++i) {
    draw_pill(p, boxes[i], preset_label(presets[i]), preset_active(face, presets[i]), false, 1, true);
  }
  p.pop_transform();
}

void PanelView::draw_details(Painter& p, const std::string& key, float reveal) {
  if (reveal <= 0.01f) return;
  const model::PageSpec* page = nullptr;
  const model::WidgetSpec* w = picture_.frame_template->widget(key, &page);
  if (w == nullptr) return;
  auto face_it = picture_.faces.find(key);
  const client::ControlFace* face = face_it == picture_.faces.end() ? nullptr : &face_it->second;
  const model::Profile& pr = *profile_;
  p.fill({0, 0, static_cast<float>(pr.width), static_cast<float>(pr.height)}, theme_.backdrop,
         static_cast<float>(theme_.backdrop_alpha) / 255.0f * reveal);
  p.push_transform(0, panel::kSlidePx * (1.0f - reveal), 1);
  Rect panel = sheets_.details;
  p.round(panel, static_cast<float>(theme_.shape.radius), theme_.day.surface, 1);
  draw_close(p, panel);
  p.text(upper_de(page->title), panel.left + 32.0f, panel.top + 48.0f,
         style(Face::Bold, type_->label, Align::Left, type_->track_label, theme_.day.muted, 1));
  const client::SensorFace* reported =
      (w->kind == "sensor" || w->kind == "binary_sensor") && w->entity.single() != nullptr ? picture_.feed.sensor(*w->entity.single()) : nullptr;
  p.text(w->option_text("label").value_or(reported != nullptr && !reported->name.empty() ? reported->name : w->label()),
         panel.left + 32.0f, panel.top + 100.0f, style(Face::Display, type_->title, Align::Left, 0, theme_.day.text, 1));
  std::vector<std::string> lines;
  lines.push_back(std::string(labels::kKind) + ": " + w->kind);
  if (!w->entity.ids.empty()) {
    std::string joined;
    for (const std::string& id : w->entity.ids) joined += (joined.empty() ? "" : ", ") + id;
    lines.push_back(std::string(labels::kEntity) + ": " + joined);
  }
  if (face != nullptr) {
    const char* state = face->unavailable ? labels::kUnavailable : face->on ? labels::kOn : labels::kOff;
    lines.push_back(std::string(labels::kState) + ": " + state);
    if (face->dimmer) {
      lines.push_back(std::string(labels::kBrightness) + ": " + std::to_string(client::TileBoard::percent(face->brightness)) +
                      " %");
    }
  }
  if (w->kind == "sensor" || w->kind == "binary_sensor") {
    client::SensorReading reading = client::sensor::reading(reported, w->option_text("unit"), w->option_int("decimals"));
    for (const std::string& line : client::sensor::detail_lines(reported, reading)) lines.push_back(line);
  }
  if (w->kind == "climate") {
    const client::ClimateFace* c = nullptr;
    if (w->entity.single() != nullptr) {
      auto it = picture_.feed.climates.find(*w->entity.single());
      if (it != picture_.feed.climates.end()) c = &it->second;
    }
    std::string dash = labels::kUnavailable;
    lines.push_back(std::string(labels::kMode) + ": " + (c != nullptr ? climate::mode_label(c->mode) : dash));
    lines.push_back(std::string(labels::kTarget) + ": " +
                    (c != nullptr && c->target ? climate::fixed(*c->target) + "\xC2\xB0" : dash));
    lines.push_back(std::string(labels::kCurrent) + ": " + (c != nullptr ? degrees_or_dash(c->current) : dash));
  }
  float y = panel.top + 160.0f;
  TextStyle st = style(Face::Semi, type_->name, Align::Left, 0, theme_.day.text, 1);
  for (const std::string& line : lines) {
    p.text(p.fit(line, panel.width() - 64.0f, st), panel.left + 32.0f, y, st);
    y += 40.0f;
  }
  p.pop_transform();
}

void PanelView::draw_heat(Painter& p, const std::string& entity, float reveal) {
  if (reveal <= 0.01f) return;
  const client::ClimateFace* face = nullptr;
  auto it = picture_.feed.climates.find(entity);
  if (it != picture_.feed.climates.end()) face = &it->second;
  const model::Profile& pr = *profile_;
  p.fill({0, 0, static_cast<float>(pr.width), static_cast<float>(pr.height)}, theme_.backdrop,
         static_cast<float>(theme_.backdrop_alpha) / 255.0f * reveal);
  p.push_transform(0, panel::kSlidePx * (1.0f - reveal), 1);
  Rect panel = sheets_.overlay;
  float radius = static_cast<float>(theme_.shape.radius);
  p.round(panel, radius, theme_.day.surface, 1);
  draw_close(p, panel);
  p.text("HEIZUNG", panel.left + 32.0f, panel.top + 48.0f,
         style(Face::Bold, type_->label, Align::Left, type_->track_label, theme_.day.muted, 1));
  TextStyle title = style(Face::Display, 40, Align::Left, 0, theme_.day.text, 1);
  p.text(p.fit(face != nullptr && !face->name.empty() ? face->name : std::string("Zuhause"), 420.0f, title),
         panel.left + 32.0f, panel.top + 96.0f, title);
  int target = face != nullptr && face->target ? *face->target : 200;
  const auto& presets = climate::presets();
  const auto& modes = climate::modes();
  Rect slider = sheets_.heat_slider(static_cast<int>(presets.size()));
  p.round(slider, radius, theme_.day.surface2, 1);
  float fill_top = slider.bottom - slider.height() * climate::fraction(target);
  p.push_clip({slider.left, fill_top, slider.right, slider.bottom});
  p.round(slider, radius, theme_.day.accent, 1);
  p.pop_clip();
  float column = slider.right + 40.0f;
  p.text("SOLL", column, slider.top + 18.0f,
         style(Face::Bold, type_->label, Align::Left, type_->track_label, theme_.day.muted, 1));
  p.text(climate::degrees(target) + "\xC2\xB0", column, slider.top + 120.0f,
         style(Face::Mono, 96, Align::Left, type_->track_value, theme_.day.text, 1));
  std::string current = face != nullptr && face->current ? "Ist " + climate::degrees(*face->current) + "\xC2\xB0"
                                                          : std::string("Ist \xE2\x80\x94");
  p.text(current, column, slider.top + 150.0f, style(Face::Regular, type_->body, Align::Left, 0, theme_.day.muted, 1));
  auto preset_boxes = sheets_.heat_presets(static_cast<int>(presets.size()));
  for (std::size_t i = 0; i < preset_boxes.size(); ++i) {
    bool active = climate::snap(target) == presets[i].second;
    draw_feed_pill(p, preset_boxes[i], climate::preset_label(presets[i].first, presets[i].second), active, std::nullopt,
                   true);
  }
  auto mode_boxes = sheets_.heat_modes(static_cast<int>(modes.size()));
  for (std::size_t i = 0; i < mode_boxes.size(); ++i) {
    draw_feed_pill(p, mode_boxes[i], modes[i].first, face != nullptr && face->mode == modes[i].second, std::nullopt, true);
  }
  p.pop_transform();
}

void PanelView::draw_takeover(Painter& p) {
  const model::Profile& pr = *profile_;
  float w = static_cast<float>(pr.width), h = static_cast<float>(pr.height);
  p.fill({0, 0, w, h}, theme_.day.bg, 224.0f / 255.0f);
  const float pad = 48.0f;
  Rect card{pad, h * 0.22f, w - pad, h * 0.78f};
  p.round(card, 24, theme_.day.critical, 1);
  float left = card.left + pad * 0.6f, y = card.top + pad;
  const proto::MessageShow& m = *takeover_;
  if (m.title && !m.title->empty()) {
    p.text(*m.title, left, y, style(Face::Semi, 28, Align::Left, 0, theme_.day.cream, 1));
    y += 28.0f * 1.4f;
  }
  TextStyle body = style(Face::Regular, 22, Align::Left, 0, theme_.day.cream, 1);
  std::size_t start = 0;
  for (int line = 0; line < 6 && start <= m.text.size(); ++line) {
    std::size_t end = m.text.find('\n', start);
    std::string piece = m.text.substr(start, end == std::string::npos ? std::string::npos : end - start);
    p.text(p.fit(piece, card.width() - pad * 1.2f, body), left, y, body);
    y += 22.0f * 1.3f;
    if (end == std::string::npos) break;
    start = end + 1;
  }
  p.text(upper_de(labels::kTapToClose), left, card.bottom - pad * 0.4f,
         style(Face::Bold, type_->button, Align::Left, type_->track_button, theme_.day.cream, 1));
}

// ---- tiles ----

void PanelView::draw_header(Painter& p, const Rect& box, const model::WidgetSpec& w, const std::string& label,
                            const theme::Ink& ink, Color icon_color, float alpha, const icons::Icon* shape) {
  const float pad = static_cast<float>(theme_.shape.tile_pad), icon = 28.0f;
  TextStyle st = style(Face::Bold, type_->label_size(w.w, w.h), Align::Left, type_->label_tracking(w.w, w.h), ink.sub, alpha);
  std::string fitted = p.tracked(upper_de(label), box.width() - pad * 2.0f - icon - 8.0f, st);
  p.text(fitted, box.left + pad, box.top + pad + type_->label_size(w.w, w.h), st);
  if (shape == nullptr) shape = icon_set().for_kind(w.kind, w.option_text("icon"));
  p.icon(shape, box.right - pad - icon, box.top + pad, icon, icon_color, alpha);
  if (w.placeholder()) draw_chip(p, labels::kTodo, box.right - pad, box.top + 52.0f, alpha);
}

void PanelView::draw_control(Painter& p, const model::WidgetSpec& w, const Rect& box, const client::ControlFace* face,
                             float alpha) {
  bool unavailable = face != nullptr && face->unavailable;
  bool on = face != nullptr && face->on && !unavailable;
  bool dimmer = face != nullptr && face->dimmer;
  theme::Ink ink = on ? theme_.on_light() : theme_.off_tile();
  float fade = alpha * (unavailable ? 0.5f : 1.0f);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, fade);
  draw_header(p, box, w, w.option_text("label").value_or(w.kind), ink, on ? ink.fg : ink.sub, fade);
  bool large = w.w >= 2 && w.h >= 2, medium = w.w >= 2 && w.h == 1;
  bool show_percent = dimmer && on;
  const char* word = unavailable ? labels::kUnavailable : show_percent ? nullptr : on ? labels::kOn : labels::kOff;
  float value_size = large ? type_->value_l : type_->value;
  float baseline = large                ? box.top + 150.0f
                   : medium && dimmer ? box.bottom - pad - 28.0f - (on ? 16.0f : 0.0f)
                                        : box.bottom - pad;
  TextStyle value = style(Face::Semi, value_size, Align::Left, type_->track_value, ink.fg, fade);
  if (word == nullptr) {
    std::string number = std::to_string(client::TileBoard::percent(face != nullptr ? face->brightness : 0));
    p.text(number, box.left + pad, baseline, value);
    p.text("%", box.left + pad + p.measure(number, value) + 2.0f, baseline,
           style(Face::Semi, large ? 28.0f : type_->unit, Align::Left, 0, ink.sub, fade));
  } else {
    p.text(word, box.left + pad, baseline, value);
  }
  if (medium && dimmer) {
    TextStyle hint = style(Face::Regular, type_->body, Align::Left, 0, ink.sub, fade);
    p.text(p.fit(labels::kDimmerHint, box.width() - pad * 2.0f, hint), box.left + pad, box.bottom - pad - (on ? 16.0f : 0.0f),
           hint);
    if (on) {
      draw_bar(p, box.left + pad, box.right - pad, box.bottom - pad,
               static_cast<float>(face->brightness) / static_cast<float>(client::kFullBrightness), ink, fade);
    }
  }
  if (large && dimmer) {
    std::vector<int> presets = panel::large_presets(w);
    auto boxes = panel::preset_boxes(box, static_cast<int>(presets.size()));
    for (std::size_t i = 0; i < boxes.size(); ++i) {
      draw_pill(p, boxes[i], preset_label(presets[i]), preset_active(face, presets[i]), on, fade);
    }
  }
}

void PanelView::draw_clock(Painter& p, const model::WidgetSpec& w, const Rect& box, std::int64_t wall, float alpha) {
  theme::Ink ink = theme_.tint(w.option_text("tint"));
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, alpha);
  ClockFace face = clock_face(wall, zone_);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  if (w.option_bool("show_date", true) && w.h >= 2) {
    p.text(upper_de(face.date), box.left + pad, box.top + pad + type_->label,
           style(Face::Bold, type_->label, Align::Left, type_->track_label, ink.sub, alpha));
  }
  if (w.option_bool("show_week", true) && w.w >= 2 && w.h >= 2) {
    p.text(upper_de(face.week), box.right - pad, box.top + pad + type_->label,
           style(Face::Bold, type_->label, Align::Right, type_->track_label, ink.sub, alpha));
  }
  bool gravitas = w.w >= 2;
  float size = type_->clock_size(w.w, w.h, box.width(), pad);
  std::optional<std::string> subtitle = w.option_text("greeting");
  if (!subtitle) subtitle = w.option_text("subtitle");
  float baseline = subtitle ? box.bottom - pad - 36.0f : box.bottom - pad - 8.0f;
  p.text(face.time, box.left + pad, baseline, style(gravitas ? Face::Display : Face::Semi, size, Align::Left, 0, ink.fg, alpha));
  if (subtitle) {
    TextStyle st = style(Face::Semi, type_->unit, Align::Left, 0, ink.sub, alpha);
    p.text(p.fit(*subtitle, box.width() - pad * 2.0f, st), box.left + pad, box.bottom - pad, st);
  }
}

void PanelView::draw_title(Painter& p, const model::WidgetSpec& w, const Rect& box, float alpha) {
  p.round(box, static_cast<float>(theme_.shape.radius), theme_.day.surface, alpha);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  TextStyle title = style(Face::Display, type_->title, Align::Left, 0, theme_.day.text, alpha);
  p.text(p.fit(w.option_text("text").value_or(w.label()), box.width() - pad * 2.0f, title), box.left + pad,
         box.top + pad + 36.0f, title);
  if (std::optional<std::string> subtitle = w.option_text("subtitle")) {
    TextStyle st = style(Face::Regular, type_->body, Align::Left, 0, theme_.day.muted, alpha);
    p.text(p.fit(*subtitle, box.width() - pad * 2.0f, st), box.left + pad, box.bottom - pad, st);
  }
}

void PanelView::draw_placeholder(Painter& p, const model::WidgetSpec& w, const Rect& box, float alpha) {
  theme::Ink ink = theme_.tint(w.option_text("tint"));
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, alpha);
  draw_header(p, box, w, w.option_text("label").value_or(labels::kind_title(w.kind)), ink, ink.sub, alpha);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  p.text(labels::kUnavailable, box.left + pad, box.bottom - pad,
         style(Face::Semi, type_->value, Align::Left, type_->track_value, ink.fg, alpha));
}

void PanelView::draw_sensor(Painter& p, const model::WidgetSpec& w, const Rect& box, const client::SensorFace* face,
                            float alpha) {
  client::SensorReading reading = client::sensor::reading(face, w.option_text("unit"), w.option_int("decimals"));
  theme::Ink ink = reading.active ? theme_.on_light() : theme_.tint(w.option_text("tint"));
  float fade = alpha * (reading.unavailable ? 0.5f : 1.0f);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, fade);
  std::string label = w.option_text("label").value_or(face != nullptr && !face->name.empty() ? face->name : labels::kind_title(w.kind));
  const icons::Icon* shape = icon_set().get(w.option_text("icon").value_or(client::sensor::icon(face)));
  if (shape == nullptr) shape = icon_set().get("gauge");
  draw_header(p, box, w, label, ink, reading.active ? ink.fg : ink.sub, fade, shape);
  bool large = w.w >= 2 && w.h >= 2;
  float baseline = large ? box.top + 150.0f : box.bottom - pad;
  TextStyle value = style(Face::Semi, large ? type_->value_l : type_->value, Align::Left, type_->track_value, ink.fg, fade);
  TextStyle unit = style(Face::Semi, large ? 28.0f : type_->unit, Align::Left, 0, ink.sub, fade);
  float gap = reading.unit.empty() ? 0.0f : client::sensor::unit_gap(reading.unit);
  float unit_width = reading.unit.empty() ? 0.0f : gap + p.measure(reading.unit, unit);
  std::string shown = p.fit(reading.value, box.width() - pad * 2.0f - unit_width, value);
  p.text(shown, box.left + pad, baseline, value);
  if (!reading.unit.empty()) p.text(reading.unit, box.left + pad + p.measure(shown, value) + gap, baseline, unit);
}

void PanelView::draw_scene(Painter& p, const model::WidgetSpec& w, const Rect& box, bool flash, float alpha) {
  theme::Ink ink = flash ? theme_.on_light() : theme_.tint(w.option_text("tint"));
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, alpha);
  draw_header(p, box, w, labels::kScene, ink, ink.sub, alpha);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  float max = box.width() - pad * 2.0f;
  TextStyle st = style(Face::Semi, 20, Align::Left, 0, ink.fg, alpha);
  std::vector<std::string> lines =
      labels::wrap_two(w.option_text("label").value_or(w.kind), [&](const std::string& line) { return p.measure(line, st) <= max; });
  for (std::size_t i = 0; i < lines.size(); ++i) {
    float y = box.bottom - pad - static_cast<float>(lines.size() - 1 - i) * 22.0f;
    p.text(p.fit(lines[i], max, st), box.left + pad, y, st);
  }
}

void PanelView::draw_scene_bar(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, float alpha) {
  theme::Ink ink = theme_.tint(w.option_text("tint"));
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, alpha);
  draw_header(p, box, w, w.option_text("label").value_or(labels::kind_title(w.kind)), ink, ink.sub, alpha);
  const std::vector<std::string>& ids = w.entity.ids;
  auto pills = panel::preset_boxes(box, static_cast<int>(ids.size()));
  for (std::size_t i = 0; i < pills.size(); ++i) {
    auto named = feed.scene_names.find(ids[i]);
    std::string name = named != feed.scene_names.end() ? named->second : client::SceneBoard::fallback_name(ids[i]);
    float fade = alpha * (ids[i].rfind("TODO", 0) == 0 ? 0.5f : 1.0f);
    draw_pill(p, pills[i], name, feed.flashing.count(ids[i]) > 0, false, fade);
  }
}

void PanelView::draw_cover(Painter& p, const model::WidgetSpec& w, const Rect& box,
                           const std::optional<client::CoverFace>& face, float alpha) {
  using client::CoverMotion;
  CoverMotion motion = face ? face->motion : CoverMotion::Unavailable;
  bool active = motion == CoverMotion::Open || motion == CoverMotion::Opening || motion == CoverMotion::Closing;
  theme::Ink ink = active ? theme_.on_light() : theme_.off_tile();
  float fade = alpha * (face ? 1.0f : 0.5f);
  const float pad = static_cast<float>(theme_.shape.tile_pad);
  p.round(box, static_cast<float>(theme_.shape.radius), ink.bg, fade);
  draw_header(p, box, w, w.option_text("label").value_or(labels::kind_title(w.kind)), ink, active ? ink.fg : ink.sub, fade);
  std::vector<client::CoverOp> buttons = panel::cover_buttons(w);
  bool large = w.w >= 2 && w.h >= 2;
  float baseline = !buttons.empty() ? box.bottom - pad - 48.0f - 14.0f : large ? box.top + 150.0f : box.bottom - pad;
  TextStyle value = style(Face::Semi, large ? type_->value_l : type_->value, Align::Left, type_->track_value, ink.fg, fade);
  std::optional<int> percent;
  if (face && face->position && motion == CoverMotion::Open && *face->position >= 1 && *face->position <= 99) {
    percent = face->position;
  }
  if (percent) {
    std::string number = std::to_string(*percent);
    p.text(number, box.left + pad, baseline, value);
    p.text("%", box.left + pad + p.measure(number, value) + 2.0f, baseline,
           style(Face::Semi, large ? 28.0f : type_->unit, Align::Left, 0, ink.sub, fade));
  } else {
    const char* word = motion == CoverMotion::Open      ? labels::kCoverOpen
                       : motion == CoverMotion::Closed  ? labels::kCoverClosed
                       : motion == CoverMotion::Opening ? labels::kCoverOpening
                       : motion == CoverMotion::Closing ? labels::kCoverClosing
                                                        : labels::kUnavailable;
    p.text(word, box.left + pad, baseline, value);
  }
  auto pills = panel::preset_boxes(box, static_cast<int>(buttons.size()));
  for (std::size_t i = 0; i < pills.size(); ++i) {
    client::CoverOp op = buttons[i];
    bool moving = (op == client::CoverOp::Open && motion == CoverMotion::Opening) ||
                  (op == client::CoverOp::Close && motion == CoverMotion::Closing);
    const char* label = op == client::CoverOp::Open   ? labels::kCoverUp
                        : op == client::CoverOp::Stop ? labels::kCoverStop
                                                      : labels::kCoverDown;
    draw_pill(p, pills[i], label, moving, active, fade);
  }
}

// ---- pieces ----

void PanelView::draw_bar(Painter& p, float left, float right, float bottom, float fraction, const theme::Ink& ink,
                         float alpha) {
  float top = bottom - 8.0f;
  p.round({left, top, right, bottom}, 4, ink.sub, alpha * 0.35f);
  float fill_right = left + (right - left) * std::clamp(fraction, 0.0f, 1.0f);
  if (fill_right > left) p.round({left, top, fill_right, bottom}, 4, ink.fg, alpha);
}

void PanelView::draw_pill(Painter& p, const Rect& box, const std::string& label, bool active, bool on_amber, float alpha,
                          bool overlay) {
  const theme::Palette& c = theme_.day;
  Color bg = active && on_amber ? c.ink : active ? c.accent : on_amber ? c.on_accent : c.surface2;
  Color fg = active && on_amber ? c.accent : active ? c.ink : on_amber ? c.cream : c.text;
  p.round(box, box.height() / 2.0f, bg, alpha);
  TextStyle st = style(Face::Bold, overlay ? type_->button_overlay : type_->button, Align::Center, type_->track_button, fg, alpha);
  p.text(p.fit(upper_de(label), box.width() - 12.0f, st), box.left + box.width() / 2.0f, box.top + box.height() / 2.0f + 6.0f,
         st);
}

void PanelView::draw_feed_pill(Painter& p, const Rect& box, const std::string& label, bool active,
                               const std::optional<std::string>& dot, bool overlay) {
  const theme::Palette& c = theme_.day;
  p.round(box, box.height() / 2.0f, active ? c.accent : c.surface2, 1);
  Color fg = active ? c.ink : c.text;
  float x = box.left + box.width() / 2.0f;
  if (dot) x += 8.0f;
  TextStyle st = style(Face::Bold, overlay ? type_->button_overlay : type_->button, Align::Center, type_->track_button, fg, 1);
  std::string text = p.fit(upper_de(label), box.width() - (dot ? 36.0f : 16.0f), st);
  if (dot) {
    // The dot sits 22 px in, or 14 px before the text when a narrow pill leaves the text closer.
    float cx = std::min(box.left + 22.0f, x - p.measure(text, st) / 2.0f - 14.0f), cy = box.top + box.height() / 2.0f;
    p.circle(cx, cy, 6.0f, theme_.calendar_color(*dot), 1);
    if (active && !dot->empty()) p.ring(cx, cy, 6.0f, 2.0f, c.ink, 1);
  }
  p.text(text, x, box.top + box.height() / 2.0f + 6.0f, st);
}

void PanelView::draw_chip(Painter& p, const std::string& label, float right, float top, float alpha) {
  TextStyle st = style(Face::Bold, type_->rail_label, Align::Left, type_->track_button, theme_.day.muted, alpha);
  float width = p.measure(label, st) + 16.0f;
  float left = right - width;
  p.dashed_round({left, top, left + width, top + 22.0f}, static_cast<float>(theme_.shape.radius_sm), 1.5f, 8, 6,
                 theme_.day.muted, alpha);
  p.text(label, left + 8.0f, top + 15.0f, st);
}

// ---- feeds ----

void PanelView::draw_weather(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, std::int64_t wall,
                             float alpha) {
  theme::Ink ink = theme_.tint(w.option_text("tint").value_or("indigo"));
  p.round(box, 16, ink.bg, alpha);
  const float pad = 16.0f;
  const proto::ForecastReport* report = nullptr;
  for (const auto& r : feed.weather) {
    if (w.entity.single() != nullptr && r.entity_id == *w.entity.single()) report = &r;
  }
  if (!weather::shows_hourly_strip(w.h)) {
    draw_weather_row(p, box, report, ink, alpha, wall);
    return;
  }
  p.text(upper_de(w.option_text("label").value_or("Wetter")), box.left + pad, box.top + 30.0f,
         style(Face::Bold, type_->label_size(w.w, w.h), Align::Left, type_->label_tracking(w.w, w.h), ink.sub, alpha));
  p.icon(icon_set().get(weather::icon(report != nullptr ? report->condition : "")), box.right - pad - 32.0f, box.top + pad,
         32.0f, ink.fg, alpha);
  bool large = w.h >= 2;
  p.text(degrees_or_dash(report != nullptr ? report->temperature : std::nullopt), box.left + pad,
         box.top + (large ? 110.0f : box.height() * 0.62f),
         style(Face::Semi, large ? 56.0f : 40.0f, Align::Left, type_->track_value, ink.fg, alpha));
  std::optional<std::string> climate_id = w.option_text("climate");
  std::optional<Rect> band;
  if (climate_id && w.h >= 2) band = panel::climate_band(box);
  float line_bottom = band ? band->top : box.bottom;
  if (large) {
    int hour = time::civil_from_ms(wall, zone_).hour;
    std::vector<proto::ForecastSlot> none;
    std::string line = weather::line(report != nullptr ? report->condition : "", report != nullptr ? report->hourly : none, hour);
    TextStyle st = style(Face::Regular, type_->body, Align::Left, 0, ink.sub, alpha);
    p.text(p.fit(line, box.width() - pad * 2.0f, st), box.left + pad, box.top + 140.0f, st);
  }
  std::size_t count = report != nullptr && w.w >= 2 ? std::min<std::size_t>(3, report->daily.size()) : 0;
  if (count > 0) {
    float row_top = std::max(line_bottom - 56.0f, box.top + 150.0f);
    float col = (box.width() - pad * 2.0f) / static_cast<float>(count);
    for (std::size_t i = 0; i < count; ++i) {
      const proto::ForecastSlot& day = report->daily[i];
      float x = box.left + pad + static_cast<float>(i) * col;
      p.text(upper_de(weather::weekday(weather::date_of(day.at).value_or(""))), x, row_top + 16.0f,
             style(Face::Bold, type_->label, Align::Left, type_->track_button, ink.sub, alpha));
      p.text(degrees_or_dash(day.temperature), x, row_top + 42.0f, style(Face::Semi, type_->unit, Align::Left, 0, ink.fg, alpha));
    }
  }
  if (band && climate_id) {
    auto it = feed.climates.find(*climate_id);
    draw_climate_line(p, *band, it == feed.climates.end() ? nullptr : &it->second, alpha);
  }
}

void PanelView::draw_weather_row(Painter& p, const Rect& box, const proto::ForecastReport* report, const theme::Ink& ink,
                                 float alpha, std::int64_t wall) {
  const float pad = 16.0f;
  p.icon(icon_set().get(weather::icon(report != nullptr ? report->condition : "")), box.right - pad - 32.0f, box.top + pad,
         32.0f, ink.fg, alpha);
  p.text(degrees_or_dash(report != nullptr ? report->temperature : std::nullopt), box.left + pad, box.top + 96.0f,
         style(Face::Semi, 48, Align::Left, type_->track_value, ink.fg, alpha));
  std::vector<proto::ForecastSlot> none;
  std::string range = weather::hi_lo(report != nullptr ? report->daily : none, report != nullptr ? report->hourly : none,
                                     weather::today(wall, zone_));
  TextStyle st = style(Face::Regular, type_->body, Align::Left, 0, ink.sub, alpha);
  p.text(p.fit(range, box.width() - pad * 2.0f - 40.0f, st), box.left + pad, box.bottom - pad, st);
}

void PanelView::draw_climate_line(Painter& p, const Rect& band, const client::ClimateFace* face, float alpha) {
  p.text(climate::kIndoor, band.left + 16.0f, band.top + 38.0f,
         style(Face::Regular, type_->body, Align::Left, 0, theme_.day.muted, alpha));
  bool heating = face != nullptr && climate::heating(face->action);
  std::optional<std::string> mode;
  if (face != nullptr) mode = face->mode;
  p.text(climate::indoor_value(face != nullptr ? face->current : std::nullopt, mode), band.left + 92.0f, band.top + 40.0f,
         style(Face::Mono, 22, Align::Left, 0, heating ? theme_.day.accent : theme_.day.text, alpha));
}

void PanelView::draw_climate_tile(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, float alpha) {
  const client::ClimateFace* face = nullptr;
  if (w.entity.single() != nullptr) {
    auto it = feed.climates.find(*w.entity.single());
    if (it != feed.climates.end()) face = &it->second;
  }
  float fade = alpha * (face != nullptr && face->unavailable ? 0.5f : 1.0f);
  bool heating = face != nullptr && climate::heating(face->action);
  p.round(box, 16, theme_.day.surface, fade);
  const float pad = 16.0f;
  TextStyle label = style(Face::Bold, type_->label_size(w.w, w.h), Align::Left, type_->label_tracking(w.w, w.h),
                          theme_.day.muted, fade);
  p.text(p.fit(upper_de(w.option_text("label").value_or("Heizung")), box.width() * 0.46f, label), box.left + pad,
         box.top + 30.0f, label);
  std::string mode = face != nullptr ? climate::mode_pill(face->mode) : std::string(labels::kUnavailable);
  TextStyle pill_text = style(Face::Bold, 12, Align::Center, type_->track_label_compact, theme_.day.cream, fade);
  float pill_w = std::clamp(p.measure(mode, pill_text) + 20.0f, 64.0f, box.width() * 0.48f);
  Rect pill{box.right - pad - pill_w, box.top + pad, box.right - pad, box.top + pad + 28.0f};
  p.round(pill, 14, heating ? theme_.day.accent : theme_.day.khaki, fade);
  pill_text.color = heating ? theme_.day.ink : theme_.day.cream;
  p.text(mode, pill.left + pill.width() / 2.0f, pill.top + 19.0f, pill_text);
  float baseline = w.h >= 2 ? box.top + 160.0f : box.bottom - pad - 28.0f;
  p.text(degrees_or_dash(face != nullptr ? face->current : std::nullopt), box.left + pad, baseline,
         style(Face::Mono, w.h >= 2 ? type_->value_l : type_->value, Align::Left, type_->track_value,
               heating ? theme_.day.accent : theme_.day.text, fade));
  TextStyle soll = style(Face::Regular, type_->body, Align::Left, 0, theme_.day.muted, fade);
  p.text(p.fit(climate::soll(face != nullptr ? face->target : std::nullopt), box.width() - pad * 2.0f, soll), box.left + pad,
         w.h >= 2 ? baseline + 32.0f : box.bottom - pad, soll);
}

void PanelView::draw_calendar(Painter& p, const model::PageSpec& page, const model::WidgetSpec& w, const Rect& box,
                              const Feed& feed, std::int64_t wall, float alpha) {
  bool week = w.option_text("mode") == std::string("week") || (w.w >= 6 && w.h >= 4);
  if (week) draw_week(p, page, w, box, feed, wall, alpha);
  else draw_today(p, w, box, feed, wall, alpha);
}

namespace {

std::string colour_name(const proto::CalendarEvent& e, const std::vector<model::CalendarSource>& calendars) {
  std::optional<std::string> id = calendar::id_for(e.entity_id, calendars);
  for (const auto& c : calendars) {
    if (id && c.id == *id) return c.color;
  }
  return "khaki";
}

}  // namespace

void PanelView::draw_today(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, std::int64_t wall,
                           float alpha) {
  const std::vector<model::CalendarSource>& calendars = picture_.frame_template->calendars;
  p.round(box, 16, theme_.day.surface, alpha);
  p.text(upper_de(w.option_text("label").value_or("Heute")), box.left + 16.0f, box.top + 30.0f,
         style(Face::Bold, type_->label_size(w.w, w.h), Align::Left, type_->label_tracking(w.w, w.h), theme_.day.muted, alpha));
  p.icon(icon_set().get("calendar"), box.right - 44.0f, box.top + 16.0f, 28.0f, theme_.day.muted, alpha);
  auto allowed = calendar::widget_ids(w.options);
  std::vector<calendar::DayWindow> days = calendar::week(wall, zone_);
  const calendar::DayWindow* today = nullptr;
  for (const auto& d : days) {
    if (d.today) today = &d;
  }
  if (today == nullptr) return;
  std::vector<proto::CalendarEvent> events;
  for (const auto& e : calendar::today_events(feed.events, *today)) {
    if (calendar::matches(calendar::kAll, calendar::id_for(e.entity_id, calendars), allowed)) events.push_back(e);
  }
  auto when = [&](const proto::CalendarEvent& e) {
    std::string time_text = "Ganzt\xC3\xA4gig";
    if (!e.all_day) {
      time::Civil c = time::civil_from_ms(e.start_ms, zone_);
      time_text = two_digits(c.hour) + ":" + two_digits(c.minute);
    }
    std::optional<std::string> id = calendar::id_for(e.entity_id, calendars);
    for (const auto& c : calendars) {
      if (id && c.id == *id) return time_text + " \xC2\xB7 " + c.label;
    }
    return time_text;
  };
  auto bar = [&](float x, float top, float bottom, const proto::CalendarEvent& e) {
    p.round({x, top, x + 6.0f, bottom}, 3, theme_.calendar_color(colour_name(e, calendars)), alpha);
  };
  if (w.h == 1 && w.w == 1) {
    p.text(std::to_string(events.size()) + (events.size() == 1 ? " Termin" : " Termine"), box.left + 16.0f,
           box.bottom - 36.0f, style(Face::Semi, 28, Align::Left, 0, theme_.day.text, alpha));
    return;
  }
  if (w.h == 1) {
    std::optional<proto::CalendarEvent> next = calendar::upcoming(events, wall);
    if (!next) {
      p.text("Keine Termine", box.left + 16.0f, box.bottom - 28.0f,
             style(Face::Semi, type_->name, Align::Left, 0, theme_.day.text, alpha));
      return;
    }
    bar(box.left + 12.0f, box.top + 52.0f, box.bottom - 16.0f, *next);
    TextStyle summary = style(Face::Semi, 22, Align::Left, 0, theme_.day.text, alpha);
    p.text(p.fit(next->summary, box.width() - 48.0f, summary), box.left + 28.0f, box.top + 78.0f, summary);
    p.text(when(*next), box.left + 28.0f, box.bottom - 20.0f, style(Face::Mono, 16, Align::Left, 0, theme_.day.muted, alpha));
    return;
  }
  float y = box.top + 56.0f;
  std::size_t rows = std::min<std::size_t>(4, events.size());
  if (rows == 0) {
    p.text("Keine Termine", box.left + 16.0f, y + 28.0f, style(Face::Regular, 20, Align::Left, 0, theme_.day.muted, alpha));
    return;
  }
  float row_h = std::min((box.bottom - 16.0f - y) / static_cast<float>(rows), 72.0f);
  for (std::size_t i = 0; i < rows; ++i) {
    const proto::CalendarEvent& e = events[i];
    bar(box.left + 16.0f, y + 8.0f, y + row_h - 8.0f, e);
    TextStyle summary = style(Face::Semi, 18, Align::Left, 0, theme_.day.text, alpha);
    p.text(p.fit(e.summary, box.width() - 48.0f, summary), box.left + 30.0f, y + 26.0f, summary);
    p.text(when(e), box.left + 30.0f, y + 48.0f, style(Face::Mono, 14, Align::Left, 0, theme_.day.muted, alpha));
    y += row_h;
  }
}

void PanelView::draw_week(Painter& p, const model::PageSpec& page, const model::WidgetSpec& w, const Rect& box,
                          const Feed& feed, std::int64_t wall, float alpha) {
  const std::vector<model::CalendarSource>& calendars = picture_.frame_template->calendars;
  p.round(box, 16, theme_.day.surface, alpha);
  std::vector<calendar::CalChip> chips{{calendar::kAll, "Alle", "", page.title}};
  std::vector<calendar::CalChip> own = calendar::chips(page, calendars);
  chips.insert(chips.end(), own.begin(), own.end());
  auto filter = feed.week_filters.find(page.id);
  std::string selected = filter != feed.week_filters.end() ? filter->second : calendar::default_filter(page);
  auto pills = panel::week_pills(box, static_cast<int>(chips.size()));
  // A narrower grid than Android's has less room before the filter pills.
  float title_max = panel::week_stacked(box) ? box.width() - 40.0f
                                              : std::min(box.width() * 0.4f, pills.front().left - box.left - 20.0f - 16.0f);
  TextStyle title = style(Face::Display, 32, Align::Left, 0, theme_.day.text, alpha);
  p.text(p.fit(calendar::title(page, selected, own), title_max, title), box.left + 20.0f, box.top + 48.0f, title);
  for (std::size_t i = 0; i < pills.size(); ++i) {
    std::optional<std::string> dot;
    if (!chips[i].color.empty()) dot = chips[i].color;
    draw_feed_pill(p, pills[i], chips[i].label, chips[i].id == selected, dot, false);
  }
  std::vector<calendar::DayWindow> days = calendar::week(wall, zone_);
  auto headers = panel::week_day_boxes(box);
  for (std::size_t i = 0; i < days.size() && i < headers.size(); ++i) {
    if (days[i].today) p.round(headers[i], 8, theme_.day.accent, alpha);
    p.text(upper_de(days[i].label), headers[i].left + headers[i].width() / 2.0f, headers[i].top + 22.0f,
           style(Face::Bold, type_->label_compact, Align::Center, type_->track_label_compact,
                 days[i].today ? theme_.day.ink : theme_.day.muted, alpha));
  }
  Rect grid = panel::week_grid(box);
  std::vector<int> hours = w.option_ints("hours").value_or(std::vector<int>{7, 21});
  int start_hour = hours.size() > 0 ? hours[0] : 7;
  int end_hour = std::max(hours.size() > 1 ? hours[1] : 21, start_hour + 1);
  float px_per_hour = grid.height() / static_cast<float>(end_hour - start_hour);
  for (int hour = start_hour; hour <= end_hour; hour += 2) {
    float y = grid.top + static_cast<float>(hour - start_hour) * px_per_hour;
    p.line(grid.left, y, grid.right, y, 1, theme_.day.surface2, 1);
    if (hour < end_hour) {
      p.text(two_digits(hour), box.left + 12.0f, y + 14.0f, style(Face::Mono, 13, Align::Left, 0, theme_.day.muted, alpha));
    }
  }
  auto allowed = calendar::widget_ids(w.options);
  for (std::size_t i = 0; i < days.size() && i < headers.size(); ++i) {
    std::vector<proto::CalendarEvent> events;
    for (const auto& e : feed.events) {
      if (calendar::on_day(e, days[i]) && !e.all_day &&
          calendar::matches(selected, calendar::id_for(e.entity_id, calendars), allowed)) {
        events.push_back(e);
      }
    }
    const Rect& column = headers[i];
    for (const calendar::PlacedEvent& placed : calendar::place(events)) {
      float s = std::clamp(static_cast<float>(placed.event.start_ms - days[i].start_ms) / 3600000.0f,
                           static_cast<float>(start_hour), static_cast<float>(end_hour));
      float e = std::clamp(static_cast<float>(placed.event.end_ms - days[i].start_ms) / 3600000.0f, s,
                           static_cast<float>(end_hour));
      float top = grid.top + (s - static_cast<float>(start_hour)) * px_per_hour;
      float bottom = std::max(grid.top + (e - static_cast<float>(start_hour)) * px_per_hour, top + 28.0f);
      float width = column.width() / static_cast<float>(placed.columns);
      float left = column.left + static_cast<float>(placed.column) * width;
      Rect event_box{left + 2.0f, top + 2.0f, left + width - 4.0f, std::min(bottom, grid.bottom) - 2.0f};
      std::string colour = colour_name(placed.event, calendars);
      p.round(event_box, 8, theme_.calendar_color(colour), alpha);
      TextStyle st = style(Face::Semi, type_->label, Align::Left, 0,
                           theme::Theme::calendar_ink(colour) ? theme_.day.ink : theme_.day.text, alpha);
      p.text(p.fit(placed.event.summary, event_box.width() - 12.0f, st), event_box.left + 6.0f, event_box.top + 18.0f, st);
    }
  }
}

// ---- the assistant ----

// The tile's size in px for the rasterizer.
static void tile_size(const Rect& box, float scale, int& w, int& h) {
  w = static_cast<int>(std::lround(box.width() * scale));
  h = static_cast<int>(std::lround(box.height() * scale));
}

std::optional<Rect> PanelView::eyes_area(std::int64_t now) {
  std::optional<Rect> box = assistant_box();
  if (!box || assistant_ == nullptr) return std::nullopt;
  int w, h;
  tile_size(*box, 1.0f, w, h);
  if (w <= 0 || h <= 0) return std::nullopt;
  const motion::RigRuntime& rig = assistant_->rig();
  raster::IntRect now_area = raster::eyes_bounds(rig, static_cast<float>(w), static_cast<float>(h),
                                                 raster::tile_scale(rig.doc(), w, h, 1.0f), now);
  raster::IntRect both = eyes_last_.united(now_area);
  eyes_last_ = now_area;
  eyes_dirty_ = true;
  if (both.empty()) return std::nullopt;
  return Rect{box->left + static_cast<float>(both.left), box->top + static_cast<float>(both.top),
              box->left + static_cast<float>(both.right), box->top + static_cast<float>(both.bottom)};
}

void PanelView::draw_eyes(Painter& p, const Rect& box, std::int64_t now) {
  int w, h;
  tile_size(box, p.scale(), w, h);
  if (w <= 0 || h <= 0) return;
  const motion::RigRuntime& rig = assistant_->rig();
  raster::TileScale tile = raster::tile_scale(rig.doc(), w, h, 1.0f);
  // The tile's background is LVGL's (a rounded rectangle); the eyes are a transparent picture of
  // their own rectangle laid over it.
  std::uint32_t background = motion::hex_to_argb(rig.background());
  float background_alpha = static_cast<float>((background >> 24) & 0xFFu) / 255.0f;
  if (background_alpha > 0.0f) {
    p.round(box, 16.0f * tile.tile_px / p.scale(), background & 0x00FFFFFFu, background_alpha);
  }
  // `eyes_` holds only the eyes' rectangle, so the tile's size is remembered on the side.
  if (eyes_tile_w_ != w || eyes_tile_h_ != h) eyes_dirty_ = true;
  if (eyes_dirty_) {
    auto started = std::chrono::steady_clock::now();
    eyes_area_ = raster::eyes_bounds(rig, static_cast<float>(w), static_cast<float>(h), tile, now);
    eyes_.transparent = true;
    eyes_.width = eyes_area_.width();
    eyes_.height = eyes_area_.height();
    eyes_.pixels.assign(static_cast<std::size_t>(std::max(eyes_.width, 0)) * static_cast<std::size_t>(std::max(eyes_.height, 0)), 0u);
    if (!eyes_area_.empty()) {
      raster::draw_eyes_only(eyes_, eyes_area_, rig, static_cast<float>(w), static_cast<float>(h), tile, now);
    }
    eyes_tile_w_ = w;
    eyes_tile_h_ = h;
    eyes_dirty_ = false;
    auto micros = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
    ++eye_stats_.frames;
    eye_stats_.micros += micros;
    eye_stats_.max_micros = std::max(eye_stats_.max_micros, micros);
  }
  if (eyes_area_.empty()) return;
  lv_image_cache_drop(&eyes_image_);
  eyes_image_.header.magic = LV_IMAGE_HEADER_MAGIC;
  eyes_image_.header.cf = LV_COLOR_FORMAT_ARGB8888;
  eyes_image_.header.w = static_cast<std::uint16_t>(eyes_.width);
  eyes_image_.header.h = static_cast<std::uint16_t>(eyes_.height);
  eyes_image_.header.stride = static_cast<std::uint16_t>(eyes_.width * 4);
  eyes_image_.data = reinterpret_cast<const std::uint8_t*>(eyes_.pixels.data());
  eyes_image_.data_size = static_cast<std::uint32_t>(eyes_.pixels.size() * 4);
  p.image(&eyes_image_, box.left + static_cast<float>(eyes_area_.left) / p.scale(),
          box.top + static_cast<float>(eyes_area_.top) / p.scale(), 1);
}

void PanelView::draw_assistant(Painter& p, const model::WidgetSpec& w, const Rect& box, std::int64_t now,
                               std::int64_t wall, float alpha, bool live) {
  (void)w;
  if (!live || assistant_ == nullptr) {
    p.round(box, static_cast<float>(theme_.shape.radius), theme_.day.cream, alpha);
    return;
  }
  draw_eyes(p, box, now);
  const motion::RigRuntime& rig = assistant_->rig();
  const motion::HabitatSpec& habitat = rig.doc().habitat;
  Color ink = rig.night ? theme_.night.text : theme_.day.ink;
  float width = box.width(), height = box.height();
  float sx = width / habitat.ref_w, sy = height / habitat.ref_h;
  // the clock
  float scale = rig.clock.scale().value(), opacity = rig.clock.opacity().value();
  ClockFace face = clock_face(wall, zone_);
  if (scale > 0.02f && opacity > 0.02f) {
    if (rig.clock.layout_name() == "small") {
      const float pad = static_cast<float>(theme_.shape.tile_pad);
      p.text(upper_de(face.date), box.left + pad * sx, box.top + (pad + type_->label) * sy,
             style(Face::Bold, type_->label * sy, Align::Left, type_->track_label, ink, opacity));
    }
    p.push_transform(box.left + habitat.anchor_x * sx, box.top + habitat.anchor_y * sy, scale);
    p.text(face.time, 0, 0, style(Face::Display, habitat.base_px * sy, Align::Left, 0, ink, opacity));
    p.pop_transform();
  }
  // the z glyphs
  if (rig.zz_since() >= 0) {
    float inset = rig.doc().pair.bounds_inset * raster::tile_scale(rig.doc(), static_cast<int>(width),
                                                                    static_cast<int>(height), 1.0f).tile_px;
    raster::TileScale ts = raster::tile_scale(rig.doc(), static_cast<int>(width), static_cast<int>(height), 1.0f);
    float inner_w = std::max(width - 2.0f * inset, 1.0f), inner_h = std::max(height - 2.0f * inset, 1.0f);
    float px = inset + rig.pair_x.value() * inner_w, py = inset + rig.pair_y.value() * inner_h;
    float pair = std::clamp(rig.pair_scale.value(), 0.05f, 2.5f);
    float left_w = rig.left.w.value() * ts.eye_px * pair;
    float left_edge = px - rig.spacing.value() * left_w / 2.0f - left_w / 2.0f;
    const motion::SleepZz& spec = rig.doc().sleep_zz;
    float ox = box.left + left_edge + spec.anchor_dx * sx, oy = box.top + py + spec.anchor_dy * sy;
    for (int i = 0; i < spec.count; ++i) {
      std::optional<motion::ZzFrame> f = motion::sleep_zz_frame(spec, rig.zz_since(), now, i);
      if (!f || f->opacity <= 0.01f) continue;
      p.text("z", ox + f->dx * sx, oy + f->dy * sy, style(Face::Display, f->size * sy, Align::Left, 0, theme_.day.ink, f->opacity));
    }
  }
  // the message
  const std::optional<client::ShownMessage>& shown = assistant_->shown();
  if (!shown || shown->surface == "takeover") return;
  if (shown->surface == "badge") {
    std::string label = shown->unread > 9 ? "9+" : shown->unread > 1 ? std::to_string(shown->unread) : "1";
    float cx = box.right - 28.0f, cy = box.top + 28.0f;
    p.circle(cx, cy, 14.0f, theme_.day.accent, 1);
    p.text(label, cx, cy + 5.0f, style(Face::Bold, 14, Align::Center, 0, theme_.day.ink, 1));
    return;
  }
  float fraction = client::MessageLayout::bubble_fraction(now - shown->started_at);
  if (fraction <= 0.0f) return;
  const float inset = 16.0f;
  float bottom = box.bottom - inset, top = bottom - (height - inset * 2.0f) * fraction;
  Rect bubble{box.left + width * 0.30f, top, box.right - inset, bottom};
  p.round(bubble, 16, shown->priority == proto::MessagePriority::Important ? theme_.night.accent : theme_.day.ink, 1);
  p.push_clip(bubble);
  float y = top + 28.0f;
  if (shown->title && !shown->title->empty()) {
    p.text(*shown->title, bubble.left + 16.0f, y, style(Face::Semi, 16, Align::Left, 0, theme_.day.cream, 1));
    y += 22.0f;
  }
  TextStyle body = style(Face::Regular, 18, Align::Left, 0, theme_.day.cream, 1);
  std::size_t start = 0;
  for (int line = 0; line < 3; ++line) {
    std::size_t end = shown->text.find('\n', start);
    std::string piece = shown->text.substr(start, end == std::string::npos ? std::string::npos : end - start);
    p.text(p.fit(piece, bubble.width() - 32.0f, body), bubble.left + 16.0f, y, body);
    y += 24.0f;
    if (end == std::string::npos || y > bottom - 8.0f) break;
    start = end + 1;
  }
  p.pop_clip();
}

}  // namespace fz::ui
