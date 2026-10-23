#include "fz/lv/native.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string_view>

#include "fz/boards.h"
#include "fz/controls.h"
#include "fz/icons.h"
#include "fz/motion_doc.h"
#include "fz/panel.h"
#include "fz/text.h"

namespace fz::lv {

namespace {

using namespace fz::text;
using ui::Align;
using ui::TextStyle;

constexpr const char* kEllipsis = "\xE2\x80\xA6";
// A pressed tile is drawn at 70 % over the page, as the canvas dims it.
constexpr lv_opa_t kPressMix = 178;

const icons::IconSet& icon_set() { return icons::IconSet::builtin(); }
std::int32_t px(float v) { return static_cast<std::int32_t>(std::lround(v)); }
lv_opa_t opa(float alpha) { return static_cast<lv_opa_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f); }

TextStyle style(Face face, float size, Align align, float tracking, Color color, float alpha = 1.0f) {
  return TextStyle{face, size, align, tracking, color, alpha};
}

// An object with no theme style, no scrolling and no touch: the app's touch layer takes the touches.
lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

void show(lv_obj_t* o, bool visible) {
  if (o == nullptr) return;
  bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (visible && hidden) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (!visible && !hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

void place(lv_obj_t* o, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
  if (lv_obj_get_x(o) != x || lv_obj_get_y(o) != y) lv_obj_set_pos(o, x, y);
  if (lv_obj_get_width(o) != w || lv_obj_get_height(o) != h) lv_obj_set_size(o, w, h);
}

std::size_t utf8_prefix(std::string_view s, std::size_t count) {
  std::size_t i = 0;
  while (count > 0 && i < s.size()) {
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    --count;
  }
  return i;
}

std::size_t utf8_length(std::string_view s) {
  std::size_t n = 0;
  for (char c : s) {
    if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
  }
  return n;
}

std::string degrees_or_dash(const std::optional<int>& tenths) {
  return tenths ? climate::degrees(*tenths) + "\xC2\xB0" : std::string(labels::kUnavailable);
}

std::string preset_label(int percent) { return percent <= 0 ? std::string(labels::kOff) : std::to_string(percent) + " %"; }

bool preset_active(const client::ControlFace* face, int percent) {
  if (face == nullptr || face->unavailable) return false;
  if (percent <= 0) return !face->on;
  return face->on && client::TileBoard::percent(face->brightness) == percent;
}

// Text measuring and fitting, as the canvas painter does it (Painter::measure, fit, tracked).
struct Text {
  ui::Fonts& fonts;

  const lv_font_t* font(const TextStyle& st) const { return fonts.get(st.face, std::max(1, static_cast<int>(px(st.size)))); }
  static std::int32_t spacing(const TextStyle& st) { return px(st.tracking * st.size); }

  float measure(std::string_view s, const TextStyle& st) const {
    const lv_font_t* f = font(st);
    if (f == nullptr || s.empty()) return 0;
    std::string copy(s);
    return static_cast<float>(ui::text_width(copy.c_str(), static_cast<std::uint32_t>(copy.size()), f, spacing(st)));
  }

  std::string fit(std::string_view s, float max, const TextStyle& st) const {
    if (max <= 0.0f || measure(s, st) <= max) return std::string(s);
    const char* dots = st.face == Face::Display ? "..." : kEllipsis;
    float ellipsis = measure(dots, st);
    std::size_t n = utf8_length(s);
    while (n > 0 && measure(s.substr(0, utf8_prefix(s, n)), st) + ellipsis > max) --n;
    if (n == 0) return dots;
    return std::string(s.substr(0, utf8_prefix(s, n))) + dots;
  }

  std::string tracked(std::string_view s, float max, TextStyle& st) const {
    float token = st.tracking;
    if (measure(s, st) <= max) return std::string(s);
    st.tracking = token * 0.45f;
    if (measure(s, st) <= max) return std::string(s);
    st.tracking = 0;
    return fit(s, max, st);
  }

  // `text` on a baseline at (x, baseline) in the parent's coordinates. Changes the label only where
  // it differs, so LVGL redraws it only when something changed.
  void put(Label& l, lv_obj_t* parent, const std::string& text, float x, float baseline, const TextStyle& st) const {
    const lv_font_t* f = font(st);
    if (f == nullptr) return;
    if (l.obj == nullptr) {
      l.obj = lv_label_create(parent);
      lv_obj_remove_style_all(l.obj);
      lv_obj_remove_flag(l.obj, LV_OBJ_FLAG_CLICKABLE);
#if LVGL_VERSION_MAJOR > 9 || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
      lv_label_set_long_mode(l.obj, LV_LABEL_LONG_MODE_CLIP);
#else
      lv_label_set_long_mode(l.obj, LV_LABEL_LONG_CLIP);
#endif
    }
    show(l.obj, true);
    std::int32_t sp = spacing(st);
    bool shape_changed = text != l.text || f != l.font || sp != l.spacing;
    std::int32_t width = shape_changed ? ui::text_width(text.c_str(), static_cast<std::uint32_t>(text.size()), f, sp) : l.w - 2;
    float left = x;
    if (st.align == Align::Center) left -= static_cast<float>(width) / 2.0f;
    if (st.align == Align::Right) left -= static_cast<float>(width);
    std::int32_t x1 = px(left), y1 = px(baseline) - (f->line_height - f->base_line);
    if (f != l.font) lv_obj_set_style_text_font(l.obj, f, 0);
    if (sp != l.spacing) lv_obj_set_style_text_letter_space(l.obj, sp, 0);
    if (st.color != l.color || l.font == nullptr) lv_obj_set_style_text_color(l.obj, lv_color_hex(st.color), 0);
    lv_opa_t o = opa(st.alpha);
    if (o != l.opa) lv_obj_set_style_text_opa(l.obj, o, 0);
    if (text != l.text) lv_label_set_text(l.obj, text.c_str());
    place(l.obj, x1, y1, width + 2, f->line_height);
    l.text = text;
    l.font = f;
    l.spacing = sp;
    l.color = st.color;
    l.opa = o;
    l.x = x1;
    l.y = y1;
    l.w = width + 2;
    l.h = f->line_height;
  }
};

void put_box(Box& b, lv_obj_t* parent, const Rect& r, float radius, Color color, float alpha = 1.0f) {
  if (b.obj == nullptr) {
    b.obj = plain(parent);
    lv_obj_set_style_bg_opa(b.obj, LV_OPA_COVER, 0);
    b.opa = LV_OPA_COVER;
    lv_obj_set_style_bg_color(b.obj, lv_color_hex(color), 0);
    b.color = color;
  }
  show(b.obj, true);
  if (color != b.color) {
    lv_obj_set_style_bg_color(b.obj, lv_color_hex(color), 0);
    b.color = color;
  }
  lv_opa_t o = opa(alpha);
  if (o != b.opa) {
    lv_obj_set_style_bg_opa(b.obj, o, 0);
    b.opa = o;
  }
  std::int32_t rad = px(radius);
  if (lv_obj_get_style_radius(b.obj, LV_PART_MAIN) != rad) lv_obj_set_style_radius(b.obj, rad, 0);
  place(b.obj, px(r.left), px(r.top), px(r.right) - px(r.left), px(r.bottom) - px(r.top));
}

void put_icon(Icon& i, ui::IconCache& cache, lv_obj_t* parent, const icons::Icon* icon, float x, float y, float size,
              Color color, float alpha = 1.0f) {
  if (icon == nullptr) {
    show(i.obj, false);
    return;
  }
  int side = std::max(1, static_cast<int>(px(size)));
  const icons::IconSet& set = icon_set();
  const lv_image_dsc_t* src = cache.get(*icon, side, set.view_box(), set.stroke());
  if (i.obj == nullptr) {
    i.obj = lv_image_create(parent);
    lv_obj_remove_style_all(i.obj);
    lv_obj_remove_flag(i.obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor_opa(i.obj, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(i.obj, lv_color_hex(color), 0);
    i.color = color;
  }
  show(i.obj, true);
  if (src != i.src) {
    lv_image_set_src(i.obj, src);
    i.src = src;
  }
  if (color != i.color) {
    lv_obj_set_style_image_recolor(i.obj, lv_color_hex(color), 0);
    i.color = color;
  }
  lv_opa_t o = opa(alpha);
  if (lv_obj_get_style_image_opa(i.obj, LV_PART_MAIN) != o) lv_obj_set_style_image_opa(i.obj, o, 0);
  place(i.obj, px(x), px(y), side, side);
}

// An empty, hidden box made now, so that what is made after it lies on top of it.
void make_box(Box& b, lv_obj_t* parent) {
  b.obj = plain(parent);
  lv_obj_set_style_bg_opa(b.obj, LV_OPA_COVER, 0);
  b.opa = LV_OPA_COVER;
  lv_obj_add_flag(b.obj, LV_OBJ_FLAG_HIDDEN);
}

// A box in tile coordinates, from a box in panel coordinates.
Rect local(const Rect& r, const Rect& tile) {
  return {r.left - tile.left, r.top - tile.top, r.right - tile.left, r.bottom - tile.top};
}

}  // namespace

// One tile and the objects it may show; which of them it uses depends on its kind.
struct Native::Tile {
  const model::WidgetSpec* spec = nullptr;
  std::string key;
  Rect box;                  // panel px
  Box root;                  // the tile background; everything else is its child
  Label header, value, unit, line;
  Icon icon;
  Box bar_track, bar_fill;
  std::vector<Box> pills;
  std::vector<Label> pill_labels;
  // the assistant
  lv_obj_t* eyes = nullptr;
  raster::Surface surface;
  lv_image_dsc_t eyes_dsc{};
  raster::IntRect eyes_area;
  bool eyes_drawn = false;
  Label date, clock;
};

Native::Native(ui::Fonts& fonts) : fonts_(fonts) {}

Native::~Native() { clear(); }

void Native::build(lv_obj_t* parent) {
  root_ = plain(parent);
  lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(theme::builtin().day.bg), 0);
}

void Native::clear() {
  for (auto& [id, page] : pages_) {
    for (auto& t : page.tiles) lv_image_cache_drop(&t->eyes_dsc);
    if (page.obj != nullptr) lv_obj_delete(page.obj);
  }
  pages_.clear();
  if (rail_ != nullptr) lv_obj_delete(rail_);
  rail_ = nullptr;
  rail_items_.clear();
  rail_band_ = {};
  link_dot_ = {};
  assistant_ = nullptr;
  shown_.clear();
}

void Native::build_rail(ui::PanelView& view) {
  const model::Profile& pr = view.profile();
  if (pr.rail.position == model::RailPosition::None || pr.rail.size <= 0 || root_ == nullptr) return;
  rail_ = plain(root_);
  lv_obj_set_size(rail_, lv_pct(100), lv_pct(100));
  // The band, the dot and every item's highlight first: the icons and labels go on top of them.
  make_box(rail_band_, rail_);
  make_box(link_dot_, rail_);
  if (template_ == nullptr) return;
  for (const client::panel::RailSlot& slot : client::panel::rail(*template_, pr)) {
    RailItem item;
    item.page = slot.page;
    item.overview = slot.overview;
    make_box(item.active, rail_);
    make_box(item.mark, rail_);
    rail_items_.push_back(std::move(item));
  }
}

void Native::sync_rail(ui::PanelView& view) {
  if (rail_ == nullptr) return;
  const model::Profile& pr = view.profile();
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const ui::Picture& pic = view.picture();
  Text text{fonts_};
  Rect band = pr.rail_box();
  bool across = pr.rail_across();
  put_box(rail_band_, rail_, band, 0, th.day.rail);
  Color dot = view.link() == client::Link::Connected    ? th.day.accent
              : view.link() == client::Link::Connecting ? th.day.muted
                                                        : th.day.critical;
  float cy = across ? (band.top + band.bottom) / 2.0f : 12.0f;
  float cx = across ? 12.0f : band.width() / 2.0f;
  put_box(link_dot_, rail_, {cx - 4.0f, cy - 4.0f, cx + 4.0f, cy + 4.0f}, 4.0f, dot);
  if (template_ == nullptr) return;
  std::vector<client::panel::RailSlot> slots = client::panel::rail(*template_, pr);
  float item = static_cast<float>(pr.rail.item);
  const float icon = 28.0f;
  for (std::size_t i = 0; i < slots.size() && i < rail_items_.size(); ++i) {
    const client::panel::RailSlot& slot = slots[i];
    RailItem& it = rail_items_[i];
    bool active = slot.overview ? pic.overview : !pic.overview && slot.page == pic.page_id;
    Color fg = active ? th.day.text : th.day.muted;
    if (active) {
      put_box(it.active, rail_, slot.box, static_cast<float>(th.shape.radius), th.day.surface2);
      if (across) {
        float mark_left = slot.box.left + (item - 48.0f) / 2.0f;
        float edge = pr.rail.position == model::RailPosition::Top ? band.top : band.bottom - 4.0f;
        put_box(it.mark, rail_, {mark_left, edge, mark_left + 48, edge + 4}, 2, th.day.accent);
      } else {
        float mark_top = slot.box.top + (item - 48.0f) / 2.0f;
        put_box(it.mark, rail_, {0, mark_top, 4, mark_top + 48}, 2, th.day.accent);
      }
    } else {
      show(it.active.obj, false);
      show(it.mark.obj, false);
    }
    put_icon(it.icon, icons_, rail_, icon_set().get(slot.icon), slot.box.left + (slot.box.width() - icon) / 2.0f,
             slot.box.top + item / 5.0f, icon, fg);
    TextStyle st = style(Face::Bold, type.rail_label, Align::Center, type.track_rail, fg);
    text.put(it.label, rail_, text.fit(upper_de(slot.label), slot.box.width() - 8.0f, st),
             slot.box.left + slot.box.width() / 2.0f, slot.box.top + item * 0.8f, st);
  }
}

Native::Page& Native::page(ui::PanelView& view, const model::PageSpec& spec) {
  auto found = pages_.find(spec.id);
  if (found != pages_.end()) return found->second;
  Page& pg = pages_[spec.id];
  pg.obj = plain(root_);
  lv_obj_set_size(pg.obj, lv_pct(100), lv_pct(100));
  if (rail_ != nullptr) lv_obj_move_foreground(rail_);
  for (const model::WidgetSpec& w : spec.widgets) {
    auto t = std::make_unique<Tile>();
    t->spec = &w;
    t->key = model::widget_key(spec.id, w.id);
    t->box = view.profile().rect(w.col, w.row, w.w, w.h);
    pg.tiles.push_back(std::move(t));
  }
  return pg;
}

void Native::sync(ui::PanelView& view, std::int64_t now, std::int64_t wall) {
  if (root_ == nullptr) return;
  const ui::Picture& pic = view.picture();
  if (pic.frame_template != template_ || &view.profile() != profile_) {
    clear();
    template_ = pic.frame_template;
    profile_ = &view.profile();
    build_rail(view);
  }
  sync_rail(view);
  const model::PageSpec* spec = template_ != nullptr && !pic.overview ? template_->page(pic.page_id) : nullptr;
  std::string want = pic.overview ? std::string("overview") : spec != nullptr ? spec->id : std::string();
  Page* shown = spec != nullptr ? &page(view, *spec) : nullptr;
  for (auto& [id, pg] : pages_) show(pg.obj, &pg == shown);
  shown_ = want;
  assistant_ = nullptr;
  if (shown == nullptr) return;
  std::optional<std::string> pressed = view.pressed();
  for (auto& t : shown->tiles) {
    sync_tile(view, *t, pressed, now, wall);
    if (client::panel::opens_assistant(t->spec->kind)) assistant_ = t.get();
  }
}

void Native::eyes(ui::PanelView& view, std::int64_t now) {
  if (assistant_ != nullptr) draw_eyes(view, *assistant_, now);
}

void Native::draw_eyes(ui::PanelView& view, Tile& t, std::int64_t now) {
  client::AssistantController* controller = view.assistant();
  if (controller == nullptr || t.root.obj == nullptr) return;
  const motion::RigRuntime& rig = controller->rig();
  int w = static_cast<int>(std::lround(t.box.width())), h = static_cast<int>(std::lround(t.box.height()));
  if (w <= 0 || h <= 0) return;
  auto started = std::chrono::steady_clock::now();
  raster::TileScale scale = raster::tile_scale(rig.doc(), w, h, 1.0f);
  raster::IntRect area = raster::eyes_bounds(rig, static_cast<float>(w), static_cast<float>(h), scale, now);
  t.surface.transparent = true;
  t.surface.width = std::max(area.width(), 0);
  t.surface.height = std::max(area.height(), 0);
  t.surface.pixels.assign(static_cast<std::size_t>(t.surface.width) * static_cast<std::size_t>(t.surface.height), 0u);
  if (!area.empty()) raster::draw_eyes_only(t.surface, area, rig, static_cast<float>(w), static_cast<float>(h), scale, now);
  if (t.eyes == nullptr) return;
  lv_image_cache_drop(&t.eyes_dsc);
  if (area.empty()) {
    show(t.eyes, false);
  } else {
    t.eyes_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    t.eyes_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    t.eyes_dsc.header.w = static_cast<std::uint16_t>(t.surface.width);
    t.eyes_dsc.header.h = static_cast<std::uint16_t>(t.surface.height);
    t.eyes_dsc.header.stride = static_cast<std::uint16_t>(t.surface.width * 4);
    t.eyes_dsc.data = reinterpret_cast<const std::uint8_t*>(t.surface.pixels.data());
    t.eyes_dsc.data_size = static_cast<std::uint32_t>(t.surface.pixels.size() * 4);
    show(t.eyes, true);
    // Moving the image invalidates where it was and where it is; the new pixels need one more.
    lv_image_set_src(t.eyes, &t.eyes_dsc);
    place(t.eyes, area.left, area.top, area.width(), area.height());
    lv_obj_invalidate(t.eyes);
  }
  t.eyes_area = area;
  t.eyes_drawn = true;
  auto micros = static_cast<std::uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
  ++eye_stats_.frames;
  eye_stats_.micros += micros;
  eye_stats_.max_micros = std::max(eye_stats_.max_micros, micros);
}

void Native::sync_tile(ui::PanelView& view, Tile& t, const std::optional<std::string>& pressed, std::int64_t now,
                       std::int64_t wall) {
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const model::WidgetSpec& w = *t.spec;
  const ui::Picture& pic = view.picture();
  Text text{fonts_};
  Page& pg = pages_[shown_];
  const float pad = static_cast<float>(th.shape.tile_pad);
  const float W = t.box.width(), H = t.box.height();
  bool is_pressed = pressed && *pressed == t.key;
  auto tile_bg = [&](Color bg, float radius, float alpha) {
    Color c = bg;
    if (is_pressed) c = lv_color_to_u32(lv_color_mix(lv_color_hex(bg), lv_color_hex(th.day.bg), kPressMix)) & 0x00FFFFFFu;
    put_box(t.root, pg.obj, t.box, radius, c, alpha);
  };
  // The header: the label at the top left in the tile's secondary ink, the icon at the top right.
  auto header = [&](const std::string& label, const theme::Ink& ink, Color icon_color, float alpha) {
    const float icon = 28.0f;
    TextStyle st = style(Face::Bold, type.label_size(w.w, w.h), Align::Left, type.label_tracking(w.w, w.h), ink.sub, alpha);
    std::string fitted = text.tracked(upper_de(label), W - pad * 2.0f - icon - 8.0f, st);
    text.put(t.header, t.root.obj, fitted, pad, pad + type.label_size(w.w, w.h), st);
    put_icon(t.icon, icons_, t.root.obj, icon_set().for_kind(w.kind, w.option_text("icon")), W - pad - icon, pad, icon, icon_color,
             alpha);
  };
  auto pill = [&](std::size_t i, const Rect& r, const std::string& label, bool active, bool on_amber, float alpha) {
    if (t.pills.size() <= i) {
      t.pills.resize(i + 1);
      t.pill_labels.resize(i + 1);
    }
    const theme::Palette& c = th.day;
    Color bg = active && on_amber ? c.ink : active ? c.accent : on_amber ? c.on_accent : c.surface2;
    Color fg = active && on_amber ? c.accent : active ? c.ink : on_amber ? c.cream : c.text;
    Rect lr = local(r, t.box);
    put_box(t.pills[i], t.root.obj, lr, lr.height() / 2.0f, bg, alpha);
    TextStyle st = style(Face::Bold, type.button, Align::Center, type.track_button, fg, alpha);
    text.put(t.pill_labels[i], t.root.obj, text.fit(upper_de(label), lr.width() - 12.0f, st), lr.left + lr.width() / 2.0f,
             lr.top + lr.height() / 2.0f + 6.0f, st);
  };
  auto hide_pills_from = [&](std::size_t n) {
    for (std::size_t i = n; i < t.pills.size(); ++i) {
      show(t.pills[i].obj, false);
      show(t.pill_labels[i].obj, false);
    }
  };
  const std::string& k = w.kind;

  if (k == "light" || k == "switch") {
    auto found = pic.faces.find(t.key);
    const client::ControlFace* face = found == pic.faces.end() ? nullptr : &found->second;
    bool unavailable = face != nullptr && face->unavailable;
    bool on = face != nullptr && face->on && !unavailable;
    bool dimmer = face != nullptr && face->dimmer;
    theme::Ink ink = on ? th.on_light() : th.off_tile();
    float fade = unavailable ? 0.5f : 1.0f;
    tile_bg(ink.bg, static_cast<float>(th.shape.radius), fade);
    header(w.option_text("label").value_or(w.kind), ink, on ? ink.fg : ink.sub, fade);
    bool large = w.w >= 2 && w.h >= 2, medium = w.w >= 2 && w.h == 1;
    bool show_percent = dimmer && on;
    const char* word = unavailable ? labels::kUnavailable : show_percent ? nullptr : on ? labels::kOn : labels::kOff;
    float value_size = large ? type.value_l : type.value;
    float baseline = large ? 150.0f : medium && dimmer ? H - pad - 28.0f - (on ? 16.0f : 0.0f) : H - pad;
    TextStyle value = style(Face::Semi, value_size, Align::Left, type.track_value, ink.fg, fade);
    if (word == nullptr) {
      std::string number = std::to_string(client::TileBoard::percent(face != nullptr ? face->brightness : 0));
      text.put(t.value, t.root.obj, number, pad, baseline, value);
      text.put(t.unit, t.root.obj, "%", pad + text.measure(number, value) + 2.0f, baseline,
               style(Face::Semi, large ? 28.0f : type.unit, Align::Left, 0, ink.sub, fade));
    } else {
      text.put(t.value, t.root.obj, word, pad, baseline, value);
      show(t.unit.obj, false);
    }
    if (medium && dimmer) {
      TextStyle hint = style(Face::Regular, type.body, Align::Left, 0, ink.sub, fade);
      text.put(t.line, t.root.obj, text.fit(labels::kDimmerHint, W - pad * 2.0f, hint), pad, H - pad - (on ? 16.0f : 0.0f), hint);
    } else {
      show(t.line.obj, false);
    }
    if (medium && dimmer && on) {
      float top = H - pad - 8.0f;
      put_box(t.bar_track, t.root.obj, {pad, top, W - pad, H - pad}, 4, ink.sub, fade * 0.35f);
      float fraction = std::clamp(static_cast<float>(face->brightness) / static_cast<float>(client::kFullBrightness), 0.0f, 1.0f);
      float right = pad + (W - pad * 2.0f) * fraction;
      if (right > pad) put_box(t.bar_fill, t.root.obj, {pad, top, right, H - pad}, 4, ink.fg, fade);
      else show(t.bar_fill.obj, false);
    } else {
      show(t.bar_track.obj, false);
      show(t.bar_fill.obj, false);
    }
    std::size_t pills = 0;
    if (large && dimmer) {
      std::vector<int> presets = client::panel::large_presets(w);
      auto boxes = client::panel::preset_boxes(t.box, static_cast<int>(presets.size()));
      for (std::size_t i = 0; i < boxes.size(); ++i) pill(i, boxes[i], preset_label(presets[i]), preset_active(face, presets[i]), on, fade);
      pills = boxes.size();
    }
    hide_pills_from(pills);
    return;
  }

  if (k == "weather" && !weather::shows_hourly_strip(w.h)) {
    theme::Ink ink = th.tint(w.option_text("tint").value_or("indigo"));
    tile_bg(ink.bg, 16.0f, 1.0f);
    const proto::ForecastReport* report = nullptr;
    for (const auto& r : pic.feed.weather) {
      if (w.entity.single() != nullptr && r.entity_id == *w.entity.single()) report = &r;
    }
    const float wpad = 16.0f;
    put_icon(t.icon, icons_, t.root.obj, icon_set().get(weather::icon(report != nullptr ? report->condition : "")),
             W - wpad - 32.0f, wpad, 32.0f, ink.fg);
    text.put(t.value, t.root.obj, degrees_or_dash(report != nullptr ? report->temperature : std::nullopt), wpad, 96.0f,
             style(Face::Semi, 48, Align::Left, type.track_value, ink.fg));
    std::vector<proto::ForecastSlot> none;
    std::string range = weather::hi_lo(report != nullptr ? report->daily : none, report != nullptr ? report->hourly : none,
                                       weather::today(wall, view.zone()));
    TextStyle st = style(Face::Regular, type.body, Align::Left, 0, ink.sub);
    text.put(t.line, t.root.obj, text.fit(range, W - wpad * 2.0f - 40.0f, st), wpad, H - wpad, st);
    return;
  }

  if (client::panel::opens_assistant(k)) {
    client::AssistantController* controller = view.assistant();
    if (controller == nullptr) {
      tile_bg(th.day.cream, static_cast<float>(th.shape.radius), 1.0f);
      return;
    }
    const motion::RigRuntime& rig = controller->rig();
    int iw = static_cast<int>(std::lround(W)), ih = static_cast<int>(std::lround(H));
    raster::TileScale scale = raster::tile_scale(rig.doc(), iw, ih, 1.0f);
    tile_bg(motion::hex_to_argb(rig.background()) & 0x00FFFFFFu, 16.0f * scale.tile_px, 1.0f);
    if (t.eyes == nullptr) {
      t.eyes = lv_image_create(t.root.obj);
      lv_obj_remove_style_all(t.eyes);
      lv_obj_remove_flag(t.eyes, LV_OBJ_FLAG_CLICKABLE);
    }
    if (!t.eyes_drawn) draw_eyes(view, t, now);
    // the clock and the date, over the eyes
    const motion::HabitatSpec& habitat = rig.doc().habitat;
    float sx = W / habitat.ref_w, sy = H / habitat.ref_h;
    float clock_scale = rig.clock.scale().value(), clock_opacity = rig.clock.opacity().value();
    ClockFace face = clock_face(wall, view.zone());
    if (clock_scale > 0.02f && clock_opacity > 0.02f) {
      if (rig.clock.layout_name() == "small") {
        text.put(t.date, t.root.obj, upper_de(face.date), pad * sx, (pad + type.label) * sy,
                 style(Face::Bold, type.label * sy, Align::Left, type.track_label, th.day.ink, clock_opacity));
      } else {
        show(t.date.obj, false);
      }
      // The clock grows while the assistant sleeps; in steps of an eighth, so the sizes stay few.
      float stepped = std::max(0.125f, std::round(clock_scale * 8.0f) / 8.0f);
      text.put(t.clock, t.root.obj, face.time, habitat.anchor_x * sx, habitat.anchor_y * sy,
               style(Face::Display, habitat.base_px * sy * stepped, Align::Left, 0, th.day.ink, clock_opacity));
    } else {
      show(t.date.obj, false);
      show(t.clock.obj, false);
    }
    return;
  }

  if (k == "scene_bar") {
    theme::Ink ink = th.tint(w.option_text("tint"));
    tile_bg(ink.bg, static_cast<float>(th.shape.radius), 1.0f);
    header(w.option_text("label").value_or(labels::kind_title(w.kind)), ink, ink.sub, 1.0f);
    const std::vector<std::string>& ids = w.entity.ids;
    auto boxes = client::panel::preset_boxes(t.box, static_cast<int>(ids.size()));
    for (std::size_t i = 0; i < boxes.size(); ++i) {
      auto named = pic.feed.scene_names.find(ids[i]);
      std::string name = named != pic.feed.scene_names.end() ? named->second : client::SceneBoard::fallback_name(ids[i]);
      pill(i, boxes[i], name, pic.feed.flashing.count(ids[i]) > 0, false, ids[i].rfind("TODO", 0) == 0 ? 0.5f : 1.0f);
    }
    hide_pills_from(boxes.size());
    return;
  }

  // Every other kind, for now: the placeholder tile.
  theme::Ink ink = th.tint(w.option_text("tint"));
  tile_bg(ink.bg, static_cast<float>(th.shape.radius), 1.0f);
  header(w.option_text("label").value_or(labels::kind_title(w.kind)), ink, ink.sub, 1.0f);
  text.put(t.value, t.root.obj, labels::kUnavailable, pad, H - pad,
           style(Face::Semi, type.value, Align::Left, type.track_value, ink.fg));
}

}  // namespace fz::lv
