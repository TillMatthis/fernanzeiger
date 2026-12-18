#include "fz/lv/native.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <string_view>

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

#include "fz/boards.h"
#include "fz/calendar.h"
#include "fz/time.h"
#include "fz/controls.h"
#include "fz/icons.h"
#include "fz/motion_doc.h"
#include "fz/ui/breadcrumb.h"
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
  if (o == nullptr) return nullptr;  // LVGL OOM — caller must soft-fail
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

// Counts every change the setters below make to an object, so a caller can tell whether a sync
// changed anything (the overview keeps a page's picture while its page stays as it was).
std::uint32_t g_changes = 0;

void show(lv_obj_t* o, bool visible) {
  if (o == nullptr) return;
  bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (visible && hidden) {
    lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    ++g_changes;
  }
  if (!visible && !hidden) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    ++g_changes;
  }
}

void place(lv_obj_t* o, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
  if (lv_obj_get_x(o) != x || lv_obj_get_y(o) != y) {
    lv_obj_set_pos(o, x, y);
    ++g_changes;
  }
  if (lv_obj_get_width(o) != w || lv_obj_get_height(o) != h) {
    lv_obj_set_size(o, w, h);
    ++g_changes;
  }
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
    if (f == nullptr || parent == nullptr) return;
    if (l.obj == nullptr) {
      l.obj = lv_label_create(parent);
      if (l.obj == nullptr) return;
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
    lv_opa_t o = opa(st.alpha);
    if (shape_changed || st.color != l.color || o != l.opa) ++g_changes;
    if (f != l.font) lv_obj_set_style_text_font(l.obj, f, 0);
    if (sp != l.spacing) lv_obj_set_style_text_letter_space(l.obj, sp, 0);
    if (st.color != l.color || l.font == nullptr) lv_obj_set_style_text_color(l.obj, lv_color_hex(st.color), 0);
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
    if (b.obj == nullptr) return;
    lv_obj_set_style_bg_opa(b.obj, LV_OPA_COVER, 0);
    b.opa = LV_OPA_COVER;
    lv_obj_set_style_bg_color(b.obj, lv_color_hex(color), 0);
    b.color = color;
  }
  show(b.obj, true);
  if (color != b.color) {
    lv_obj_set_style_bg_color(b.obj, lv_color_hex(color), 0);
    b.color = color;
    ++g_changes;
  }
  lv_opa_t o = opa(alpha);
  if (o != b.opa) {
    lv_obj_set_style_bg_opa(b.obj, o, 0);
    b.opa = o;
    ++g_changes;
  }
  std::int32_t rad = px(radius);
  if (lv_obj_get_style_radius(b.obj, LV_PART_MAIN) != rad) {
    lv_obj_set_style_radius(b.obj, rad, 0);
    ++g_changes;
  }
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
    if (i.obj == nullptr) return;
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
    ++g_changes;
  }
  if (color != i.color) {
    lv_obj_set_style_image_recolor(i.obj, lv_color_hex(color), 0);
    i.color = color;
    ++g_changes;
  }
  lv_opa_t o = opa(alpha);
  if (lv_obj_get_style_image_opa(i.obj, LV_PART_MAIN) != o) {
    lv_obj_set_style_image_opa(i.obj, o, 0);
    ++g_changes;
  }
  place(i.obj, px(x), px(y), side, side);
}

// A pill (preset, scene, cover button) at `r` in the parent's coordinates, as the canvas draws it.
void put_pill(const Text& text, const theme::Theme& th, const theme::TypeScale& type, Box& b, Label& l, lv_obj_t* parent,
              const Rect& r, const std::string& label, bool active, bool on_amber, float alpha, bool overlay = false) {
  const theme::Palette& c = th.day;
  Color bg = active && on_amber ? c.ink : active ? c.accent : on_amber ? c.on_accent : c.surface2;
  Color fg = active && on_amber ? c.accent : active ? c.ink : on_amber ? c.cream : c.text;
  put_box(b, parent, r, r.height() / 2.0f, bg, alpha);
  TextStyle st = style(Face::Bold, overlay ? type.button_overlay : type.button, Align::Center, type.track_button, fg, alpha);
  text.put(l, parent, text.fit(upper_de(label), r.width() - 12.0f, st), r.left + r.width() / 2.0f, r.top + r.height() / 2.0f + 6.0f,
           st);
}

// A feed pill without a dot (the heating sheet's presets and modes), as the canvas draws it.
void put_feed_pill(const Text& text, const theme::Theme& th, const theme::TypeScale& type, Box& b, Label& l, lv_obj_t* parent,
                   const Rect& r, const std::string& label, bool active) {
  const theme::Palette& c = th.day;
  put_box(b, parent, r, r.height() / 2.0f, active ? c.accent : c.surface2);
  TextStyle st = style(Face::Bold, type.button_overlay, Align::Center, type.track_button, active ? c.ink : c.text);
  text.put(l, parent, text.fit(upper_de(label), r.width() - 16.0f, st), r.left + r.width() / 2.0f, r.top + r.height() / 2.0f + 6.0f,
           st);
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

// ---- pixels for the overview: its pictures and dashed outlines are images we paint once ----

// The signed distance from a pixel centre to a rounded rectangle's edge (negative inside).
float round_distance(float x, float y, const Rect& r, float radius) {
  float hw = r.width() / 2.0f, hh = r.height() / 2.0f;
  radius = std::min(radius, std::min(hw, hh));
  float qx = std::fabs(x - (r.left + hw)) - (hw - radius), qy = std::fabs(y - (r.top + hh)) - (hh - radius);
  float outside = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
  return outside + std::min(std::max(qx, qy), 0.0f) - radius;
}

// The coverage (0..1) of a dashed outline along a rounded rectangle, the walk Painter::dashed_round
// makes, added into `mask` (w × h, the rectangle in the mask's coordinates).
void dashed_round_mask(std::vector<float>& mask, int w, int h, const Rect& r, float radius, float width, float dash, float gap) {
  float rad = std::min(radius, std::min(r.width(), r.height()) / 2.0f);
  std::vector<std::pair<float, float>> pts;
  const int arc_steps = 6;
  auto corner = [&](float cx, float cy, float from) {
    for (int i = 0; i <= arc_steps; ++i) {
      float a = from + static_cast<float>(i) / static_cast<float>(arc_steps) * 1.5707963f;
      pts.emplace_back(cx + rad * std::cos(a), cy + rad * std::sin(a));
    }
  };
  corner(r.right - rad, r.top + rad, -1.5707963f);
  corner(r.right - rad, r.bottom - rad, 0.0f);
  corner(r.left + rad, r.bottom - rad, 1.5707963f);
  corner(r.left + rad, r.top + rad, 3.1415927f);
  pts.push_back(pts.front());
  auto stroke = [&](float ax, float ay, float bx, float by) {
    float half = width / 2.0f;
    int x0 = std::max(0, static_cast<int>(std::floor(std::min(ax, bx) - half - 1.0f)));
    int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max(ax, bx) + half + 1.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(std::min(ay, by) - half - 1.0f)));
    int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max(ay, by) + half + 1.0f)));
    float dx = bx - ax, dy = by - ay, len2 = std::max(dx * dx + dy * dy, 1e-6f);
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        float px_ = static_cast<float>(x) + 0.5f, py_ = static_cast<float>(y) + 0.5f;
        float t = std::clamp(((px_ - ax) * dx + (py_ - ay) * dy) / len2, 0.0f, 1.0f);
        float d = std::hypot(px_ - (ax + dx * t), py_ - (ay + dy * t));
        float cover = std::clamp(half + 0.5f - d, 0.0f, 1.0f);
        float& m = mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
        m = std::max(m, cover);
      }
    }
  };
  bool on = true;
  float left_in_phase = dash;
  for (std::size_t i = 1; i < pts.size(); ++i) {
    float ax = pts[i - 1].first, ay = pts[i - 1].second, bx = pts[i].first, by = pts[i].second;
    float seg = std::hypot(bx - ax, by - ay), at = 0.0f;
    while (at < seg) {
      float step = std::min(left_in_phase, seg - at);
      if (on) {
        float t0 = at / seg, t1 = (at + step) / seg;
        stroke(ax + (bx - ax) * t0, ay + (by - ay) * t0, ax + (bx - ax) * t1, ay + (by - ay) * t1);
      }
      at += step;
      left_in_phase -= step;
      if (left_in_phase <= 1e-3f) {
        on = !on;
        left_in_phase = on ? dash : gap;
      }
    }
  }
}

std::uint32_t blend(std::uint32_t under, Color over, float a) {
  auto ch = [&](int shift) {
    float u = static_cast<float>((under >> shift) & 0xFFu), o = static_cast<float>((over >> shift) & 0xFFu);
    return static_cast<std::uint32_t>(std::lround(u + (o - u) * a)) << shift;
  };
  return (under & 0xFF000000u) | ch(16) | ch(8) | ch(0);
}

// An ARGB8888 picture shown by an lv_image; the pixels belong to it. After painting new pixels, set
// `fresh`; showing it again otherwise touches nothing, so nothing is redrawn.
struct Picture {
  lv_obj_t* obj = nullptr;
  lv_image_dsc_t dsc{};
  std::vector<std::uint32_t> pixels;
  int w = 0, h = 0;
  bool fresh = true;
  void show_at(lv_obj_t* parent, std::int32_t x, std::int32_t y, float alpha) {
    if (obj == nullptr) {
      obj = lv_image_create(parent);
      lv_obj_remove_style_all(obj);
      lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    }
    if (fresh) {
      lv_image_cache_drop(&dsc);
      dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
      dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
      dsc.header.w = static_cast<std::uint16_t>(w);
      dsc.header.h = static_cast<std::uint16_t>(h);
      dsc.header.stride = static_cast<std::uint16_t>(w * 4);
      dsc.data = reinterpret_cast<const std::uint8_t*>(pixels.data());
      dsc.data_size = static_cast<std::uint32_t>(pixels.size() * 4);
      lv_image_set_src(obj, &dsc);
      fresh = false;
      ++g_changes;
    }
    lv_opa_t o = opa(alpha);  // image_opa draws directly, no layer
    if (lv_obj_get_style_image_opa(obj, LV_PART_MAIN) != o) {
      lv_obj_set_style_image_opa(obj, o, 0);
      ++g_changes;
    }
    place(obj, x, y, w, h);
    show(obj, true);
  }
  void drop() {
    if (obj != nullptr) lv_image_cache_drop(&dsc);
  }
};

// A chip: a label in a dashed outline (TODO on a placeholder widget, hidden on an overview card), its
// right edge at `right`, as Painter's draw_chip has it. The outline is painted once.
void put_chip(const Text& text, const theme::Theme& th, const theme::TypeScale& type, Picture& chip, Label& l, lv_obj_t* parent,
              const std::string& label, float right, float top, float alpha) {
  TextStyle st = style(Face::Bold, type.rail_label, Align::Left, type.track_button, th.day.muted, alpha);
  float width = text.measure(label, st) + 16.0f;
  float left = right - width;
  int w = static_cast<int>(std::ceil(width)) + 4;
  if (chip.pixels.empty() || chip.w != w) {
    chip.w = w;
    chip.h = 26;
    std::vector<float> mask(static_cast<std::size_t>(chip.w * chip.h), 0.0f);
    dashed_round_mask(mask, chip.w, chip.h, {2.0f, 2.0f, 2.0f + width, 24.0f}, static_cast<float>(th.shape.radius_sm), 1.5f, 8, 6);
    chip.pixels.resize(mask.size());
    for (std::size_t i = 0; i < mask.size(); ++i) {
      chip.pixels[i] = (static_cast<std::uint32_t>(std::lround(mask[i] * 255.0f)) << 24) | (th.day.muted & 0x00FFFFFFu);
    }
    chip.fresh = true;
  }
  chip.show_at(parent, px(left) - 2, px(top) - 2, alpha);
  text.put(l, parent, label, left + 8.0f, top + 15.0f, st);
}

}  // namespace

