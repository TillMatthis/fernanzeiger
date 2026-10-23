#include "fz/ui/painter.h"

#include <algorithm>
#include <cmath>

namespace fz::ui {

lv_color_t lv(Color color) { return lv_color_hex(color); }

DrawProfile& draw_profile() {
  static DrawProfile profile;
  return profile;
}

namespace {

// Adds the time of its scope to one row of the draw profile.
struct Timed {
  explicit Timed(DrawProfile::Kind kind) : kind_(kind), start_(std::chrono::steady_clock::now()) {}
  ~Timed() {
    DrawProfile::Row& row = draw_profile().rows[kind_];
    ++row.calls;
    row.micros += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start_).count());
  }
  DrawProfile::Kind kind_;
  std::chrono::steady_clock::time_point start_;
};

}  // namespace

namespace {

std::int32_t px(float v) { return static_cast<std::int32_t>(std::lround(v)); }

// The byte length of the first `count` code points.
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

constexpr const char* kEllipsis = "\xE2\x80\xA6";

}  // namespace

const lv_image_dsc_t* IconCache::get(const icons::Icon& icon, int size, float view_box, float stroke) {
  auto key = std::make_pair(static_cast<const void*>(&icon), size);
  auto it = cache_.find(key);
  if (it != cache_.end()) return &it->second->image;
  auto entry = std::make_unique<Entry>();
  entry->mask = icons::rasterize(icon, size, view_box, stroke);
  lv_image_dsc_t& img = entry->image;
  img.header.magic = LV_IMAGE_HEADER_MAGIC;
  img.header.cf = LV_COLOR_FORMAT_A8;
  img.header.w = static_cast<std::uint16_t>(size);
  img.header.h = static_cast<std::uint16_t>(size);
  img.header.stride = static_cast<std::uint16_t>(size);
  img.data = entry->mask.alpha.data();
  img.data_size = static_cast<std::uint32_t>(entry->mask.alpha.size());
  const lv_image_dsc_t* out = &entry->image;
  cache_[key] = std::move(entry);
  return out;
}

Painter::Painter(lv_layer_t* layer, Fonts& fonts, IconCache& icons)
    : layer_(layer), fonts_(fonts), icons_(icons), base_clip_(layer->_clip_area) {}

Painter::~Painter() { layer_->_clip_area = base_clip_; }

lv_opa_t Painter::opa(float alpha) const {
  const lv_area_t& c = layer_->_clip_area;
  if (c.x2 < c.x1 || c.y2 < c.y1) return 0;  // clipped away
  float a = std::clamp(alpha * alpha_, 0.0f, 1.0f);
  return static_cast<lv_opa_t>(std::lround(a * 255.0f));
}

bool Painter::visible(const Rect& r, float margin) const {
  Rect d = device({r.left - margin, r.top - margin, r.right + margin, r.bottom + margin});
  const lv_area_t& c = layer_->_clip_area;
  return d.right > static_cast<float>(c.x1) && d.left < static_cast<float>(c.x2 + 1) && d.bottom > static_cast<float>(c.y1) &&
         d.top < static_cast<float>(c.y2 + 1);
}

Rect Painter::device(const Rect& r) const { return {dx(r.left), dy(r.top), dx(r.right), dy(r.bottom)}; }

lv_area_t Painter::area(const Rect& r) const {
  Rect d = device(r);
  lv_area_t a;
  a.x1 = px(d.left);
  a.y1 = px(d.top);
  a.x2 = px(d.right) - 1;
  a.y2 = px(d.bottom) - 1;
  return a;
}

void Painter::fill(const Rect& r, Color color, float alpha) { round(r, 0, color, alpha); }

void Painter::round(const Rect& r, float radius, Color color, float alpha) {
  Timed timed(DrawProfile::Round);
  lv_opa_t o = opa(alpha);
  if (o == 0 || r.right <= r.left || r.bottom <= r.top) return;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv(color);
  d.bg_opa = o;
  d.radius = px(radius * transform_.scale);
  lv_area_t a = area(r);
  if (a.x2 < a.x1 || a.y2 < a.y1) return;
  lv_draw_rect(layer_, &d, &a);
}

