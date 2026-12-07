// What the panel's drawing code calls: filled and rounded rectangles, circles, lines, dashed
// outlines, text with tracking and alignment on a baseline, Lucide icons and pixel images, over
// LVGL's draw API. It speaks Android Canvas terms (panel pixels as floats, a text baseline,
// opacity as 0..1) so FramePainter.kt and FeedPainter.kt port line by line, and it carries a
// transform (translate and scale, for the overview miniatures and the sliding sheets), a clip and
// an opacity stack.
#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fz/icons.h"
#include "fz/model.h"
#include "fz/theme.h"
#include "fz/ui/fonts.h"
#include "fz/ui/lvgl_private.h"

namespace fz::ui {

using model::Rect;
using theme::Color;

enum class Align { Left, Center, Right };

struct TextStyle {
  theme::Face face = theme::Face::Regular;
  float size = 16;
  Align align = Align::Left;
  float tracking = 0;  // em
  Color color = 0;
  float alpha = 1;
};

// Icon masks per icon and pixel size, kept for the life of the UI.
class IconCache {
 public:
  const lv_image_dsc_t* get(const icons::Icon& icon, int px, float view_box, float stroke);

 private:
  struct Entry {
    icons::Mask mask;
    lv_image_dsc_t image{};
  };
  std::map<std::pair<const void*, int>, std::unique_ptr<Entry>> cache_;
};

// How much time the panel's drawing calls take: the calls the painter makes into LVGL (which records
// a draw task, or for text and icons also measures and makes masks), per kind. For the log of the
// board; nothing reads it on the host.
struct DrawProfile {
  enum Kind { Round, Circle, Ring, Line, Dashed, Text, Measure, Icon, Image, kKinds };
  struct Row {
    std::uint32_t calls = 0;
    std::uint64_t micros = 0;
  };
  Row rows[kKinds];
  // The whole drawing callback of the app: how often LVGL called it and how long it took.
  std::uint32_t passes = 0;
  std::uint64_t pass_micros = 0;
  std::uint32_t pass_max_micros = 0;
  static const char* name(int kind) {
    static const char* const names[kKinds] = {"round", "circle", "ring", "line", "dashed", "text", "measure", "icon", "image"};
    return names[kind];
  }
};
DrawProfile& draw_profile();

class Painter {
 public:
  Painter(lv_layer_t* layer, Fonts& fonts, IconCache& icons);
  ~Painter();
  Painter(const Painter&) = delete;
  Painter& operator=(const Painter&) = delete;

  void fill(const Rect& r, Color color, float alpha);
  void round(const Rect& r, float radius, Color color, float alpha);
  void circle(float cx, float cy, float radius, Color color, float alpha);
  void ring(float cx, float cy, float radius, float width, Color color, float alpha);
  void line(float x1, float y1, float x2, float y2, float width, Color color, float alpha);
  // A rounded outline in dashes, as Android's DashPathEffect draws it.
  void dashed_round(const Rect& r, float radius, float width, float dash, float gap, Color color, float alpha);

  // Text on a baseline at x, aligned left, centred or right of x.
  void text(std::string_view s, float x, float baseline, const TextStyle& style);
  // Width in panel px, untransformed.
  float measure(std::string_view s, const TextStyle& style);
  // The text, or as much of it as fits in `max` with an ellipsis.
  std::string fit(std::string_view s, float max, const TextStyle& style);
  // The token tracking, then a tighter one, then no tracking with an ellipsis. Updates `style`.
  std::string tracked(std::string_view s, float max, TextStyle& style);

  // A Lucide icon in a `size` square with its top-left at (x, y).
  void icon(const icons::Icon* icon, float x, float y, float size, Color color, float alpha);
  // A pixel image (ARGB8888 or A8 with `color`) at device scale, top-left at (x, y).
  void image(const lv_image_dsc_t* image, float x, float y, float alpha, Color color = 0);

  void push_clip(const Rect& r);
  void pop_clip();
  void push_transform(float dx, float dy, float scale);
  void pop_transform();
  void push_alpha(float alpha);
  void pop_alpha();

  float scale() const { return transform_.scale; }
  // A panel rect in device pixels.
  Rect device(const Rect& r) const;
  lv_layer_t* layer() { return layer_; }
  // Whether any part of `r` (grown by `margin` panel px) lies in the area being drawn. LVGL draws a
  // screen in slices and asks for everything in each of them; the widgets outside a slice can be skipped.
  bool visible(const Rect& r, float margin = 0) const;

 private:
  struct Transform {
    float dx = 0, dy = 0, scale = 1;
  };

  lv_opa_t opa(float alpha) const;
  float dx(float x) const { return transform_.dx + x * transform_.scale; }
  float dy(float y) const { return transform_.dy + y * transform_.scale; }
  lv_area_t area(const Rect& r) const;

  lv_layer_t* layer_;
  Fonts& fonts_;
  IconCache& icons_;
  lv_area_t base_clip_;
  std::vector<lv_area_t> clips_;
  Transform transform_;
  std::vector<Transform> transforms_;
  float alpha_ = 1;
  std::vector<float> alphas_;
};

lv_color_t lv(Color color);

}  // namespace fz::ui