struct Native::Overview {
  struct Card {
    std::string page;
    bool hidden = false;
    Rect outer, preview;
    Box box, preview_box;
    Picture picture, chip;
    Label name, chip_label;
    bool ready = false;  // the picture is there
    std::uint64_t content_sig = 0;  // hub-facing content when the picture was taken
  };
  lv_obj_t* layer = nullptr;  // in panel coordinates, like a page
  Label title, caption;
  std::vector<std::unique_ptr<Card>> cards;  // their picture descriptors must not move
  std::size_t next = 0;                      // the next card whose picture to take, while shown
  int wait = 0;                              // ticks to wait first, so the overview is on screen before
  bool shrinking = false;                    // `snap` holds the next card's page, to be made small
  bool refresh = false;                      // one pass after enter; static while browsing
  lv_draw_buf_t* snap = nullptr;             // a page, RGB565 over its background
};

// One tile and the objects it may show; which of them it uses depends on its kind.
struct Native::Tile {
  const model::WidgetSpec* spec = nullptr;
  const model::PageSpec* page = nullptr;
  lv_obj_t* parent = nullptr;  // the page's container
  bool mini = false;           // last synced as a miniature for the overview
  std::string key;
  Rect box;                  // panel px
  Box root;                  // the tile background; everything else is its child
  Label header, value, unit, line;
  Icon icon;
  Box bar_track, bar_fill;
  Picture todo;  // the TODO chip of a placeholder widget
  Label todo_label;
  std::vector<Box> pills;
  std::vector<Label> pill_labels;
  // Rows, events, day headers: as many as the data has. An item's parts are made when first needed (a
  // box made after its item's labels goes just below them); a part a sync leaves untouched is hidden.
  struct Item {
    Box boxes[3];
    Label labels[2];
    unsigned touched = 0;
    void box(int i, lv_obj_t* parent, const Rect& r, float radius, Color color) {
      touched |= 1u << i;
      Box& x = boxes[i];
      bool fresh = x.obj == nullptr;
      put_box(x, parent, r, radius, color);
      if (!fresh) return;
      for (const Label& l : labels) {
        if (l.obj != nullptr) {
          lv_obj_move_to_index(x.obj, lv_obj_get_index(l.obj));
          return;
        }
      }
    }
    Label& label(int i) {
      touched |= 1u << (3 + i);
      return labels[i];
    }
    void hide_untouched() {
      for (int i = 0; i < 3; ++i) {
        if ((touched & (1u << i)) == 0) show(boxes[i].obj, false);
      }
      for (int i = 0; i < 2; ++i) {
        if ((touched & (1u << (3 + i))) == 0) show(labels[i].obj, false);
      }
    }
  };
  std::vector<std::unique_ptr<Item>> items;
  std::size_t used = 0;
  Item& item() {
    if (used == items.size()) items.push_back(std::make_unique<Item>());
    Item& it = *items[used++];
    it.touched = 0;
    return it;
  }
  void hide_unused_items() {
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (i >= used) items[i]->touched = 0;
      items[i]->hide_untouched();
    }
  }
  Box mode_pill;
  Label mode_label, band_label, band_value, title, week_label;
  // the assistant: `front` is on screen, `back` is being painted from `job`
  lv_obj_t* eyes = nullptr;
  raster::Surface front, back;
  raster::EyesFrame job;
  std::atomic<bool> back_ready{false};
  std::uint32_t paint_us = 0;
  bool painting = false;
  lv_image_dsc_t eyes_dsc{};
  raster::IntRect eyes_area;
  bool job_half = false, front_half = false;  // painted at half resolution
  bool eyes_drawn = false;
  Label date, clock;
  Label zz[3];  // the sleeping z
  // the assistant's message: a badge, or a bubble whose text lines are its children (clipped by it)
  Box badge, bubble;
  Label badge_label, bubble_title;
  std::vector<Label> bubble_lines;
};

// A layer over everything with a panel: the details sheet, the takeover.
struct Native::Layer {
  lv_obj_t* layer = nullptr;
  Box backdrop, panel, close;
  Icon close_icon;
  std::vector<Label> labels;
  lv_obj_t* open(lv_obj_t* root) {
    if (layer == nullptr) {
      layer = plain(root);
      lv_obj_set_size(layer, lv_pct(100), lv_pct(100));
    }
    lv_obj_move_foreground(layer);
    show(layer, true);
    return layer;
  }
  Label& label(std::size_t i) {
    if (labels.size() <= i) labels.resize(i + 1);
    return labels[i];
  }
  void hide_labels_from(std::size_t i) {
    for (; i < labels.size(); ++i) show(labels[i].obj, false);
  }
};

// The dimmer sheet over everything: backdrop, panel, close button, title, the slider and the presets.
struct Native::Sheet {
  lv_obj_t* layer = nullptr;  // the whole screen; everything below is its child, in panel coordinates
  Box backdrop, panel, close;
  Icon close_icon;
  Label kind, title, brightness, value, unit, presets, current;
  Box track, fill, fill_end, knob;
  std::vector<Box> pills;
  std::vector<Label> pill_labels;
};

Native::Native(ui::Fonts& fonts)
    : fonts_(fonts),
      sheet_(std::make_unique<Sheet>()),
      overview_(std::make_unique<Overview>()),
      details_(std::make_unique<Layer>()),
      takeover_(std::make_unique<Layer>()) {
  night_spec_.id = "__night";
  model::WidgetSpec w;
  w.id = "assistant";
  w.kind = "assistant";
  night_spec_.widgets.push_back(std::move(w));
}

Native::~Native() { clear(); }

void Native::build(lv_obj_t* parent) {
  root_ = plain(parent);
  lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(theme::builtin().day.bg), 0);
}

void Native::destroy_page_tree(Page& pg) {
  if (worker_ != nullptr) worker_->wait();  // a job may still paint into a tile about to go
  for (auto& t : pg.tiles) {
    if (assistant_ == t.get()) assistant_ = nullptr;
    lv_image_cache_drop(&t->eyes_dsc);
    t->todo.drop();
  }
  if (pg.obj != nullptr) lv_obj_delete(pg.obj);
  pg = Page();
}

void Native::drop_page(const std::string& id) {
  auto it = pages_.find(id);
  if (it == pages_.end()) return;
  destroy_page_tree(it->second);
  pages_.erase(it);
}

void Native::retain_hot(const std::string* keep_id) {
  for (auto it = pages_.begin(); it != pages_.end();) {
    if (keep_id != nullptr && it->first == *keep_id) {
      ++it;
      continue;
    }
    destroy_page_tree(it->second);
    it = pages_.erase(it);
  }
}

void Native::mark_overview_dirty(const std::string& page_id) { overview_dirty_[page_id] = true; }

std::uint64_t Native::page_content_sig(ui::PanelView& view, const model::PageSpec& spec) {
  const ui::Picture& pic = view.picture();
  auto mix = [](std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
  };
  auto mix_str = [&](std::uint64_t h, const std::string& s) {
    for (unsigned char c : s) h = mix(h, c);
    return mix(h, s.size());
  };
  std::uint64_t h = 0xcbf29ce484222325ull;
  h = mix_str(h, spec.id);
  for (const model::WidgetSpec& w : spec.widgets) {
    h = mix_str(h, w.id);
    h = mix_str(h, w.kind);
    std::string key = model::widget_key(spec.id, w.id);
    if (auto it = pic.faces.find(key); it != pic.faces.end()) {
      const client::ControlFace& f = it->second;
      h = mix(h, f.on);
      h = mix(h, static_cast<std::uint64_t>(f.brightness));
      h = mix(h, f.unavailable);
      h = mix_str(h, f.entity_id);
    }
    for (const std::string& id : w.entity.all()) {
      h = mix_str(h, id);
      if (pic.feed.flashing.count(id)) h = mix(h, 1);
      if (auto it = pic.feed.covers.find(id); it != pic.feed.covers.end()) {
        h = mix(h, static_cast<std::uint64_t>(it->second.motion));
        h = mix(h, it->second.position.value_or(-1));
      }
      if (auto it = pic.feed.climates.find(id); it != pic.feed.climates.end()) {
        h = mix_str(h, it->second.mode);
        h = mix(h, it->second.current.value_or(-1));
        h = mix(h, it->second.target.value_or(-1));
        h = mix(h, it->second.unavailable);
      }
      if (auto it = pic.feed.sensors.find(id); it != pic.feed.sensors.end()) {
        h = mix_str(h, it->second.state);
      }
      if (auto it = pic.feed.scene_names.find(id); it != pic.feed.scene_names.end()) h = mix_str(h, it->second);
      if (auto cover = w.option_text("cover")) {
        if (auto it = pic.feed.covers.find(*cover); it != pic.feed.covers.end()) {
          h = mix_str(h, *cover);
          h = mix(h, static_cast<std::uint64_t>(it->second.motion));
          h = mix(h, it->second.position.value_or(-1));
        }
      }
    }
    if (w.kind == "calendar" || w.kind == "weather") {
      if (auto it = pic.feed.week_filters.find(spec.id); it != pic.feed.week_filters.end()) h = mix_str(h, it->second);
      h = mix(h, pic.feed.events.size());
      for (const proto::CalendarEvent& e : pic.feed.events) {
        h = mix_str(h, e.entity_id);
        h = mix_str(h, e.summary);
        h = mix(h, static_cast<std::uint64_t>(e.start_ms));
        h = mix(h, static_cast<std::uint64_t>(e.end_ms));
      }
      h = mix(h, pic.feed.weather.size());
      for (const proto::ForecastReport& r : pic.feed.weather) {
        h = mix_str(h, r.condition);
        h = mix(h, r.temperature.value_or(-999));
      }
    }
  }
  return h;
}

