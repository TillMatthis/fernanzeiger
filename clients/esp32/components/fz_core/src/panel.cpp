#include "fz/panel.h"

#include <algorithm>

namespace fz::client::panel {

namespace {
constexpr float kCardPad = 12.0f;
constexpr float kPreviewH = 136.0f;
constexpr float kLabelBlock = 40.0f;
bool starts_with_todo(const std::string& id) { return id.rfind("TODO", 0) == 0; }
}  // namespace

bool opens_details(const std::string& kind) { return kind == "light" || kind == "switch" || kind == "climate"; }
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
      auto op = cover_op_from_name(node.as_string());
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
  int item_size = profile.rail.item;
  float left = static_cast<float>((profile.rail.size - item_size) / 2);
  auto box_at = [&](int y) {
    return model::Rect{left, static_cast<float>(y), left + static_cast<float>(item_size), static_cast<float>(y + item_size)};
  };
  int bottom_y = profile.height - kRailPadY - item_size;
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
  return static_cast<float>(profile.margin.y + kOverviewHeader + kOverviewGap);
}

std::vector<OverviewCard> overview_cards(const std::vector<model::PageSpec>& pages, const model::Profile& profile) {
  std::vector<OverviewCard> out;
  if (pages.empty()) return out;
  int cols = std::min(4, static_cast<int>(pages.size()));
  int rows = (static_cast<int>(pages.size()) + cols - 1) / cols;
  float gap = static_cast<float>(profile.grid.gutter);
  float width = (static_cast<float>(profile.span(profile.grid.cols)) - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
  float natural = kCardPad + kPreviewH + kLabelBlock;
  float card_top = overview_card_top(profile);
  // As on Android, which takes the top margin off twice (once in card_top, once here).
  float available = static_cast<float>(profile.height - profile.margin.y) - card_top - static_cast<float>(profile.margin.y);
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

}  // namespace fz::client::panel