void Painter::circle(float cx, float cy, float radius, Color color, float alpha) {
  Timed timed(DrawProfile::Circle);
  lv_opa_t o = opa(alpha);
  if (o == 0) return;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv(color);
  d.bg_opa = o;
  d.radius = LV_RADIUS_CIRCLE;
  lv_area_t a = area({cx - radius, cy - radius, cx + radius, cy + radius});
  lv_draw_rect(layer_, &d, &a);
}

void Painter::ring(float cx, float cy, float radius, float width, Color color, float alpha) {
  Timed timed(DrawProfile::Ring);
  lv_opa_t o = opa(alpha);
  if (o == 0) return;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_opa = LV_OPA_TRANSP;
  d.border_color = lv(color);
  d.border_opa = o;
  d.border_width = std::max<std::int32_t>(1, px(width * transform_.scale));
  d.radius = LV_RADIUS_CIRCLE;
  float half = width / 2.0f;
  lv_area_t a = area({cx - radius - half, cy - radius - half, cx + radius + half, cy + radius + half});
  lv_draw_rect(layer_, &d, &a);
}

void Painter::line(float x1, float y1, float x2, float y2, float width, Color color, float alpha) {
  Timed timed(DrawProfile::Line);
  lv_opa_t o = opa(alpha);
  if (o == 0) return;
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = lv(color);
  d.opa = o;
  d.width = std::max<std::int32_t>(1, px(width * transform_.scale));
  d.p1.x = px(dx(x1));
  d.p1.y = px(dy(y1));
  d.p2.x = px(dx(x2));
  d.p2.y = px(dy(y2));
  lv_draw_line(layer_, &d);
}