void Native::clear() {
  retain_hot(nullptr);
  if (rail_ != nullptr) lv_obj_delete(rail_);
  rail_ = nullptr;
  if (sheet_->layer != nullptr) lv_obj_delete(sheet_->layer);
  *sheet_ = Sheet();
  for (auto& c : overview_->cards) {
    c->picture.drop();
    c->chip.drop();
  }
  if (overview_->layer != nullptr) lv_obj_delete(overview_->layer);
  if (overview_->snap != nullptr) lv_draw_buf_destroy(overview_->snap);
  *overview_ = Overview();
  for (Layer* l : {details_.get(), takeover_.get()}) {
    if (l->layer != nullptr) lv_obj_delete(l->layer);
    *l = Layer();
  }
  rail_items_.clear();
  rail_band_ = {};
  link_dot_ = {};
  assistant_ = nullptr;
  shown_.clear();
  overview_dirty_.clear();
  fonts_warmed_ = false;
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

void Native::build_page_tree(ui::PanelView& view, const model::PageSpec& spec, Page& pg) {
  pg = Page();
  pg.fresh = true;
  pg.obj = plain(root_);
  if (pg.obj == nullptr) return;
  lv_obj_set_size(pg.obj, lv_pct(100), lv_pct(100));
  show(pg.obj, false);  // shown by sync when it is the page; overview scratch stays hidden
  if (rail_ != nullptr) lv_obj_move_foreground(rail_);
  for (const model::WidgetSpec& w : spec.widgets) {
    auto t = std::make_unique<Tile>();
    t->spec = &w;
    t->page = &spec;
    t->parent = pg.obj;
    t->key = model::widget_key(spec.id, w.id);
    t->box = view.profile().rect(w.col, w.row, w.w, w.h);
    pg.tiles.push_back(std::move(t));
  }
}

Native::Page& Native::page(ui::PanelView& view, const model::PageSpec& spec) {
  auto found = pages_.find(spec.id);
  if (found != pages_.end()) return found->second;
  Page& pg = pages_[spec.id];
  build_page_tree(view, spec, pg);
  return pg;
}

void Native::sync(ui::PanelView& view, std::int64_t now, std::int64_t wall) {
  if (root_ == nullptr) return;
  ui::breadcrumb("native:sync");
  const ui::Picture& pic = view.picture();
  if (pic.frame_template != template_ || &view.profile() != profile_) {
    clear();
    template_ = pic.frame_template;
    profile_ = &view.profile();
    build_rail(view);
  }
  if (!fonts_warmed_ && fonts_.complete()) {
    // ESP: bitmap fonts in flash — prewarm is a no-op. Host: fills the tiny_ttf glyph cache.
    fonts_.prewarm(view.type());
    fonts_warmed_ = true;
  }
  // Asleep at night: black with the assistant in its own space (eyes to the corner, big clock).
  // After sleep_close the pose freezes: no breath, no z. No rail, no other widgets.
  const bool night = pic.night_face;
  if (night != night_shown_) {
    night_shown_ = night;
    lv_obj_set_style_bg_color(root_, lv_color_hex(night ? view.theme().night.bg : view.theme().day.bg), 0);
    show(rail_, !night);
    eyes_force_ = true;  // the tile that shows the eyes now has not seen them move
  }
  if (!night) sync_rail(view);
  const model::PageSpec* spec = night ? &night_spec_
                                      : template_ != nullptr && !pic.overview ? template_->page(pic.page_id) : nullptr;
  std::string want = night ? std::string("__night")
                           : pic.overview ? std::string("overview") : spec != nullptr ? spec->id : std::string();
  // One hot page only: overview keeps none (pictures come from a scratch tree in overview_step).
  Page* shown = nullptr;
  if (spec == nullptr) {
    retain_hot(nullptr);
  } else {
    Page& hot = page(view, *spec);
    if (night && !hot.tiles.empty()) hot.tiles[0]->box = view.night_box();
    retain_hot(&spec->id);
    for (auto& [id, pg] : pages_) show(pg.obj, id == spec->id);
    auto it = pages_.find(spec->id);
    if (it != pages_.end()) shown = &it->second;
  }
  bool entered = pic.overview && shown_ != want;
  shown_ = want;
  wall_offset_ = wall - now;
  ui::breadcrumb("native:overview");
  sync_overview(view, entered);
  ui::breadcrumb("native:tiles");
  assistant_ = nullptr;
  if (shown != nullptr) {
    std::optional<std::string> pressed = view.pressed();
    for (auto& t : shown->tiles) {
      sync_tile(view, *t, pressed, now, wall, false);
      if (client::panel::opens_assistant(t->spec->kind)) assistant_ = t.get();
    }
    // Overview dirtiness: assistant chrome via eyes(); hub-facing content via page_content_sig on
    // the overview tick (so settling LVGL trees on a cold rebuild does not force a resnapshot).
    shown->fresh = false;
  }
  ui::breadcrumb("native:sheets");
  sync_sheet(view);
  sync_details(view);
  sync_takeover(view);
  ui::breadcrumb("native:synced");
}

void Native::sync_sheet(ui::PanelView& view) {
  const ui::Picture& pic = view.picture();
  Sheet& sh = *sheet_;
  const model::PageSpec* page = nullptr;
  const model::WidgetSpec* w = nullptr;
  bool heat = pic.overlay_key && pic.overlay_key->rfind("heat/", 0) == 0;
  if (pic.overlay_key && !heat && template_ != nullptr) w = template_->widget(*pic.overlay_key, &page);
  if (!heat && (w == nullptr || page == nullptr)) {
    show(sh.layer, false);
    return;
  }
  if (sh.layer == nullptr) {
    sh.layer = plain(root_);
    lv_obj_set_size(sh.layer, lv_pct(100), lv_pct(100));
  }
  lv_obj_move_foreground(sh.layer);
  show(sh.layer, true);
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const model::Profile& pr = view.profile();
  Text text{fonts_};
  client::panel::Sheets sheets = client::panel::sheets(pr);
  Rect panel = sheets.overlay;
  float pad = static_cast<float>(th.shape.overlay_pad);
  float radius = static_cast<float>(th.shape.radius);
  // Solid, no blur (design/tokens.json); bg_opa below 255 needs no layer.
  put_box(sh.backdrop, sh.layer, {0, 0, static_cast<float>(pr.width), static_cast<float>(pr.height)}, 0, th.backdrop,
          static_cast<float>(th.backdrop_alpha) / 255.0f);
  put_box(sh.panel, sh.layer, panel, radius, th.day.surface);
  Rect close = sheets.close(panel);
  put_box(sh.close, sh.layer, close, 32.0f, th.day.surface2);
  put_icon(sh.close_icon, icons_, sh.layer, icon_set().get("x"), close.left + 16.0f, close.top + 16.0f, 32.0f, th.day.text);
  // The slider: the track, then the fill below the level, flat at the level and rounded at the bottom
  // like the track, as two plain boxes (a clipping parent would make LVGL draw the slider through a
  // layer, or redraw beyond it).
  auto slider_at = [&](const Rect& slider, float fraction) {
    put_box(sh.track, sh.layer, slider, radius, th.day.surface2);
    if (sh.fill.obj == nullptr) {  // made now, so that they lie over the track and under the knob
      make_box(sh.fill, sh.layer);
      make_box(sh.fill_end, sh.layer);
    }
    float fill_top = slider.bottom - slider.height() * fraction;
    if (fraction <= 0.0f) {
      show(sh.fill.obj, false);
      show(sh.fill_end.obj, false);
    } else if (fill_top <= slider.top + radius) {
      put_box(sh.fill, sh.layer, {slider.left, fill_top, slider.right, slider.bottom}, radius, th.day.accent);
      show(sh.fill_end.obj, false);
    } else {
      float split = std::max(fill_top, slider.bottom - radius);
      if (split > fill_top) put_box(sh.fill, sh.layer, {slider.left, fill_top, slider.right, split}, 0, th.day.accent);
      else show(sh.fill.obj, false);
      put_box(sh.fill_end, sh.layer,
              {slider.left, std::max(fill_top, slider.bottom - 2.0f * radius), slider.right, slider.bottom}, radius, th.day.accent);
    }
    return fill_top;
  };
  std::size_t pills = 0;
  auto pill = [&](const Rect& r, const std::string& label, bool active) {
    if (sh.pills.size() <= pills) {
      sh.pills.resize(pills + 1);
      sh.pill_labels.resize(pills + 1);
    }
    put_feed_pill(text, th, type, sh.pills[pills], sh.pill_labels[pills], sh.layer, r, label, active);
    ++pills;
  };
  auto hide_unused_pills = [&] {
    for (std::size_t i = pills; i < sh.pills.size(); ++i) {
      show(sh.pills[i].obj, false);
      show(sh.pill_labels[i].obj, false);
    }
  };

  if (heat) {
    std::string entity = pic.overlay_key->substr(5);
    const client::ClimateFace* face = nullptr;
    auto it = pic.feed.climates.find(entity);
    if (it != pic.feed.climates.end()) face = &it->second;
    text.put(sh.kind, sh.layer, "HEIZUNG", panel.left + 32.0f, panel.top + 48.0f,
             style(Face::Bold, type.label, Align::Left, type.track_label, th.day.muted));
    TextStyle title = style(Face::Display, 40, Align::Left, 0, th.day.text);
    text.put(sh.title, sh.layer, text.fit(face != nullptr && !face->name.empty() ? face->name : std::string("Zuhause"), 420.0f, title),
             panel.left + 32.0f, panel.top + 96.0f, title);
    int target = face != nullptr && face->target ? *face->target : 200;
    const auto& presets = climate::presets();
    const auto& modes = climate::modes();
    Rect slider = sheets.heat_slider(static_cast<int>(presets.size()));
    slider_at(slider, climate::fraction(target));
    show(sh.knob.obj, false);
    float column = slider.right + 40.0f;
    text.put(sh.brightness, sh.layer, "SOLL", column, slider.top + 18.0f,
             style(Face::Bold, type.label, Align::Left, type.track_label, th.day.muted));
    text.put(sh.value, sh.layer, climate::degrees(target) + "\xC2\xB0", column, slider.top + 120.0f,
             style(Face::Mono, 96, Align::Left, type.track_value, th.day.text));
    show(sh.unit.obj, false);
    show(sh.presets.obj, false);
    std::string current = face != nullptr && face->current ? "Ist " + climate::degrees(*face->current) + "\xC2\xB0"
                                                            : std::string("Ist \xE2\x80\x94");
    text.put(sh.current, sh.layer, current, column, slider.top + 150.0f, style(Face::Regular, type.body, Align::Left, 0, th.day.muted));
    auto preset_boxes = sheets.heat_presets(static_cast<int>(presets.size()));
    for (std::size_t i = 0; i < preset_boxes.size(); ++i) {
      pill(preset_boxes[i], climate::preset_label(presets[i].first, presets[i].second), climate::snap(target) == presets[i].second);
    }
    auto mode_boxes = sheets.heat_modes(static_cast<int>(modes.size()));
    for (std::size_t i = 0; i < mode_boxes.size(); ++i) {
      pill(mode_boxes[i], modes[i].first, face != nullptr && face->mode == modes[i].second);
    }
    hide_unused_pills();
    return;
  }

  auto found = pic.faces.find(*pic.overlay_key);
  const client::ControlFace* face = found == pic.faces.end() ? nullptr : &found->second;
  const char* kind_word = w->kind == "switch" ? labels::kSwitch : labels::kLight;
  text.put(sh.kind, sh.layer, upper_de(page->title + " \xC2\xB7 " + kind_word), panel.left + pad, panel.top + 48.0f,
           style(Face::Bold, type.label, Align::Left, type.track_label, th.day.muted));
  TextStyle title = style(Face::Display, type.title, Align::Left, 0, th.day.text);
  text.put(sh.title, sh.layer, text.fit(w->option_text("label").value_or(w->label()), close.left - panel.left - 48.0f, title),
           panel.left + pad, panel.top + 96.0f, title);
  // the slider, with a knob at the level
  Rect slider = sheets.slider();
  float fraction =
      std::clamp(static_cast<float>(face != nullptr ? face->brightness : 0) / static_cast<float>(client::kFullBrightness), 0.0f, 1.0f);
  float fill_top = slider_at(slider, fraction);
  float knob = std::clamp(fill_top, slider.top + 12.0f, slider.bottom - 12.0f);
  put_box(sh.knob, sh.layer, {slider.left + 40.0f, knob - 4.0f, slider.right - 40.0f, knob + 4.0f}, 4, th.day.ink);
  show(sh.current.obj, false);
  // the level and the presets to the right
  float column = slider.right + 40.0f;
  text.put(sh.brightness, sh.layer, upper_de(labels::kBrightness), column, slider.top + 18.0f,
           style(Face::Bold, type.label, Align::Left, type.track_label, th.day.muted));
  bool unavailable = face != nullptr && face->unavailable;
  std::string number = unavailable ? std::string(labels::kUnavailable)
                                   : std::to_string(client::TileBoard::percent(face != nullptr ? face->brightness : 0));
  TextStyle big = style(Face::Semi, type.value_xl, Align::Left, type.track_value, th.day.text);
  text.put(sh.value, sh.layer, number, column, slider.top + 140.0f, big);
  if (!unavailable) {
    text.put(sh.unit, sh.layer, "%", column + text.measure(number, big) + 8.0f, slider.top + 140.0f,
             style(Face::Semi, type.unit_xl, Align::Left, 0, th.day.muted));
  } else {
    show(sh.unit.obj, false);
  }
  std::vector<int> presets = client::panel::overlay_presets(*w);
  auto boxes = sheets.preset_boxes(static_cast<int>(presets.size()));
  if (!boxes.empty()) {
    text.put(sh.presets, sh.layer, upper_de(labels::kPresets), column, boxes.front().top - 16.0f,
             style(Face::Bold, type.label, Align::Left, type.track_label, th.day.muted));
  } else {
    show(sh.presets.obj, false);
  }
  if (sh.pills.size() < boxes.size()) {
    sh.pills.resize(boxes.size());
    sh.pill_labels.resize(boxes.size());
  }
  for (std::size_t i = 0; i < boxes.size(); ++i) {
    put_pill(text, th, type, sh.pills[i], sh.pill_labels[i], sh.layer, boxes[i], preset_label(presets[i]),
             preset_active(face, presets[i]), false, 1.0f, true);
  }
  pills = boxes.size();
  hide_unused_pills();
}

namespace {

// Up to `max` lines of `text`, split at its line breaks.
std::vector<std::string> lines_of(const std::string& text, int max) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (static_cast<int>(out.size()) < max && start <= text.size()) {
    std::size_t end = text.find('\n', start);
    out.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return out;
}

}  // namespace

void Native::sync_assistant(ui::PanelView& view, Tile& t, std::int64_t now, std::int64_t wall) {
  client::AssistantController* controller = view.assistant();
  if (controller == nullptr || t.mini || t.root.obj == nullptr) return;
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  Text text{fonts_};
  const float W = t.box.width(), H = t.box.height();
  const float pad = static_cast<float>(th.shape.tile_pad);
  const motion::RigRuntime& rig = controller->rig();
  Color ink = rig.night ? th.night.text : th.day.ink;
  // the background follows the mood
  raster::TileScale scale = raster::tile_scale(rig.doc(), static_cast<int>(std::lround(W)), static_cast<int>(std::lround(H)), 1.0f);
  std::uint32_t background = motion::hex_to_argb(rig.background());
  Color bg = background & 0x00FFFFFFu;
  float background_alpha = static_cast<float>((background >> 24) & 0xFFu) / 255.0f;
  std::optional<std::string> pressed = view.pressed();
  if (pressed && *pressed == t.key) bg = lv_color_to_u32(lv_color_mix(lv_color_hex(bg), lv_color_hex(th.day.bg), kPressMix)) & 0x00FFFFFFu;
  put_box(t.root, t.parent, t.box, 16.0f * scale.tile_px, bg, background_alpha);
  // the clock and the date, over the eyes
  const motion::HabitatSpec& habitat = rig.doc().habitat;
  float sx = W / habitat.ref_w, sy = H / habitat.ref_h;
  float clock_scale = rig.clock.scale().value(), clock_opacity = rig.clock.opacity().value();
  if (clock_scale > 0.02f && clock_opacity > 0.02f) {
    ClockFace face = clock_face(wall, view.zone());
    if (rig.clock.layout_name() == "small") {
      text.put(t.date, t.root.obj, upper_de(face.date), pad * sx, (pad + type.label) * sy,
               style(Face::Bold, type.label * sy, Align::Left, type.track_label, ink, clock_opacity));
    } else {
      show(t.date.obj, false);
    }
    // The clock grows while the assistant sleeps; in steps of an eighth, so the sizes stay few.
    float stepped = std::max(0.125f, std::round(clock_scale * 8.0f) / 8.0f);
    text.put(t.clock, t.root.obj, face.time, habitat.anchor_x * sx, habitat.anchor_y * sy,
             style(Face::Display, habitat.base_px * sy * stepped, Align::Left, 0, ink, clock_opacity));
  } else {
    show(t.date.obj, false);
    show(t.clock.obj, false);
  }
  // the sleeping z: three glyphs drifting up and right from the left eye; their size changes by the
  // frame, so it is rounded to even pixels (one font each)
  {
    const motion::SleepZz& spec = rig.doc().sleep_zz;
    int count = std::min(spec.count, 3);
    bool on[3] = {false, false, false};
    if (rig.zz_since() >= 0) {
      raster::TileScale ts = raster::tile_scale(rig.doc(), static_cast<int>(std::lround(W)), static_cast<int>(std::lround(H)), 1.0f);
      float inset = rig.doc().pair.bounds_inset * ts.tile_px;
      float inner_w = std::max(W - 2.0f * inset, 1.0f), inner_h = std::max(H - 2.0f * inset, 1.0f);
      float px_ = inset + rig.pair_x.value() * inner_w, py_ = inset + rig.pair_y.value() * inner_h;
      float pair = std::clamp(rig.pair_scale.value(), 0.05f, 2.5f);
      float left_w = rig.left.w.value() * ts.eye_px * pair;
      float left_edge = px_ - rig.spacing.value() * left_w / 2.0f - left_w / 2.0f;
      float ox = left_edge + spec.anchor_dx * sx, oy = py_ + spec.anchor_dy * sy;
      for (int i = 0; i < count; ++i) {
        std::optional<motion::ZzFrame> f = motion::sleep_zz_frame(spec, rig.zz_since(), now, i);
        if (!f || f->opacity <= 0.01f) continue;
        float size = std::max(2.0f, 2.0f * std::round(f->size * sy / 2.0f));
        text.put(t.zz[i], t.root.obj, "z", ox + f->dx * sx, oy + f->dy * sy,
                 style(Face::Display, size, Align::Left, 0, th.day.ink, f->opacity));
        on[i] = true;
      }
    }
    for (int i = 0; i < 3; ++i) {
      if (!on[i]) {
        show(t.zz[i].obj, false);
        continue;
      }
      // the message lies over the z, as the canvas draws it: a z made after the badge goes below it
      for (lv_obj_t* above : {t.badge.obj, t.bubble.obj}) {
        if (above != nullptr && lv_obj_get_index(t.zz[i].obj) > lv_obj_get_index(above)) {
          lv_obj_move_to_index(t.zz[i].obj, lv_obj_get_index(above));
        }
      }
    }
  }
  sync_message(view, t, now);
}

void Native::sync_message(ui::PanelView& view, Tile& t, std::int64_t now) {
  const theme::Theme& th = view.theme();
  client::AssistantController* controller = view.assistant();
  Text text{fonts_};
  const float W = t.box.width(), H = t.box.height();
  bool badge = false, bubble = false;
  if (controller != nullptr && !t.mini && controller->shown() && controller->shown()->surface != "takeover") {
    const client::ShownMessage& m = *controller->shown();
    if (m.surface == "badge") {
      badge = true;
      std::string label = m.unread > 9 ? "9+" : m.unread > 1 ? std::to_string(m.unread) : "1";
      float cx = W - 28.0f, cy = 28.0f;
      put_box(t.badge, t.root.obj, {cx - 14.0f, cy - 14.0f, cx + 14.0f, cy + 14.0f}, 14.0f, th.day.accent);
      text.put(t.badge_label, t.root.obj, label, cx, cy + 5.0f, style(Face::Bold, 14, Align::Center, 0, th.day.ink));
    } else if (float fraction = client::MessageLayout::bubble_fraction(now - m.started_at); fraction > 0.0f) {
      bubble = true;
      const float inset = 16.0f;
      float bottom = H - inset, top = bottom - (H - inset * 2.0f) * fraction;
      Rect r{W * 0.30f, top, W - inset, bottom};
      put_box(t.bubble, t.root.obj, r, 16, m.priority == proto::MessagePriority::Important ? th.night.accent : th.day.ink);
      // the text in the bubble's coordinates; the bubble clips it while it grows
      float y = 28.0f;
      if (m.title && !m.title->empty()) {
        text.put(t.bubble_title, t.bubble.obj, *m.title, 16.0f, y, style(Face::Semi, 16, Align::Left, 0, th.day.cream));
        y += 22.0f;
      } else {
        show(t.bubble_title.obj, false);
      }
      TextStyle body = style(Face::Regular, 18, Align::Left, 0, th.day.cream);
      std::size_t n = 0;
      for (const std::string& piece : lines_of(m.text, 3)) {
        if (t.bubble_lines.size() <= n) t.bubble_lines.resize(n + 1);
        text.put(t.bubble_lines[n++], t.bubble.obj, text.fit(piece, r.width() - 32.0f, body), 16.0f, y, body);
        y += 24.0f;
        if (y > r.height() - 8.0f) break;
      }
      for (std::size_t i = n; i < t.bubble_lines.size(); ++i) show(t.bubble_lines[i].obj, false);
    }
  }
  if (!badge) {
    show(t.badge.obj, false);
    show(t.badge_label.obj, false);
  }
  if (!bubble) show(t.bubble.obj, false);
}

void Native::sync_details(ui::PanelView& view) {
  const ui::Picture& pic = view.picture();
  Layer& d = *details_;
  const model::PageSpec* page = nullptr;
  const model::WidgetSpec* w = pic.details_key && template_ != nullptr ? template_->widget(*pic.details_key, &page) : nullptr;
  if (w == nullptr || page == nullptr) {
    show(d.layer, false);
    return;
  }
  lv_obj_t* layer = d.open(root_);
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const model::Profile& pr = view.profile();
  Text text{fonts_};
  client::panel::Sheets sheets = client::panel::sheets(pr);
  Rect panel = sheets.details;
  put_box(d.backdrop, layer, {0, 0, static_cast<float>(pr.width), static_cast<float>(pr.height)}, 0, th.backdrop,
          static_cast<float>(th.backdrop_alpha) / 255.0f);
  put_box(d.panel, layer, panel, static_cast<float>(th.shape.radius), th.day.surface);
  Rect close = sheets.close(panel);
  put_box(d.close, layer, close, 32.0f, th.day.surface2);
  put_icon(d.close_icon, icons_, layer, icon_set().get("x"), close.left + 16.0f, close.top + 16.0f, 32.0f, th.day.text);
  text.put(d.label(0), layer, upper_de(page->title), panel.left + 32.0f, panel.top + 48.0f,
           style(Face::Bold, type.label, Align::Left, type.track_label, th.day.muted));
  const client::SensorFace* reported =
      (w->kind == "sensor" || w->kind == "binary_sensor") && w->entity.single() != nullptr ? pic.feed.sensor(*w->entity.single()) : nullptr;
  text.put(d.label(1), layer, w->option_text("label").value_or(reported != nullptr && !reported->name.empty() ? reported->name : w->label()),
           panel.left + 32.0f, panel.top + 100.0f, style(Face::Display, type.title, Align::Left, 0, th.day.text));
  auto found = pic.faces.find(*pic.details_key);
  const client::ControlFace* face = found == pic.faces.end() ? nullptr : &found->second;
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
      lines.push_back(std::string(labels::kBrightness) + ": " + std::to_string(client::TileBoard::percent(face->brightness)) + " %");
    }
  }
  if (w->kind == "sensor" || w->kind == "binary_sensor") {
    client::SensorReading reading = client::sensor::reading(reported, w->option_text("unit"), w->option_int("decimals"));
    for (const std::string& line : client::sensor::detail_lines(reported, reading)) lines.push_back(line);
  }
  if (w->kind == "climate") {
    const client::ClimateFace* c = nullptr;
    if (w->entity.single() != nullptr) {
      auto it = pic.feed.climates.find(*w->entity.single());
      if (it != pic.feed.climates.end()) c = &it->second;
    }
    std::string dash = labels::kUnavailable;
    lines.push_back(std::string(labels::kMode) + ": " + (c != nullptr ? climate::mode_label(c->mode) : dash));
    lines.push_back(std::string(labels::kTarget) + ": " + (c != nullptr && c->target ? climate::fixed(*c->target) + "\xC2\xB0" : dash));
    lines.push_back(std::string(labels::kCurrent) + ": " + (c != nullptr ? degrees_or_dash(c->current) : dash));
  }
  TextStyle st = style(Face::Semi, type.name, Align::Left, 0, th.day.text);
  float y = panel.top + 160.0f;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    text.put(d.label(2 + i), layer, text.fit(lines[i], panel.width() - 64.0f, st), panel.left + 32.0f, y, st);
    y += 40.0f;
  }
  d.hide_labels_from(2 + lines.size());
}

