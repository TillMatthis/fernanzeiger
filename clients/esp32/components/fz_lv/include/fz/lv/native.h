// The panel built from LVGL objects (docs/esp32-rendering.md): one hot page's object tree at a time
// (cold pages are torn down), one object tree per tile on that page, labels and icons that change
// only when their value does, so LVGL redraws a tile when it changes and leaves the rest of the
// screen alone. Overview pictures come from a recycled offscreen page. Styled from the design
// tokens; the anatomy of each widget kind follows design/widgets/ and the canvas renderer
// (fz_ui/src/panel_draw.cpp).
//
// Every widget kind of the portrait template (the rest, such as diag, is the placeholder tile), the
// overview, the dimmer, heating and details sheets, the assistant's messages and the takeover.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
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

// Where the eyes are painted when not on the UI task: one job at a time, typically on the other core.
class Worker {
 public:
  virtual ~Worker() = default;
  // Start `job`. False while the last job still runs.
  virtual bool post(std::function<void()> job) = 0;
  // Until the last job has finished.
  virtual void wait() = 0;
};

class Native : public ui::Renderer {
 public:
  explicit Native(ui::Fonts& fonts);
  // Paint the eyes with `worker` (not owned) instead of on the UI task. The picture then shows one
  // tick after the rig moved, and the UI task never waits for it.
  void set_worker(Worker* worker) { worker_ = worker; }
  // Paint the eyes at half the resolution each way and let LVGL stretch them back: a quarter of the
  // pixels, softer edges. For measuring; the next tick paints them the new way.
  void set_eyes_half(bool half) {
    if (half != eyes_half_) eyes_force_ = true;
    eyes_half_ = half;
  }
  ~Native() override;

  void build(lv_obj_t* parent) override;
  void sync(ui::PanelView& view, std::int64_t now, std::int64_t wall) override;
  void eyes(ui::PanelView& view, std::int64_t now, bool moving) override;

  // How many of the sleeping z are on show on the assistant's tile (for tests). Zero once sleep
  // has frozen the pose.
  int sleeping_z_shown() const;

  // The page on screen ("" for none, "overview" while the overview is up).
  const std::string& shown_page() const { return shown_; }
  // How long the eyes took to draw since the last call, as the canvas view reports it.
  ui::PanelView::EyeStats take_eye_stats() {
    ui::PanelView::EyeStats out = eye_stats_;
    eye_stats_ = {};
    return out;
  }

  // The overview's page pictures since the last call: the snapshots (one tick each) and the making
  // small (the next tick), in microseconds, and the pictures kept because their page had not changed.
  // For the log of the board.
  struct OverviewStats {
    struct Times {
      std::uint32_t count = 0;
      std::uint64_t micros = 0;
      std::uint32_t max_micros = 0;
      void add(std::chrono::steady_clock::time_point started) {
        auto us = static_cast<std::uint32_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
        ++count;
        micros += us;
        max_micros = std::max(max_micros, us);
      }
      double avg_ms() const { return count ? static_cast<double>(micros) / count / 1000.0 : 0.0; }
      double max_ms() const { return static_cast<double>(max_micros) / 1000.0; }
    };
    Times snapshots, shrinks;
    std::uint32_t kept = 0;
  };
  OverviewStats take_overview_stats() {
    OverviewStats out = overview_stats_;
    overview_stats_ = {};
    return out;
  }

  struct Tile;
  struct Sheet;
  struct Overview;
  struct Layer;

 private:
  struct Page {
    lv_obj_t* obj = nullptr;
    // True until the first sync after build finishes: object creation is not an overview dirty.
    bool fresh = true;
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
  // Build the LVGL tree for `spec` into `pg` (caller owns it). Not inserted into `pages_`.
  void build_page_tree(ui::PanelView& view, const model::PageSpec& spec, Page& pg);
  // Tear down one page's objects (and drop eye caches). Safe if `pg.obj` is null.
  void destroy_page_tree(Page& pg);
  // The hot page: built on demand, kept only while it is the one on screen.
  Page& page(ui::PanelView& view, const model::PageSpec& spec);
  void drop_page(const std::string& id);
  // Drop every page tree except `keep_id` (null: drop all). Overview holds none.
  void retain_hot(const std::string* keep_id);
  // Mark `page_id`'s overview picture stale (the hot page changed while shown).
  void mark_overview_dirty(const std::string& page_id);
  // Hub-facing content of a page (faces, covers, calendar, …) for overview keep/skip.
  static std::uint64_t page_content_sig(ui::PanelView& view, const model::PageSpec& spec);
  // `miniature`: for the overview's snapshot of a page (no press, no eyes).
  void sync_tile(ui::PanelView& view, Tile& t, const std::optional<std::string>& pressed, std::int64_t now, std::int64_t wall,
                 bool miniature);
  // Show a finished picture of the eyes, and start the next one when `paint`.
  void draw_eyes(ui::PanelView& view, Tile& t, std::int64_t now, bool paint);
  void show_eyes(Tile& t);
  void sync_sheet(ui::PanelView& view);
  // The overview: the header and the cards at once; the pages' pictures one per tick after, from a
  // recycled offscreen page made small (`overview_step`). Full quality; no DRAM skip.
  void sync_details(ui::PanelView& view);
  void sync_takeover(ui::PanelView& view);
  // The assistant tile's face: the background, the clock and the date as the rig has them now, and
  // the message. Every tick, from `eyes`; what has not changed costs nothing.
  void sync_assistant(ui::PanelView& view, Tile& t, std::int64_t now, std::int64_t wall);
  // The assistant's message on its tile: the badge, or the bubble growing (every tick while it grows).
  void sync_message(ui::PanelView& view, Tile& t, std::int64_t now);
  void sync_overview(ui::PanelView& view, bool entered);
  void overview_step(ui::PanelView& view, std::int64_t now);
  void overview_shrink(ui::PanelView& view);

  ui::Fonts& fonts_;
  ui::IconCache icons_;
  lv_obj_t* root_ = nullptr;
  lv_obj_t* rail_ = nullptr;
  Box rail_band_, link_dot_;
  std::vector<RailItem> rail_items_;
  const model::FrameTemplate* template_ = nullptr;
  const model::Profile* profile_ = nullptr;
  std::map<std::string, Page> pages_;
  // Overview cards keep their picture until the page (or a page sharing its entities) changes.
  // Lives outside `pages_` so tearing down a cold page does not forget dirtiness.
  std::map<std::string, bool> overview_dirty_;
  model::PageSpec night_spec_;  // the night face: one assistant tile, boxed by the view
  bool night_shown_ = false;
  bool fonts_warmed_ = false;
  std::string shown_;
  Tile* assistant_ = nullptr;  // the assistant tile on the page shown, if any
  ui::PanelView::EyeStats eye_stats_;
  OverviewStats overview_stats_;
  std::unique_ptr<Sheet> sheet_;
  std::unique_ptr<Overview> overview_;
  std::unique_ptr<Layer> details_, takeover_;
  std::int64_t wall_offset_ = 0;  // wall time minus the tick time, from the last sync
  Worker* worker_ = nullptr;
  bool eyes_half_ = false, eyes_force_ = false;
};

}  // namespace fz::lv
