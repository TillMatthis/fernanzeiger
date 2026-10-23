// The panel built from LVGL objects (docs/esp32-rendering.md): one object tree per page, one per
// tile, labels and icons that change only when their value does, so LVGL redraws a tile when it
// changes and leaves the rest of the screen alone. Styled from the design tokens; the anatomy of
// each widget kind follows design/widgets/ and the canvas renderer (fz_ui/src/panel_draw.cpp).
//
// First version (the spike): the rail, the pages, and the assistant, light, weather and scene bar
// tiles. Every other kind is the placeholder tile for now; the overview and the sheets are not drawn.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fz/model.h"
#include "fz/raster.h"
#include "fz/theme.h"
#include "fz/ui/fonts.h"
#include "fz/ui/painter.h"
#include "fz/ui/panel_view.h"
#include "fz/ui/renderer.h"

namespace fz::lv {

using theme::Color;
using theme::Face;
using ui::Rect;

// A label on a baseline, as the canvas places text: left, centred or right of x.
struct Label {
  lv_obj_t* obj = nullptr;
  std::string text;
  const lv_font_t* font = nullptr;
  std::int32_t spacing = 0;
  Color color = 0;
  lv_opa_t opa = LV_OPA_COVER;
  std::int32_t x = 0, y = 0, w = 0, h = 0;
};

// A recoloured icon mask.
struct Icon {
  lv_obj_t* obj = nullptr;
  const lv_image_dsc_t* src = nullptr;
  Color color = 0;
};

// A rounded rectangle.
struct Box {
  lv_obj_t* obj = nullptr;
  Color color = 0;
  lv_opa_t opa = LV_OPA_COVER;
};

class Native : public ui::Renderer {
 public:
  explicit Native(ui::Fonts& fonts);
  ~Native() override;

  void build(lv_obj_t* parent) override;
  void sync(ui::PanelView& view, std::int64_t now, std::int64_t wall) override;
  void eyes(ui::PanelView& view, std::int64_t now) override;

  // The page on screen ("" for none, "overview" while the overview is up).
  const std::string& shown_page() const { return shown_; }
  // How long the eyes took to draw since the last call, as the canvas view reports it.
  ui::PanelView::EyeStats take_eye_stats() {
    ui::PanelView::EyeStats out = eye_stats_;
    eye_stats_ = {};
    return out;
  }

  struct Tile;

 private:
  struct Page {
    lv_obj_t* obj = nullptr;
    std::vector<std::unique_ptr<Tile>> tiles;
  };
  struct RailItem {
    Box active, mark;
    Icon icon;
    Label label;
    std::string page;
    bool overview = false;
  };

  void clear();
  void build_rail(ui::PanelView& view);
  void sync_rail(ui::PanelView& view);
  Page& page(ui::PanelView& view, const model::PageSpec& spec);
  void sync_tile(ui::PanelView& view, Tile& t, const std::optional<std::string>& pressed, std::int64_t now, std::int64_t wall);
  void draw_eyes(ui::PanelView& view, Tile& t, std::int64_t now);

  ui::Fonts& fonts_;
  ui::IconCache icons_;
  lv_obj_t* root_ = nullptr;
  lv_obj_t* rail_ = nullptr;
  Box rail_band_, link_dot_;
  std::vector<RailItem> rail_items_;
  const model::FrameTemplate* template_ = nullptr;
  const model::Profile* profile_ = nullptr;
  std::map<std::string, Page> pages_;
  std::string shown_;
  Tile* assistant_ = nullptr;  // the assistant tile on the page shown, if any
  ui::PanelView::EyeStats eye_stats_;
};

}  // namespace fz::lv