void Native::sync_takeover(ui::PanelView& view) {
  Layer& k = *takeover_;
  const std::optional<proto::MessageShow>& m = view.takeover();
  if (!m) {
    show(k.layer, false);
    return;
  }
  lv_obj_t* layer = k.open(root_);
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const model::Profile& pr = view.profile();
  Text text{fonts_};
  float w = static_cast<float>(pr.width), h = static_cast<float>(pr.height);
  put_box(k.backdrop, layer, {0, 0, w, h}, 0, th.day.bg, 224.0f / 255.0f);
  const float pad = 48.0f;
  Rect card{pad, h * 0.22f, w - pad, h * 0.78f};
  put_box(k.panel, layer, card, 24, th.day.critical);
  float left = card.left + pad * 0.6f, y = card.top + pad;
  if (m->title && !m->title->empty()) {
    text.put(k.label(0), layer, *m->title, left, y, style(Face::Semi, 28, Align::Left, 0, th.day.cream));
    y += 28.0f * 1.4f;
  } else {
    show(k.label(0).obj, false);
  }
  text.put(k.label(1), layer, upper_de(labels::kTapToClose), left, card.bottom - pad * 0.4f,
           style(Face::Bold, type.button, Align::Left, type.track_button, th.day.cream));
  TextStyle body = style(Face::Regular, 22, Align::Left, 0, th.day.cream);
  std::vector<std::string> lines = lines_of(m->text, 6);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    text.put(k.label(2 + i), layer, text.fit(lines[i], card.width() - pad * 1.2f, body), left, y, body);
    y += 22.0f * 1.3f;
  }
  k.hide_labels_from(2 + lines.size());
}