void Painter::dashed_round(const Rect& r, float radius, float width, float dash, float gap, Color color,
                           float alpha) {
  Timed timed(DrawProfile::Dashed);
  // The outline as a polyline, clockwise from the end of the top-left corner.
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
  // Walk it with the dash pattern.
  bool on = true;
  float left_in_phase = dash;
  for (std::size_t i = 1; i < pts.size(); ++i) {
    float ax = pts[i - 1].first, ay = pts[i - 1].second, bx = pts[i].first, by = pts[i].second;
    float seg = std::hypot(bx - ax, by - ay), at = 0.0f;
    while (at < seg) {
      float step = std::min(left_in_phase, seg - at);
      if (on) {
        float t0 = at / seg, t1 = (at + step) / seg;
        line(ax + (bx - ax) * t0, ay + (by - ay) * t0, ax + (bx - ax) * t1, ay + (by - ay) * t1, width, color, alpha);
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

float Painter::measure(std::string_view s, const TextStyle& style) {
  Timed timed(DrawProfile::Measure);
  const lv_font_t* font = fonts_.get(style.face, px(style.size));
  if (font == nullptr || s.empty()) return 0;
  std::string copy(s);
  std::int32_t spacing = px(style.tracking * style.size);
  return static_cast<float>(text_width(copy.c_str(), static_cast<std::uint32_t>(copy.size()), font, spacing));
}

std::string Painter::fit(std::string_view s, float max, const TextStyle& style) {
  if (max <= 0.0f || measure(s, style) <= max) return std::string(s);
  // Gravitas One has no ellipsis glyph; three dots read the same.
  const char* dots = style.face == theme::Face::Display ? "..." : kEllipsis;
  float ellipsis = measure(dots, style);
  std::size_t n = utf8_length(s);
  while (n > 0 && measure(s.substr(0, utf8_prefix(s, n)), style) + ellipsis > max) --n;
  if (n == 0) return dots;
  return std::string(s.substr(0, utf8_prefix(s, n))) + dots;
}

std::string Painter::tracked(std::string_view s, float max, TextStyle& style) {
  float token = style.tracking;
  if (measure(s, style) <= max) return std::string(s);
  style.tracking = token * 0.45f;
  if (measure(s, style) <= max) return std::string(s);
  style.tracking = 0;
  return fit(s, max, style);
}

void Painter::text(std::string_view s, float x, float baseline, const TextStyle& style) {
  Timed timed(DrawProfile::Text);
  lv_opa_t o = opa(style.alpha);
  if (o == 0 || s.empty()) return;
  float size = style.size * transform_.scale;
  const lv_font_t* font = fonts_.get(style.face, px(size));
  if (font == nullptr) return;
  std::string copy(s);
  std::int32_t spacing = px(style.tracking * size);
  std::int32_t width = text_width(copy.c_str(), static_cast<std::uint32_t>(copy.size()), font, spacing);
  float left = dx(x);
  if (style.align == Align::Center) left -= static_cast<float>(width) / 2.0f;
  if (style.align == Align::Right) left -= static_cast<float>(width);
  lv_area_t a;
  a.x1 = px(left);
  a.y1 = px(dy(baseline)) - (font->line_height - font->base_line);
  a.x2 = a.x1 + width + 1;
  a.y2 = a.y1 + font->line_height - 1;
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.text = copy.c_str();
  d.text_local = 1;
  d.font = font;
  d.color = lv(style.color);
  d.opa = o;
  d.letter_space = spacing;
  d.flag = LV_TEXT_FLAG_EXPAND;
  lv_draw_label(layer_, &d, &a);
}

void Painter::icon(const icons::Icon* icon, float x, float y, float size, Color color, float alpha) {
  Timed timed(DrawProfile::Icon);
  if (icon == nullptr) return;
  int side = std::max(1, static_cast<int>(px(size * transform_.scale)));
  const icons::IconSet& set = icons::IconSet::builtin();
  const lv_image_dsc_t* img = icons_.get(*icon, side, set.view_box(), set.stroke());
  lv_opa_t o = opa(alpha);
  if (o == 0) return;
  lv_draw_image_dsc_t d;
  lv_draw_image_dsc_init(&d);
  d.src = img;
  d.opa = o;
  d.recolor = lv(color);
  d.recolor_opa = LV_OPA_COVER;
  lv_area_t a;
  a.x1 = px(dx(x));
  a.y1 = px(dy(y));
  a.x2 = a.x1 + side - 1;
  a.y2 = a.y1 + side - 1;
  lv_draw_image(layer_, &d, &a);
}

void Painter::image(const lv_image_dsc_t* img, float x, float y, float alpha, Color color) {
  Timed timed(DrawProfile::Image);
  lv_opa_t o = opa(alpha);
  if (img == nullptr || o == 0) return;
  lv_draw_image_dsc_t d;
  lv_draw_image_dsc_init(&d);
  d.src = img;
  d.opa = o;
  if (img->header.cf == LV_COLOR_FORMAT_A8) {
    d.recolor = lv(color);
    d.recolor_opa = LV_OPA_COVER;
  }
  lv_area_t a;
  a.x1 = px(dx(x));
  a.y1 = px(dy(y));
  a.x2 = a.x1 + static_cast<std::int32_t>(img->header.w) - 1;
  a.y2 = a.y1 + static_cast<std::int32_t>(img->header.h) - 1;
  lv_draw_image(layer_, &d, &a);
}

void Painter::push_clip(const Rect& r) {
  clips_.push_back(layer_->_clip_area);
  lv_area_t a = area(r);
  const lv_area_t& c = layer_->_clip_area;
  lv_area_t out;
  out.x1 = std::max(c.x1, a.x1);
  out.y1 = std::max(c.y1, a.y1);
  out.x2 = std::min(c.x2, a.x2);
  out.y2 = std::min(c.y2, a.y2);
  layer_->_clip_area = out;
}

void Painter::pop_clip() {
  if (clips_.empty()) return;
  layer_->_clip_area = clips_.back();
  clips_.pop_back();
}

void Painter::push_transform(float x, float y, float s) {
  transforms_.push_back(transform_);
  transform_.dx += x * transform_.scale;
  transform_.dy += y * transform_.scale;
  transform_.scale *= s;
}

void Painter::pop_transform() {
  if (transforms_.empty()) return;
  transform_ = transforms_.back();
  transforms_.pop_back();
}

void Painter::push_alpha(float a) {
  alphas_.push_back(alpha_);
  alpha_ *= std::clamp(a, 0.0f, 1.0f);
}

void Painter::pop_alpha() {
  if (alphas_.empty()) return;
  alpha_ = alphas_.back();
  alphas_.pop_back();
}

}  // namespace fz::ui
