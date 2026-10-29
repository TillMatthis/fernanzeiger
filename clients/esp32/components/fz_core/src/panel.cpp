#include "fz/panel.h"

#include <algorithm>
#include <cmath>

namespace fz::client::panel {

namespace {
constexpr float kCardPad = 12.0f;
constexpr float kPreviewH = 136.0f;
constexpr float kLabelBlock = 40.0f;
bool starts_with_todo(const std::string& id) { return id.rfind("TODO", 0) == 0; }
}  // namespace

bool opens_details(const std::string& kind) {
  return kind == "light" || kind == "switch" || kind == "room" || kind == "climate" || kind == "sensor" ||
         kind == "binary_sensor";
}
bool opens_assistant(const std::string& kind) { return kind == "assistant" || kind == "habitat"; }

std::vector<int> large_presets(const model::WidgetSpec& widget) {
  return widget.option_ints("presets").value_or(std::vector<int>{0, 50, 100});
}

std::vector<int> overlay_presets(const model::WidgetSpec& widget) {
  return widget.option_ints("presets").value_or(std::vector<int>{0, 25, 50, 75, 100});
}

std::vector<CoverOp> cover_buttons(const model::WidgetSpec& widget) {
  if (widget.w < 2) return {};
  const json::Value* buttons = widget.options.find("buttons");
  std::vector<CoverOp> named;
  if (buttons != nullptr && buttons->is_array()) {
    for (const json::Value& node : buttons->items()) {
      if (!node.is_string()) continue;
      auto op = cover_op_from_name(fz::to_std(node.as_string()));
      if (op && std::find(named.begin(), named.end(), *op) == named.end()) named.push_back(*op);
    }
  }
  if (!named.empty()) return named;
  if (widget.kind == "cover_group") return {CoverOp::Open, CoverOp::Close};
  return {CoverOp::Open, CoverOp::Stop, CoverOp::Close};
}

std::optional<std::string> scene_target(const model::WidgetSpec& widget, int index) {
  const std::vector<std::string>& ids = widget.entity.ids;
  std::optional<std::string> id;
  if (widget.kind == "scene") {
    if (ids.size() == 1) id = ids[0];
  } else if (widget.kind == "scene_bar") {
    if (index >= 0 && static_cast<std::size_t>(index) < ids.size()) id = ids[static_cast<std::size_t>(index)];
  }
  if (!id || starts_with_todo(*id)) return std::nullopt;
  return id;
}

std::optional<CoverAction> cover_action(const model::WidgetSpec& widget,
                                        const std::map<std::string, CoverFace>& covers, int button) {
  const std::vector<std::string>& ids = widget.entity.ids;
  if (ids.empty() || std::any_of(ids.begin(), ids.end(), starts_with_todo)) return std::nullopt;
  std::vector<const CoverFace*> faces;
  for (const std::string& id : ids) {
    auto it = covers.find(id);
    faces.push_back(it == covers.end() ? nullptr : &it->second);
  }
  std::optional<CoverFace> face = CoverBoard::aggregate(faces);
  if (!face) return std::nullopt;
  std::vector<CoverOp> buttons = cover_buttons(widget);
  if (!buttons.empty()) {
    if (button < 0 || static_cast<std::size_t>(button) >= buttons.size()) return std::nullopt;
    return CoverAction{buttons[static_cast<std::size_t>(button)], ids};
  }
  std::optional<CoverOp> op = CoverBoard::tap_op(&*face);
  if (!op) return std::nullopt;
  return CoverAction{*op, ids};
}

int brightness_at(float slider_top, float slider_bottom, float y) {
  float span = std::max(slider_bottom - slider_top, 1.0f);
  float fraction = (slider_bottom - y) / span;
  fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
  int level = static_cast<int>(fraction * static_cast<float>(kFullBrightness));
  return std::min(std::max(level, 0), kFullBrightness);
}

std::vector<RailSlot> rail(const model::FrameTemplate& tmpl, const model::Profile& profile) {
  std::vector<RailSlot> placed;
  if (profile.rail.position == model::RailPosition::None) return placed;
  std::vector<RailSlot> top;
  std::string bottom_label = "Alles";
  std::string bottom_icon = "layout-grid";
  for (const model::RailItem& item : tmpl.rail) {
    if (item.page == model::kOverviewPage) {
      bottom_label = item.label;
      bottom_icon = item.icon;
      continue;
    }
    const model::PageSpec* page = tmpl.page(item.page);
    if (page == nullptr || page->hidden || item.position == std::string("bottom")) continue;
    RailSlot slot;
    slot.page = item.page;
    slot.label = item.label;
    slot.icon = item.icon;
    top.push_back(std::move(slot));
  }
  // The items run along the rail: top to bottom on a left rail, left to right on a top or bottom
  // rail. `along` is the position on that axis; across it the item is centred in the rail.
  int item_size = profile.rail.item;
  model::Rect band = profile.rail_box();
  bool across = profile.rail_across();
  float inset = static_cast<float>((profile.rail.size - item_size) / 2);
  auto box_at = [&](int along) {
    float a = static_cast<float>(along), size = static_cast<float>(item_size);
    if (across) return model::Rect{a, band.top + inset, a + size, band.top + inset + size};
    return model::Rect{band.left + inset, a, band.left + inset + size, a + size};
  };
  int length = across ? profile.width : profile.height;
  int bottom_y = length - kRailPadY - item_size;
  int y = kRailPadY;
  for (RailSlot& slot : top) {
    int next = y + item_size;
    if (next > bottom_y - kRailGap) break;
    slot.box = box_at(y);
    placed.push_back(std::move(slot));
    y += item_size + kRailGap;
  }
  RailSlot overview;
  overview.page = model::kOverviewPage;
  overview.label = bottom_label;
  overview.icon = bottom_icon;
  overview.overview = true;
  overview.box = box_at(bottom_y);
  placed.push_back(std::move(overview));
  return placed;
}

float overview_card_top(const model::Profile& profile) {
  return profile.content().top + static_cast<float>(profile.margin.y + kOverviewHeader + kOverviewGap);
}

std::vector<OverviewCard> overview_cards(const std::vector<model::PageSpec>& pages, const model::Profile& profile) {
  std::vector<OverviewCard> out;
  if (pages.empty()) return out;
  // Four cards across, as on Android; a grid of fewer columns (portrait) has one card per column.
  int cols = std::min(std::min(4, profile.grid.cols), static_cast<int>(pages.size()));
  int rows = (static_cast<int>(pages.size()) + cols - 1) / cols;
  float gap = static_cast<float>(profile.grid.gutter);
  float width = (static_cast<float>(profile.span(profile.grid.cols)) - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
  // A page taller than it is wide gets a preview of its own shape instead of a thin strip.
  float page_w = static_cast<float>(profile.span(profile.grid.cols)), page_h = static_cast<float>(profile.span(profile.grid.rows));
  float preview_h = page_h > page_w ? (width - 2.0f * kCardPad) * page_h / page_w : kPreviewH;
  float natural = kCardPad + preview_h + kLabelBlock;
  float card_top = overview_card_top(profile);
  // As on Android, which takes the top margin off twice (once in card_top, once here).
  float available = profile.content().bottom - static_cast<float>(profile.margin.y) - card_top - static_cast<float>(profile.margin.y);
  float height;
  if (rows <= 1) {
    height = natural;
  } else {
    float needed = static_cast<float>(rows) * natural + static_cast<float>(rows - 1) * gap;
    height = needed <= available ? natural : (available - static_cast<float>(rows - 1) * gap) / static_cast<float>(rows);
  }
  float content_x = static_cast<float>(profile.cell_x(0));
  for (std::size_t i = 0; i < pages.size(); ++i) {
    int col = static_cast<int>(i) % cols;
    int row = static_cast<int>(i) / cols;
    float left = content_x + static_cast<float>(col) * (width + gap);
    float top = card_top + static_cast<float>(row) * (height + gap);
    OverviewCard card;
    card.page = &pages[i];
    card.outer = {left, top, left + width, top + height};
    float preview_bottom = std::max(card.outer.bottom - kLabelBlock, card.outer.top + kCardPad);
    card.preview = {card.outer.left + kCardPad, card.outer.top + kCardPad, card.outer.right - kCardPad, preview_bottom};
    out.push_back(card);
  }
  return out;
}

bool contains(const model::Rect& box, float x, float y) {
  return x >= box.left && x <= box.right && y >= box.top && y <= box.bottom;
}

std::vector<model::Rect> preset_boxes(const model::Rect& box, int count, float height) {
  std::vector<model::Rect> out;
  if (count <= 0) return out;
  const float pad = 16.0f, gap = 8.0f;
  float bottom = box.bottom - pad, top = bottom - height;
  float left = box.left + pad, right = box.right - pad;
  float width = (right - left - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
  for (int i = 0; i < count; ++i) {
    float start = left + static_cast<float>(i) * (width + gap);
    out.push_back({start, top, start + width, bottom});
  }
  return out;
}

TileAction tile_action(const model::WidgetSpec& widget, const model::Rect& box, bool dimmer, bool unavailable,
                       float x, float y) {
  TileAction none;
  if (!contains(box, x, y) || unavailable) return none;
  if (widget.kind != "light" && widget.kind != "switch" && widget.kind != "room") return none;
  if (widget.kind == "room") {
    float adjust_top = widget.w >= 2 ? box.bottom - 112.0f : box.bottom - 72.0f;
    return {y >= adjust_top ? TileAction::Kind::Adjust : TileAction::Kind::Toggle, 0};
  }
  if (!dimmer) return {TileAction::Kind::Toggle, 0};
  if (widget.w >= 2 && widget.h >= 2) {
    std::vector<int> presets = large_presets(widget);
    std::vector<model::Rect> boxes = preset_boxes(box, static_cast<int>(presets.size()));
    for (std::size_t i = 0; i < boxes.size(); ++i) {
      if (contains(boxes[i], x, y)) return {TileAction::Kind::Preset, presets[i]};
    }
    float preset_top = boxes.empty() ? box.bottom - 16.0f - 48.0f : boxes.front().top;
    if (y >= box.top + 72.0f && y < preset_top) return {TileAction::Kind::Adjust, 0};
    return {TileAction::Kind::Toggle, 0};
  }
  float adjust_top = widget.w >= 2 ? box.bottom - 112.0f : box.bottom - 72.0f;
  return {y >= adjust_top ? TileAction::Kind::Adjust : TileAction::Kind::Toggle, 0};
}

model::Rect climate_band(const model::Rect& box) {
  return {box.left, std::max(box.bottom - 64.0f, box.top), box.right, box.bottom};
}

bool week_stacked(const model::Rect& box) { return box.width() < 700.0f; }

// A stacked week (a narrow widget, portrait) puts the filter pills in a row of their own under the
// title; the day headers and the grid move down by the difference.
namespace {
constexpr float kStackedShift = 36.0f;
float week_shift(const model::Rect& box) { return week_stacked(box) ? kStackedShift : 0.0f; }
}  // namespace

std::vector<model::Rect> week_pills(const model::Rect& box, int count) {
  std::vector<model::Rect> out;
  if (count <= 0) return out;
  const float height = 48.0f, gap = 4.0f;
  if (week_stacked(box)) {
    float width = std::min(156.0f, (box.width() - 32.0f - gap * static_cast<float>(count - 1)) / static_cast<float>(count));
    float top = box.top + 64.0f;
    for (int i = 0; i < count; ++i) {
      float left = box.left + 16.0f + static_cast<float>(i) * (width + gap);
      out.push_back({left, top, left + width, top + height});
    }
    return out;
  }
  const float width = 156.0f;
  float top = box.top + 12.0f, right = box.right - 16.0f;
  for (int i = 0; i < count; ++i) {
    float end = right - static_cast<float>(count - 1 - i) * (width + gap);
    out.push_back({end - width, top, end, top + height});
  }
  return out;
}

model::Rect week_grid(const model::Rect& box) {
  return {box.left + 16.0f + 48.0f, box.top + 128.0f + week_shift(box), box.right - 16.0f, box.bottom - 16.0f};
}

std::vector<model::Rect> week_day_boxes(const model::Rect& box) {
  model::Rect grid = week_grid(box);
  const float gap = 8.0f;
  float col = (grid.width() - gap * 6.0f) / 7.0f;
  float top = box.top + 88.0f + week_shift(box);
  std::vector<model::Rect> out;
  for (int i = 0; i < 7; ++i) {
    float left = grid.left + static_cast<float>(i) * (col + gap);
    out.push_back({left, top, left + col, top + 32.0f});
  }
  return out;
}

namespace {

constexpr float kSheetW = 784.0f;
constexpr float kOverlayH = 560.0f;
constexpr float kDetailsH = 440.0f;
constexpr float kSheetPad = 32.0f;

model::Rect centred(const model::Profile& profile, float height) {
  float content_left = static_cast<float>(profile.cell_x(0));
  float content_w = static_cast<float>(profile.span(profile.grid.cols));
  float w = std::min(kSheetW, content_w);
  model::Rect content = profile.content();
  float h = std::min(height, content.height() - static_cast<float>(2 * profile.margin.y));
  float left = content_left + (content_w - w) / 2.0f;
  float top = content.top + (content.height() - h) / 2.0f;
  return {left, top, left + w, top + h};
}

}  // namespace

Sheets sheets(const model::Profile& profile) {
  return {centred(profile, kOverlayH), centred(profile, kDetailsH)};
}

model::Rect Sheets::close(const model::Rect& panel) const {
  float left = panel.right - kSheetPad - 64.0f, top = panel.top + kSheetPad;
  return {left, top, left + 64.0f, top + 64.0f};
}

model::Rect Sheets::slider() const {
  float left = overlay.left + kSheetPad;
  return {left, overlay.top + kSheetPad + 80.0f, left + 160.0f, overlay.bottom - kSheetPad};
}

std::vector<model::Rect> Sheets::preset_boxes(int count) const {
  std::vector<model::Rect> out;
  if (count <= 0) return out;
  float left = overlay.left + kSheetPad + 160.0f + 40.0f, right = overlay.right - kSheetPad;
  const float gap = 8.0f, height = 64.0f;
  // On a narrow sheet (the portrait panel) the pills go in two rows, so that no label is cut off.
  int per_row = count;
  if ((right - left - gap * static_cast<float>(count - 1)) / static_cast<float>(count) < 80.0f && count > 1) {
    per_row = (count + 1) / 2;
  }
  int rows = (count + per_row - 1) / per_row;
  float width = (right - left - gap * static_cast<float>(per_row - 1)) / static_cast<float>(per_row);
  for (int i = 0; i < count; ++i) {
    int row = i / per_row, col = i % per_row;
    float bottom = overlay.bottom - kSheetPad - static_cast<float>(rows - 1 - row) * (height + gap);
    float start = left + static_cast<float>(col) * (width + gap);
    out.push_back({start, bottom - height, start + width, bottom});
  }
  return out;
}

std::vector<model::Rect> Sheets::heat_modes(int count) const { return preset_boxes(count); }

std::vector<model::Rect> Sheets::heat_presets(int count) const {
  std::vector<model::Rect> row = preset_boxes(count);
  for (model::Rect& r : row) {
    r.top -= 76.0f;
    r.bottom -= 76.0f;
  }
  return row;
}

model::Rect Sheets::heat_slider(int preset_count) const {
  model::Rect s = slider();
  std::vector<model::Rect> presets = heat_presets(preset_count);
  if (!presets.empty()) s.bottom = presets.front().top - 16.0f;
  return s;
}

namespace {

double bezier_x(double u) { return 3.0 * (1.0 - u) * (1.0 - u) * u * 0.2 + u * u * u; }
double bezier_y(double u) { return 3.0 * (1.0 - u) * u * u + u * u * u; }

}  // namespace

float ease(float t) {
  float clamped = std::clamp(t, 0.0f, 1.0f);
  if (clamped == 0.0f || clamped == 1.0f) return clamped;
  double target = clamped, u = target;
  for (int i = 0; i < 8; ++i) {
    double delta = bezier_x(u) - target;
    double dx = 0.6 * (1.0 - u) * (1.0 - 3.0 * u) + 3.0 * u * u;
    if (std::fabs(delta) < 1e-5 || std::fabs(dx) < 1e-6) break;
    u = std::clamp(u - delta / dx, 0.0, 1.0);
  }
  return std::clamp(static_cast<float>(bezier_y(u)), 0.0f, 1.0f);
}

float progress(std::int64_t now, std::int64_t start, std::int64_t duration) {
  if (duration <= 0) return 1.0f;
  return ease(static_cast<float>(now - start) / static_cast<float>(duration));
}

}  // namespace fz::client::panel