void Native::sync_overview(ui::PanelView& view, bool entered) {
  Overview& ov = *overview_;
  const ui::Picture& pic = view.picture();
  if (!pic.overview || template_ == nullptr) {
    show(ov.layer, false);
    return;
  }
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const model::Profile& pr = view.profile();
  Text text{fonts_};
  if (ov.layer == nullptr) {
    ov.layer = plain(root_);
    lv_obj_set_size(ov.layer, lv_pct(100), lv_pct(100));
    if (rail_ != nullptr) lv_obj_move_foreground(rail_);
    for (const client::panel::OverviewCard& card : client::panel::overview_cards(template_->pages, pr)) {
      auto c = std::make_unique<Overview::Card>();
      c->page = card.page->id;
      c->hidden = card.page->hidden;
      c->outer = card.outer;
      c->preview = card.preview;
      make_box(c->box, ov.layer);
      make_box(c->preview_box, ov.layer);
      ov.cards.push_back(std::move(c));
    }
  }
  show(ov.layer, true);
  if (entered) {
    // Alles is a static card layout: one snapshot refresh pass after enter, then hold pictures
    // while browsing (no live mini-page remints on hub chatter).
    ov.next = 0;
    ov.wait = 2;
    ov.shrinking = false;
    ov.refresh = true;
  }
  float content_x = static_cast<float>(pr.cell_x(0));
  float content_r = content_x + static_cast<float>(pr.span(pr.grid.cols));
  float top = pr.content().top + static_cast<float>(pr.margin.y);
  text.put(ov.title, ov.layer, labels::kOverview, content_x, top + 48.0f, style(Face::Display, type.title, Align::Left, 0, th.day.text));
  int hidden = static_cast<int>(
      std::count_if(template_->pages.begin(), template_->pages.end(), [](const model::PageSpec& pg) { return pg.hidden; }));
  text.put(ov.caption, ov.layer, labels::overview_caption(static_cast<int>(template_->pages.size()), hidden), content_r, top + 44.0f,
           style(Face::Regular, type.body, Align::Right, 0, th.day.muted));
  float radius = static_cast<float>(th.shape.radius), radius_sm = static_cast<float>(th.shape.radius_sm);
  std::optional<std::string> pressed = view.pressed();
  for (auto& cp : ov.cards) {
    Overview::Card& c = *cp;
    const model::PageSpec* page = template_->page(c.page);
    if (page == nullptr) continue;
    float alpha = c.hidden ? 0.55f : 1.0f;
    Color outer = th.day.surface;
    if (pressed && *pressed == "overview/" + c.page) {
      outer = lv_color_to_u32(lv_color_mix(lv_color_hex(outer), lv_color_hex(th.day.bg), kPressMix)) & 0x00FFFFFFu;
    }
    put_box(c.box, ov.layer, c.outer, radius, outer, alpha);
    if (c.ready) show(c.preview_box.obj, false);
    else put_box(c.preview_box, ov.layer, c.preview, radius_sm, th.day.bg, alpha);
    float name_top = c.preview.bottom + 8.0f;
    TextStyle name = style(Face::Semi, type.overview_name, Align::Left, 0, th.day.text, alpha);
    // A hidden page's chip sits at the right of its name. A narrow card has no room for both: the
    // name gets the width, and the dashed preview and the faded card say "hidden".
    bool chip = c.hidden && c.outer.width() >= 200.0f;
    float name_max = c.hidden && !chip ? c.outer.width() - 24.0f : c.outer.width() * 0.62f;
    text.put(c.name, ov.layer, text.fit(page->title, name_max, name), c.outer.left + 12.0f, name_top + 18.0f, name);
    if (chip) {
      put_chip(text, th, type, c.chip, c.chip_label, ov.layer, upper_de(labels::kHidden), c.outer.right - 12.0f, name_top, alpha);
    } else {
      show(c.chip.obj, false);
      show(c.chip_label.obj, false);
    }
  }
}

void Native::overview_step(ui::PanelView& view, std::int64_t now) {
  Overview& ov = *overview_;
  if (!view.picture().overview || ov.layer == nullptr || template_ == nullptr) return;
  if (ov.wait > 0) {
    --ov.wait;
    return;
  }
  if (ov.shrinking) {
    overview_shrink(view);
    return;
  }
  const theme::Theme& th = view.theme();
  // One scratch page tree at a time → RGB565 snapshot in PSRAM → tear down. Never keeps N live
  // mini-pages under Alles. Only runs during the post-enter refresh pass.
  if (!ov.refresh) return;
  while (ov.next < ov.cards.size()) {
    Overview::Card& c = *ov.cards[ov.next];
    const model::PageSpec* spec = template_->page(c.page);
    if (spec == nullptr) {
      ++ov.next;
      continue;
    }
    std::uint64_t sig = page_content_sig(view, *spec);
    auto dirty = overview_dirty_.find(c.page);
    bool marked = dirty != overview_dirty_.end() && dirty->second;
    if (c.ready && !marked && sig == c.content_sig) {
      ++ov.next;
      ++overview_stats_.kept;
      continue;
    }
    auto started = std::chrono::steady_clock::now();
    ui::breadcrumb("overview:sync-tiles");
    Page scratch;
    build_page_tree(view, *spec, scratch);
    for (auto& t : scratch.tiles) sync_tile(view, *t, std::nullopt, now, now + wall_offset_, true);
    // RGB565 over the page background: half the bytes of ARGB, and nothing to blend when made small.
    lv_obj_set_style_bg_color(scratch.obj, lv_color_hex(th.day.bg), 0);
    lv_obj_set_style_bg_opa(scratch.obj, LV_OPA_COVER, 0);
    if (ov.snap == nullptr) ov.snap = lv_snapshot_create_draw_buf(scratch.obj, LV_COLOR_FORMAT_RGB565);
    ui::breadcrumb("overview:snapshot");
    bool taken =
        ov.snap != nullptr && lv_snapshot_take_to_draw_buf(scratch.obj, LV_COLOR_FORMAT_RGB565, ov.snap) == LV_RESULT_OK;
    destroy_page_tree(scratch);
#if defined(ESP_PLATFORM)
    if (!taken) {
      ESP_LOGW("fz_lv", "overview snapshot failed for %s (internal free %u KB)", c.page.c_str(),
               static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
#endif
    overview_stats_.snapshots.add(started);
    if (!taken) {
      ++ov.next;
      return;
    }
    overview_dirty_[c.page] = false;
    c.content_sig = sig;
    ov.shrinking = true;
    return;
  }
  ov.refresh = false;
}

void Native::overview_shrink(ui::PanelView& view) {
  Overview& ov = *overview_;
  ov.shrinking = false;
  if (ov.next >= ov.cards.size() || ov.snap == nullptr) {
    ov.refresh = false;
    return;
  }
  Overview::Card& c = *ov.cards[ov.next++];
  ui::breadcrumb("overview:shrink");
  auto started = std::chrono::steady_clock::now();
  const theme::Theme& th = view.theme();
  const model::Profile& pr = view.profile();
  // Each preview pixel is the mean of the page pixels it covers; the content's top left at the
  // preview's, as the canvas scales it.
  float content_x = static_cast<float>(pr.cell_x(0)), content_y = static_cast<float>(pr.cell_y(0));
  float content_w = static_cast<float>(pr.span(pr.grid.cols)), content_h = static_cast<float>(pr.span(pr.grid.rows));
  float scale = std::min(c.preview.width() / content_w, c.preview.height() / content_h);
  Picture& out = c.picture;
  out.w = static_cast<int>(std::lround(c.preview.width()));
  out.h = static_cast<int>(std::lround(c.preview.height()));
  out.pixels.assign(static_cast<std::size_t>(out.w) * static_cast<std::size_t>(out.h), 0u);
  const lv_draw_buf_t* buf = ov.snap;
  int sw = static_cast<int>(buf->header.w), sh = static_cast<int>(buf->header.h);
  auto range = [&](int d, float origin, float extent, int limit) {
    int a = static_cast<int>(std::floor(origin + static_cast<float>(d) / scale));
    int b = static_cast<int>(std::floor(origin + static_cast<float>(d + 1) / scale));
    int end = std::min(static_cast<int>(std::floor(origin + extent)), limit);
    return std::make_pair(std::min(a, end), std::min(std::max(b, a + 1), end));
  };
  std::vector<std::pair<int, int>> columns(static_cast<std::size_t>(out.w));
  for (int dx = 0; dx < out.w; ++dx) columns[static_cast<std::size_t>(dx)] = range(dx, content_x, content_w, sw);
  Color bg = th.day.bg;
  Rect preview{0, 0, c.preview.width(), c.preview.height()};
  float radius_sm = static_cast<float>(th.shape.radius_sm);
  int corner = static_cast<int>(std::ceil(radius_sm)) + 1;
  for (int dy = 0; dy < out.h; ++dy) {
    auto [y0, y1] = range(dy, content_y, content_h, sh);
    bool corner_row = dy < corner || dy >= out.h - corner;
    std::uint32_t* row_out = &out.pixels[static_cast<std::size_t>(dy) * static_cast<std::size_t>(out.w)];
    for (int dx = 0; dx < out.w; ++dx) {
      auto [x0, x1] = columns[static_cast<std::size_t>(dx)];
      std::uint32_t r = 0, g = 0, b = 0, n = 0;
      for (int y = y0; y < y1; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(buf->data + static_cast<std::size_t>(y) * buf->header.stride);
        for (int x = x0; x < x1; ++x) {
          std::uint16_t p = row[x];
          r += p >> 11;
          g += (p >> 5) & 0x3Fu;
          b += p & 0x1Fu;
        }
        n += static_cast<std::uint32_t>(x1 - x0);
      }
      std::uint32_t colour = n == 0 ? (bg & 0x00FFFFFFu)
                                    : ((r * 255u / (31u * n)) << 16) | ((g * 255u / (63u * n)) << 8) | (b * 255u / (31u * n));
      std::uint32_t alpha = 255;
      if (corner_row && (dx < corner || dx >= out.w - corner)) {  // the rounded corners
        float cover = std::clamp(
            0.5f - round_distance(static_cast<float>(dx) + 0.5f, static_cast<float>(dy) + 0.5f, preview, radius_sm), 0.0f, 1.0f);
        alpha = static_cast<std::uint32_t>(std::lround(cover * 255.0f));
      }
      row_out[dx] = (alpha << 24) | colour;
    }
  }
  if (c.hidden) {  // a hidden page's preview has a dashed outline
    std::vector<float> mask(out.pixels.size(), 0.0f);
    dashed_round_mask(mask, out.w, out.h, preview, radius_sm, 2, 8, 6);
    for (std::size_t i = 0; i < mask.size(); ++i) {
      if (mask[i] > 0.0f) out.pixels[i] = blend(out.pixels[i], th.day.muted, mask[i]) | 0xFF000000u;
    }
  }
  c.ready = true;
  out.fresh = true;
  out.show_at(ov.layer, px(c.preview.left), px(c.preview.top), c.hidden ? 0.55f : 1.0f);
  show(c.preview_box.obj, false);
  overview_stats_.shrinks.add(started);
  if (ov.next >= ov.cards.size()) ov.refresh = false;
}

int Native::sleeping_z_shown() const {
  if (assistant_ == nullptr) return 0;
  int n = 0;
  for (const Label& z : assistant_->zz) {
    if (z.obj != nullptr && !lv_obj_has_flag(z.obj, LV_OBJ_FLAG_HIDDEN)) ++n;
  }
  return n;
}

void Native::eyes(ui::PanelView& view, std::int64_t now, bool moving) {
  ui::breadcrumb("native:overview-step");
  overview_step(view, now);
  ui::breadcrumb("native:assistant");
  // the rig moves the background, the clock and the message as well as the eyes; unchanged is free
  if (assistant_ != nullptr) {
    std::uint32_t before = g_changes;
    sync_assistant(view, *assistant_, now, now + wall_offset_);
    bool paint = moving || eyes_force_;
    ui::breadcrumb("native:draw-eyes");
    draw_eyes(view, *assistant_, now, paint);
    if (paint && assistant_->painting) eyes_force_ = false;
    // Live assistant chrome is not in the overview miniature; any change dirties that page's picture.
    if (g_changes != before && assistant_->page != nullptr) mark_overview_dirty(assistant_->page->id);
  }
}

void Native::draw_eyes(ui::PanelView& view, Tile& t, std::int64_t now, bool paint) {
  client::AssistantController* controller = view.assistant();
  if (controller == nullptr || t.root.obj == nullptr) return;
  // a picture painted since the last tick goes on screen
  if (t.painting && t.back_ready.load(std::memory_order_acquire)) {
    std::swap(t.front, t.back);
    t.eyes_area = t.job.area;
    t.front_half = t.job_half;
    t.painting = false;
    t.back_ready.store(false, std::memory_order_relaxed);
    ++eye_stats_.frames;
    eye_stats_.micros += t.paint_us;
    eye_stats_.max_micros = std::max(eye_stats_.max_micros, t.paint_us);
    show_eyes(t);
  }
  if (!paint || t.painting) return;
  // the next one: the shapes from the rig here (cheap), the pixels by the worker (the expensive part)
  const motion::RigRuntime& rig = controller->rig();
  int w = static_cast<int>(std::lround(t.box.width())), h = static_cast<int>(std::lround(t.box.height()));
  if (w <= 0 || h <= 0) return;
  t.job = raster::eyes_frame(rig, static_cast<float>(w), static_cast<float>(h), raster::tile_scale(rig.doc(), w, h, 1.0f), now);
  t.job_half = eyes_half_;
  if (eyes_half_) t.job = raster::scaled(t.job, 0.5f);
  t.painting = true;
  Tile* tile = &t;
  auto job = [tile] {
    auto started = std::chrono::steady_clock::now();
    raster::Surface& back = tile->back;
    back.transparent = true;
    back.width = std::max(tile->job.area.width(), 0);
    back.height = std::max(tile->job.area.height(), 0);
    back.pixels.assign(static_cast<std::size_t>(back.width) * static_cast<std::size_t>(back.height), 0u);
    if (!tile->job.area.empty()) raster::paint_eyes(back, tile->job);
    tile->paint_us = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
    tile->back_ready.store(true, std::memory_order_release);
  };
  if (worker_ == nullptr) {
    job();
    draw_eyes(view, t, now, false);  // show it now
  } else if (!worker_->post(job)) {
    t.painting = false;  // the worker is busy with another tile's picture; try again next tick
  }
}

void Native::show_eyes(Tile& t) {
  if (t.eyes == nullptr) return;
  const raster::IntRect& area = t.eyes_area;
  lv_image_cache_drop(&t.eyes_dsc);
  if (area.empty()) {
    show(t.eyes, false);
  } else {
    t.eyes_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    t.eyes_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    t.eyes_dsc.header.w = static_cast<std::uint16_t>(t.front.width);
    t.eyes_dsc.header.h = static_cast<std::uint16_t>(t.front.height);
    t.eyes_dsc.header.stride = static_cast<std::uint16_t>(t.front.width * 4);
    t.eyes_dsc.data = reinterpret_cast<const std::uint8_t*>(t.front.pixels.data());
    t.eyes_dsc.data_size = static_cast<std::uint32_t>(t.front.pixels.size() * 4);
    show(t.eyes, true);
    // Moving the image invalidates where it was and where it is; the new pixels need one more.
    lv_image_set_src(t.eyes, &t.eyes_dsc);
    int k = t.front_half ? 2 : 1;
    lv_image_set_inner_align(t.eyes, t.front_half ? LV_IMAGE_ALIGN_STRETCH : LV_IMAGE_ALIGN_DEFAULT);
    place(t.eyes, area.left * k, area.top * k, area.width() * k, area.height() * k);
    lv_obj_invalidate(t.eyes);
  }
  t.eyes_drawn = true;
}

void Native::sync_tile(ui::PanelView& view, Tile& t, const std::optional<std::string>& pressed, std::int64_t now,
                       std::int64_t wall, bool miniature) {
  const theme::Theme& th = view.theme();
  const theme::TypeScale& type = view.type();
  const model::WidgetSpec& w = *t.spec;
  const ui::Picture& pic = view.picture();
  Text text{fonts_};
  t.used = 0;
  struct ItemsDone {
    Tile& t;
    ~ItemsDone() { t.hide_unused_items(); }
  } items_done{t};
  const float pad = static_cast<float>(th.shape.tile_pad);
  const float W = t.box.width(), H = t.box.height();
  bool is_pressed = pressed && *pressed == t.key;
  auto tile_bg = [&](Color bg, float radius, float alpha) {
    Color c = bg;
    if (is_pressed) c = lv_color_to_u32(lv_color_mix(lv_color_hex(bg), lv_color_hex(th.day.bg), kPressMix)) & 0x00FFFFFFu;
    put_box(t.root, t.parent, t.box, radius, c, alpha);
  };
  // The header: the label at the top left in the tile's secondary ink, the icon at the top right.
  auto header = [&](const std::string& label, const theme::Ink& ink, Color icon_color, float alpha,
                    const icons::Icon* shape = nullptr) {
    const float icon = 28.0f;
    TextStyle st = style(Face::Bold, type.label_size(w.w, w.h), Align::Left, type.label_tracking(w.w, w.h), ink.sub, alpha);
    std::string fitted = text.tracked(upper_de(label), W - pad * 2.0f - icon - 8.0f, st);
    text.put(t.header, t.root.obj, fitted, pad, pad + type.label_size(w.w, w.h), st);
    if (shape == nullptr) shape = icon_set().for_kind(w.kind, w.option_text("icon"));
    put_icon(t.icon, icons_, t.root.obj, shape, W - pad - icon, pad, icon, icon_color, alpha);
    if (w.placeholder()) put_chip(text, th, type, t.todo, t.todo_label, t.root.obj, labels::kTodo, W - pad, 52.0f, alpha);
  };
  auto pill = [&](std::size_t i, const Rect& r, const std::string& label, bool active, bool on_amber, float alpha) {
    if (t.pills.size() <= i) {
      t.pills.resize(i + 1);
      t.pill_labels.resize(i + 1);
    }
    put_pill(text, th, type, t.pills[i], t.pill_labels[i], t.root.obj, local(r, t.box), label, active, on_amber, alpha);
  };
  auto hide_pills_from = [&](std::size_t n) {
    for (std::size_t i = n; i < t.pills.size(); ++i) {
      show(t.pills[i].obj, false);
      show(t.pill_labels[i].obj, false);
    }
  };
  const std::string& k = w.kind;

  if (k == "light" || k == "switch" || k == "room") {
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

  if (k == "weather" && weather::shows_hourly_strip(w.h)) {
    theme::Ink ink = th.tint(w.option_text("tint").value_or("indigo"));
    tile_bg(ink.bg, 16.0f, 1.0f);
    const proto::ForecastReport* report = nullptr;
    for (const auto& r : pic.feed.weather) {
      if (w.entity.single() != nullptr && r.entity_id == *w.entity.single()) report = &r;
    }
    const float wpad = 16.0f;
    text.put(t.header, t.root.obj, upper_de(w.option_text("label").value_or("Wetter")), wpad, 30.0f,
             style(Face::Bold, type.label_size(w.w, w.h), Align::Left, type.label_tracking(w.w, w.h), ink.sub));
    put_icon(t.icon, icons_, t.root.obj, icon_set().get(weather::icon(report != nullptr ? report->condition : "")),
             W - wpad - 32.0f, wpad, 32.0f, ink.fg);
    bool large = w.h >= 2;
    text.put(t.value, t.root.obj, degrees_or_dash(report != nullptr ? report->temperature : std::nullopt), wpad,
             large ? 110.0f : H * 0.62f, style(Face::Semi, large ? 56.0f : 40.0f, Align::Left, type.track_value, ink.fg));
    std::optional<std::string> climate_id = w.option_text("climate");
    std::optional<Rect> band;
    if (climate_id && w.h >= 2) band = local(client::panel::climate_band(t.box), t.box);
    float line_bottom = band ? band->top : H;
    if (large) {
      int hour = time::civil_from_ms(wall, view.zone()).hour;
      std::vector<proto::ForecastSlot> none;
      std::string line = weather::line(report != nullptr ? report->condition : "", report != nullptr ? report->hourly : none, hour);
      TextStyle st = style(Face::Regular, type.body, Align::Left, 0, ink.sub);
      text.put(t.line, t.root.obj, text.fit(line, W - wpad * 2.0f, st), wpad, 140.0f, st);
    } else {
      show(t.line.obj, false);
    }
    std::size_t count = report != nullptr && w.w >= 2 ? std::min<std::size_t>(3, report->daily.size()) : 0;
    if (count > 0) {
      float row_top = std::max(line_bottom - 56.0f, 150.0f);
      float col = (W - wpad * 2.0f) / static_cast<float>(count);
      for (std::size_t i = 0; i < count; ++i) {
        const proto::ForecastSlot& day = report->daily[i];
        float x = wpad + static_cast<float>(i) * col;
        Tile::Item& it = t.item();
        text.put(it.label(0), t.root.obj, upper_de(weather::weekday(weather::date_of(day.at).value_or(""))), x, row_top + 16.0f,
                 style(Face::Bold, type.label, Align::Left, type.track_button, ink.sub));
        text.put(it.label(1), t.root.obj, degrees_or_dash(day.temperature), x, row_top + 42.0f, style(Face::Semi, type.unit, Align::Left, 0, ink.fg));
      }
    }
    if (band && climate_id) {
      auto it = pic.feed.climates.find(*climate_id);
      const client::ClimateFace* face = it == pic.feed.climates.end() ? nullptr : &it->second;
      text.put(t.band_label, t.root.obj, climate::kIndoor, band->left + 16.0f, band->top + 38.0f,
               style(Face::Regular, type.body, Align::Left, 0, th.day.muted));
      bool heating = face != nullptr && climate::heating(face->action);
      std::optional<std::string> mode;
      if (face != nullptr) mode = face->mode;
      text.put(t.band_value, t.root.obj, climate::indoor_value(face != nullptr ? face->current : std::nullopt, mode),
               band->left + 92.0f, band->top + 40.0f, style(Face::Mono, 22, Align::Left, 0, heating ? th.day.accent : th.day.text));
    } else {
      show(t.band_label.obj, false);
      show(t.band_value.obj, false);
    }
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
    if (controller == nullptr || miniature) {  // a miniature has no eyes, as the canvas draws it
      tile_bg(th.day.cream, static_cast<float>(th.shape.radius), 1.0f);
      show(t.eyes, false);
      show(t.date.obj, false);
      show(t.clock.obj, false);
      t.mini = miniature;
      sync_message(view, t, now);
      return;
    }
    if (t.mini) {  // back from a miniature: the eyes as they were
      t.mini = false;
      show_eyes(t);
    }
    const motion::RigRuntime& rig = controller->rig();
    int iw = static_cast<int>(std::lround(W)), ih = static_cast<int>(std::lround(H));
    raster::TileScale scale = raster::tile_scale(rig.doc(), iw, ih, 1.0f);
    std::uint32_t background = motion::hex_to_argb(rig.background());
    float background_alpha = static_cast<float>((background >> 24) & 0xFFu) / 255.0f;
    tile_bg(background & 0x00FFFFFFu, 16.0f * scale.tile_px, background_alpha);
    if (t.eyes == nullptr) {  // made before the clock and the date, so they lie over the eyes
      t.eyes = lv_image_create(t.root.obj);
      lv_obj_remove_style_all(t.eyes);
      lv_obj_remove_flag(t.eyes, LV_OBJ_FLAG_CLICKABLE);
    }
    if (!t.eyes_drawn) draw_eyes(view, t, now, true);
    sync_assistant(view, t, now, wall);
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

  if (k == "scene") {
    bool flash = w.entity.single() != nullptr && pic.feed.flashing.count(*w.entity.single()) > 0;
    theme::Ink ink = flash ? th.on_light() : th.tint(w.option_text("tint"));
    tile_bg(ink.bg, static_cast<float>(th.shape.radius), 1.0f);
    header(labels::kScene, ink, ink.sub, 1.0f);
    float max = W - pad * 2.0f;
    TextStyle st = style(Face::Semi, 20, Align::Left, 0, ink.fg);
    std::vector<std::string> lines = labels::wrap_two(w.option_text("label").value_or(w.kind),
                                                      [&](const std::string& line) { return text.measure(line, st) <= max; });
    Label* slots[2] = {&t.value, &t.line};
    for (std::size_t i = 0; i < 2; ++i) {
      if (i < lines.size()) {
        float y = H - pad - static_cast<float>(lines.size() - 1 - i) * 22.0f;
        text.put(*slots[i], t.root.obj, text.fit(lines[i], max, st), pad, y, st);
      } else {
        show(slots[i]->obj, false);
      }
    }
    return;
  }

  if (k == "sensor" || k == "binary_sensor") {
    const client::SensorFace* face = w.entity.single() != nullptr ? pic.feed.sensor(*w.entity.single()) : nullptr;
    client::SensorReading reading = client::sensor::reading(face, w.option_text("unit"), w.option_int("decimals"));
    theme::Ink ink = reading.active ? th.on_light() : th.tint(w.option_text("tint"));
    float fade = reading.unavailable ? 0.5f : 1.0f;
    tile_bg(ink.bg, static_cast<float>(th.shape.radius), fade);
    std::string label = w.option_text("label").value_or(face != nullptr && !face->name.empty() ? face->name : labels::kind_title(w.kind));
    const icons::Icon* shape = icon_set().get(w.option_text("icon").value_or(client::sensor::icon(face)));
    if (shape == nullptr) shape = icon_set().get("gauge");
    header(label, ink, reading.active ? ink.fg : ink.sub, fade, shape);
    bool large = w.w >= 2 && w.h >= 2;
    float baseline = large ? 150.0f : H - pad;
    TextStyle value = style(Face::Semi, large ? type.value_l : type.value, Align::Left, type.track_value, ink.fg, fade);
    TextStyle unit = style(Face::Semi, large ? 28.0f : type.unit, Align::Left, 0, ink.sub, fade);
    float gap = reading.unit.empty() ? 0.0f : client::sensor::unit_gap(reading.unit);
    float unit_width = reading.unit.empty() ? 0.0f : gap + text.measure(reading.unit, unit);
    std::string shown = text.fit(reading.value, W - pad * 2.0f - unit_width, value);
    text.put(t.value, t.root.obj, shown, pad, baseline, value);
    if (reading.unit.empty()) {
      show(t.unit.obj, false);
    } else {
      text.put(t.unit, t.root.obj, reading.unit, pad + text.measure(shown, value) + gap, baseline, unit);
    }
    return;
  }

  if (k == "cover" || k == "cover_group") {
    using client::CoverMotion;
    std::vector<const client::CoverFace*> members;
    for (const std::string& id : w.entity.ids) {
      auto it = pic.feed.covers.find(id);
      members.push_back(it == pic.feed.covers.end() ? nullptr : &it->second);
    }
    std::optional<client::CoverFace> face = client::CoverBoard::aggregate(members);
    CoverMotion motion = face ? face->motion : CoverMotion::Unavailable;
    bool active = motion == CoverMotion::Open || motion == CoverMotion::Opening || motion == CoverMotion::Closing;
    theme::Ink ink = active ? th.on_light() : th.off_tile();
    float fade = face ? 1.0f : 0.5f;
    tile_bg(ink.bg, static_cast<float>(th.shape.radius), fade);
    header(w.option_text("label").value_or(labels::kind_title(w.kind)), ink, active ? ink.fg : ink.sub, fade);
    std::vector<client::CoverOp> buttons = client::panel::cover_buttons(w);
    bool large = w.w >= 2 && w.h >= 2;
    float baseline = !buttons.empty() ? H - pad - 48.0f - 14.0f : large ? 150.0f : H - pad;
    TextStyle value = style(Face::Semi, large ? type.value_l : type.value, Align::Left, type.track_value, ink.fg, fade);
    std::optional<int> percent;
    if (face && face->position && motion == CoverMotion::Open && *face->position >= 1 && *face->position <= 99) percent = face->position;
    if (percent) {
      std::string number = std::to_string(*percent);
      text.put(t.value, t.root.obj, number, pad, baseline, value);
      text.put(t.unit, t.root.obj, "%", pad + text.measure(number, value) + 2.0f, baseline,
               style(Face::Semi, large ? 28.0f : type.unit, Align::Left, 0, ink.sub, fade));
    } else {
      const char* word = motion == CoverMotion::Open      ? labels::kCoverOpen
                         : motion == CoverMotion::Closed  ? labels::kCoverClosed
                         : motion == CoverMotion::Opening ? labels::kCoverOpening
                         : motion == CoverMotion::Closing ? labels::kCoverClosing
                                                          : labels::kUnavailable;
      text.put(t.value, t.root.obj, word, pad, baseline, value);
      show(t.unit.obj, false);
    }
    auto boxes = client::panel::preset_boxes(t.box, static_cast<int>(buttons.size()));
    for (std::size_t i = 0; i < boxes.size(); ++i) {
      client::CoverOp op = buttons[i];
      bool moving = (op == client::CoverOp::Open && motion == CoverMotion::Opening) ||
                    (op == client::CoverOp::Close && motion == CoverMotion::Closing);
      const char* label = op == client::CoverOp::Open   ? labels::kCoverUp
                          : op == client::CoverOp::Stop ? labels::kCoverStop
                                                        : labels::kCoverDown;
      pill(i, boxes[i], label, moving, active, fade);
    }
    hide_pills_from(boxes.size());
    return;
  }

  if (k == "clock") {
    theme::Ink ink = th.tint(w.option_text("tint"));
    tile_bg(ink.bg, static_cast<float>(th.shape.radius), 1.0f);
    ClockFace face = clock_face(wall, view.zone());
    if (w.option_bool("show_date", true) && w.h >= 2) {
      text.put(t.header, t.root.obj, upper_de(face.date), pad, pad + type.label,
               style(Face::Bold, type.label, Align::Left, type.track_label, ink.sub));
    } else {
      show(t.header.obj, false);
    }
    if (w.option_bool("show_week", true) && w.w >= 2 && w.h >= 2) {
      text.put(t.week_label, t.root.obj, upper_de(face.week), W - pad, pad + type.label,
               style(Face::Bold, type.label, Align::Right, type.track_label, ink.sub));
    } else {
      show(t.week_label.obj, false);
    }
    bool gravitas = w.w >= 2;
    float size = type.clock_size(w.w, w.h, W, pad);
    std::optional<std::string> subtitle = w.option_text("greeting");
    if (!subtitle) subtitle = w.option_text("subtitle");
    float baseline = subtitle ? H - pad - 36.0f : H - pad - 8.0f;
    text.put(t.value, t.root.obj, face.time, pad, baseline, style(gravitas ? Face::Display : Face::Semi, size, Align::Left, 0, ink.fg));
    if (subtitle) {
      TextStyle st = style(Face::Semi, type.unit, Align::Left, 0, ink.sub);
      text.put(t.line, t.root.obj, text.fit(*subtitle, W - pad * 2.0f, st), pad, H - pad, st);
    } else {
      show(t.line.obj, false);
    }
    return;
  }

  if (k == "title") {
    tile_bg(th.day.surface, static_cast<float>(th.shape.radius), 1.0f);
    TextStyle title = style(Face::Display, type.title, Align::Left, 0, th.day.text);
    text.put(t.title, t.root.obj, text.fit(w.option_text("text").value_or(w.label()), W - pad * 2.0f, title), pad, pad + 36.0f, title);
    if (std::optional<std::string> subtitle = w.option_text("subtitle")) {
      TextStyle st = style(Face::Regular, type.body, Align::Left, 0, th.day.muted);
      text.put(t.line, t.root.obj, text.fit(*subtitle, W - pad * 2.0f, st), pad, H - pad, st);
    } else {
      show(t.line.obj, false);
    }
    return;
  }

  if (k == "climate") {
    const client::ClimateFace* face = nullptr;
    if (w.entity.single() != nullptr) {
      auto it = pic.feed.climates.find(*w.entity.single());
      if (it != pic.feed.climates.end()) face = &it->second;
    }
    float fade = face != nullptr && face->unavailable ? 0.5f : 1.0f;
    bool heating = face != nullptr && climate::heating(face->action);
    tile_bg(th.day.surface, 16.0f, fade);
    const float cpad = 16.0f;
    TextStyle label = style(Face::Bold, type.label_size(w.w, w.h), Align::Left, type.label_tracking(w.w, w.h), th.day.muted, fade);
    text.put(t.header, t.root.obj, text.fit(upper_de(w.option_text("label").value_or("Heizung")), W * 0.46f, label), cpad, 30.0f,
             label);
    std::string mode = face != nullptr ? climate::mode_pill(face->mode) : std::string(labels::kUnavailable);
    TextStyle pill_text = style(Face::Bold, 12, Align::Center, type.track_label_compact, heating ? th.day.ink : th.day.cream, fade);
    float pill_w = std::clamp(text.measure(mode, pill_text) + 20.0f, 64.0f, W * 0.48f);
    Rect mode_box{W - cpad - pill_w, cpad, W - cpad, cpad + 28.0f};
    put_box(t.mode_pill, t.root.obj, mode_box, 14, heating ? th.day.accent : th.day.khaki, fade);
    text.put(t.mode_label, t.root.obj, mode, mode_box.left + mode_box.width() / 2.0f, mode_box.top + 19.0f, pill_text);
    float baseline = w.h >= 2 ? 160.0f : H - cpad - 28.0f;
    text.put(t.value, t.root.obj, degrees_or_dash(face != nullptr ? face->current : std::nullopt), cpad, baseline,
             style(Face::Mono, w.h >= 2 ? type.value_l : type.value, Align::Left, type.track_value,
                   heating ? th.day.accent : th.day.text, fade));
    TextStyle soll = style(Face::Regular, type.body, Align::Left, 0, th.day.muted, fade);
    text.put(t.line, t.root.obj, text.fit(climate::soll(face != nullptr ? face->target : std::nullopt), W - cpad * 2.0f, soll), cpad,
             w.h >= 2 ? baseline + 32.0f : H - cpad, soll);
    return;
  }

  if (k == "calendar") {
    const std::vector<model::CalendarSource>& calendars = template_->calendars;
    const model::PageSpec* page = t.page;
    auto colour_name = [&](const proto::CalendarEvent& e) -> std::string {
      std::optional<std::string> id = calendar::id_for(e.entity_id, calendars);
      for (const auto& c : calendars) {
        if (id && c.id == *id) return c.color;
      }
      return "khaki";
    };
    auto two = [](int v) {
      char buf[16];
      std::snprintf(buf, sizeof buf, "%02d", v);
      return std::string(buf);
    };
    bool week = w.option_text("mode") == std::string("week") || (w.w >= 6 && w.h >= 4);
    tile_bg(th.day.surface, 16.0f, 1.0f);
    std::vector<calendar::DayWindow> days = calendar::week(wall, view.zone());
    auto allowed = calendar::widget_ids(w.options);
    if (!week || page == nullptr) {
      text.put(t.header, t.root.obj, upper_de(w.option_text("label").value_or("Heute")), 16.0f, 30.0f,
               style(Face::Bold, type.label_size(w.w, w.h), Align::Left, type.label_tracking(w.w, w.h), th.day.muted));
      put_icon(t.icon, icons_, t.root.obj, icon_set().get("calendar"), W - 44.0f, 16.0f, 28.0f, th.day.muted);
      const calendar::DayWindow* today = nullptr;
      for (const auto& d : days) {
        if (d.today) today = &d;
      }
      if (today == nullptr) return;
      std::vector<proto::CalendarEvent> events;
      for (const auto& e : calendar::today_events(pic.feed.events, *today)) {
        if (calendar::matches(calendar::kAll, calendar::id_for(e.entity_id, calendars), allowed)) events.push_back(e);
      }
      auto when = [&](const proto::CalendarEvent& e) {
        std::string time_text = "Ganzt\xC3\xA4gig";
        if (!e.all_day) {
          time::Civil c = time::civil_from_ms(e.start_ms, view.zone());
          time_text = two(c.hour) + ":" + two(c.minute);
        }
        std::optional<std::string> id = calendar::id_for(e.entity_id, calendars);
        for (const auto& c : calendars) {
          if (id && c.id == *id) return time_text + " \xC2\xB7 " + c.label;
        }
        return time_text;
      };
      if (w.h == 1 && w.w == 1) {
        text.put(t.value, t.root.obj, std::to_string(events.size()) + (events.size() == 1 ? " Termin" : " Termine"), 16.0f, H - 36.0f,
                 style(Face::Semi, 28, Align::Left, 0, th.day.text));
        return;
      }
      if (w.h == 1) {
        std::optional<proto::CalendarEvent> next = calendar::upcoming(events, wall);
        if (!next) {
          text.put(t.value, t.root.obj, "Keine Termine", 16.0f, H - 28.0f, style(Face::Semi, type.name, Align::Left, 0, th.day.text));
          show(t.line.obj, false);
          return;
        }
        Tile::Item& it = t.item();
        it.box(0, t.root.obj, {12.0f, 52.0f, 18.0f, H - 16.0f}, 3, th.calendar_color(colour_name(*next)));
        TextStyle summary = style(Face::Semi, 22, Align::Left, 0, th.day.text);
        text.put(t.value, t.root.obj, text.fit(next->summary, W - 48.0f, summary), 28.0f, 78.0f, summary);
        text.put(t.line, t.root.obj, when(*next), 28.0f, H - 20.0f, style(Face::Mono, 16, Align::Left, 0, th.day.muted));
        return;
      }
      float y = 56.0f;
      std::size_t rows = std::min<std::size_t>(4, events.size());
      if (rows == 0) {
        text.put(t.value, t.root.obj, "Keine Termine", 16.0f, y + 28.0f, style(Face::Regular, 20, Align::Left, 0, th.day.muted));
        return;
      }
      show(t.value.obj, false);
      float row_h = std::min((H - 16.0f - y) / static_cast<float>(rows), 72.0f);
      for (std::size_t i = 0; i < rows; ++i) {
        const proto::CalendarEvent& e = events[i];
        Tile::Item& it = t.item();
        it.box(0, t.root.obj, {16.0f, y + 8.0f, 22.0f, y + row_h - 8.0f}, 3, th.calendar_color(colour_name(e)));
        TextStyle summary = style(Face::Semi, 18, Align::Left, 0, th.day.text);
        text.put(it.label(0), t.root.obj, text.fit(e.summary, W - 48.0f, summary), 30.0f, y + 26.0f, summary);
        text.put(it.label(1), t.root.obj, when(e), 30.0f, y + 48.0f, style(Face::Mono, 14, Align::Left, 0, th.day.muted));
        y += row_h;
      }
      return;
    }
    // the week: title, filter pills, day headers, hour lines, events
    std::vector<calendar::CalChip> chips{{calendar::kAll, "Alle", "", page->title}};
    std::vector<calendar::CalChip> own = calendar::chips(*page, calendars);
    chips.insert(chips.end(), own.begin(), own.end());
    auto filter = pic.feed.week_filters.find(page->id);
    std::string selected = filter != pic.feed.week_filters.end() ? filter->second : calendar::default_filter(*page);
    auto pills = client::panel::week_pills(t.box, static_cast<int>(chips.size()));
    float title_max = client::panel::week_stacked(t.box) ? W - 40.0f
                                                         : std::min(W * 0.4f, pills.front().left - t.box.left - 20.0f - 16.0f);
    TextStyle title = style(Face::Display, 32, Align::Left, 0, th.day.text);
    text.put(t.title, t.root.obj, text.fit(calendar::title(*page, selected, own), title_max, title), 20.0f, 48.0f, title);
    for (std::size_t i = 0; i < pills.size(); ++i) {
      Rect r = local(pills[i], t.box);
      bool active = chips[i].id == selected;
      Tile::Item& it = t.item();
      it.box(0, t.root.obj, r, r.height() / 2.0f, active ? th.day.accent : th.day.surface2);
      Color fg = active ? th.day.ink : th.day.text;
      float x = r.left + r.width() / 2.0f;
      bool dot = !chips[i].color.empty();
      if (dot) x += 8.0f;
      TextStyle st = style(Face::Bold, type.button, Align::Center, type.track_button, fg);
      std::string label = text.fit(upper_de(chips[i].label), r.width() - (dot ? 36.0f : 16.0f), st);
      if (dot) {
        float cx = std::min(r.left + 22.0f, x - text.measure(label, st) / 2.0f - 14.0f), cy = r.top + r.height() / 2.0f;
        if (active) {  // the dot in a 2 px ink ring centred on its edge
          it.box(1, t.root.obj, {cx - 7.0f, cy - 7.0f, cx + 7.0f, cy + 7.0f}, 7.0f, th.day.ink);
          it.box(2, t.root.obj, {cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f}, 5.0f, th.calendar_color(chips[i].color));
        } else {
          it.box(1, t.root.obj, {cx - 6.0f, cy - 6.0f, cx + 6.0f, cy + 6.0f}, 6.0f, th.calendar_color(chips[i].color));
        }
      }
      text.put(it.label(0), t.root.obj, label, x, r.top + r.height() / 2.0f + 6.0f, st);
    }
    auto headers = client::panel::week_day_boxes(t.box);
    for (std::size_t i = 0; i < days.size() && i < headers.size(); ++i) {
      Rect r = local(headers[i], t.box);
      Tile::Item& it = t.item();
      if (days[i].today) it.box(0, t.root.obj, r, 8, th.day.accent);
      text.put(it.label(0), t.root.obj, upper_de(days[i].label), r.left + r.width() / 2.0f, r.top + 22.0f,
               style(Face::Bold, type.label_compact, Align::Center, type.track_label_compact, days[i].today ? th.day.ink : th.day.muted));
    }
    Rect grid = local(client::panel::week_grid(t.box), t.box);
    std::vector<int> hours = w.option_ints("hours").value_or(std::vector<int>{7, 21});
    int start_hour = hours.size() > 0 ? hours[0] : 7;
    int end_hour = std::max(hours.size() > 1 ? hours[1] : 21, start_hour + 1);
    float px_per_hour = grid.height() / static_cast<float>(end_hour - start_hour);
    for (int hour = start_hour; hour <= end_hour; hour += 2) {
      float y = grid.top + static_cast<float>(hour - start_hour) * px_per_hour;
      Tile::Item& it = t.item();
      it.box(0, t.root.obj, {grid.left, std::floor(y), grid.right, std::floor(y) + 1.0f}, 0, th.day.surface2);
      if (hour < end_hour) text.put(it.label(0), t.root.obj, two(hour), 12.0f, y + 14.0f, style(Face::Mono, 13, Align::Left, 0, th.day.muted));
    }
    for (std::size_t i = 0; i < days.size() && i < headers.size(); ++i) {
      std::vector<proto::CalendarEvent> events;
      for (const auto& e : pic.feed.events) {
        if (calendar::on_day(e, days[i]) && !e.all_day && calendar::matches(selected, calendar::id_for(e.entity_id, calendars), allowed)) {
          events.push_back(e);
        }
      }
      Rect column = local(headers[i], t.box);
      for (const calendar::PlacedEvent& placed : calendar::place(events)) {
        float s0 = std::clamp(static_cast<float>(placed.event.start_ms - days[i].start_ms) / 3600000.0f, static_cast<float>(start_hour),
                              static_cast<float>(end_hour));
        float e0 = std::clamp(static_cast<float>(placed.event.end_ms - days[i].start_ms) / 3600000.0f, s0, static_cast<float>(end_hour));
        float top = grid.top + (s0 - static_cast<float>(start_hour)) * px_per_hour;
        float bottom = std::max(grid.top + (e0 - static_cast<float>(start_hour)) * px_per_hour, top + 28.0f);
        float width = column.width() / static_cast<float>(placed.columns);
        float left = column.left + static_cast<float>(placed.column) * width;
        Rect event_box{left + 2.0f, top + 2.0f, left + width - 4.0f, std::min(bottom, grid.bottom) - 2.0f};
        std::string colour = colour_name(placed.event);
        Tile::Item& it = t.item();
        it.box(0, t.root.obj, event_box, 8, th.calendar_color(colour));
        TextStyle st = style(Face::Semi, type.label, Align::Left, 0, theme::Theme::calendar_ink(colour) ? th.day.ink : th.day.text);
        text.put(it.label(0), t.root.obj, text.fit(placed.event.summary, event_box.width() - 12.0f, st), event_box.left + 6.0f,
                 event_box.top + 18.0f, st);
      }
    }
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
