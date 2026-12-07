// The decisions behind a tap and the geometry the panel draws and hit-tests with: the rail, the
// overview, the preset pills, the overlay sheets and the week calendar, laid out from a screen
// profile. Ported from PanelHit.kt without its 1280x800 constants: what is a screen position on
// Android is placed from the Profile here, what is relative to a tile box stays as it was.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "fz/boards.h"
#include "fz/controls.h"
#include "fz/model.h"

namespace fz::client::panel {

// ---- what a tap means ----

// A tile that opens the details sheet on a long press.
bool opens_details(const std::string& kind);
// The habitat tile. The template kind is still open; both names are accepted.
bool opens_assistant(const std::string& kind);

// Preset levels of a dimmer, in percent: `options.presets`, else 0/50/100 on a tile and
// 0/25/50/75/100 in the overlay.
std::vector<int> large_presets(const model::WidgetSpec& widget);
std::vector<int> overlay_presets(const model::WidgetSpec& widget);

// Buttons on a cover tile, in order. Only tiles at least two cells wide have them:
// `options.buttons` when it names known operations, else open/stop/close (open/close for a group).
std::vector<CoverOp> cover_buttons(const model::WidgetSpec& widget);

// A scene tile runs its scene. For a scene bar `index` is the pill. An id that starts with TODO
// stays inert.
std::optional<std::string> scene_target(const model::WidgetSpec& widget, int index = 0);

// What a cover tile does: button `button` (an index into cover_buttons), or, for a tile without
// buttons, stop while moving and else flip. Nothing happens while no cover of the tile is usable
// or while an id is still TODO. The ids come back so a group sends one command per member.
struct CoverAction {
  CoverOp op;
  std::vector<std::string> entity_ids;
};
std::optional<CoverAction> cover_action(const model::WidgetSpec& widget,
                                        const std::map<std::string, CoverFace>& covers, int button = -1);

// A dimmer level from a vertical slider: the top is full, the bottom is off.
int brightness_at(float slider_top, float slider_bottom, float y);

// ---- the rail ----

// Space before the first rail icon and between icons, in px, along the rail (down a left rail,
// across a top or bottom one). Design constants of the rail.
constexpr int kRailPadY = 24;
constexpr int kRailGap = 8;

struct RailSlot {
  std::string page, label, icon;
  bool overview = false;
  model::Rect box;
};

// The rail of a template laid out on a profile: the pages from the start of the rail while they fit
// (top to bottom on a left rail, left to right on a top or bottom rail), and the overview button at
// the far end. Empty when the profile has no rail.
std::vector<RailSlot> rail(const model::FrameTemplate& tmpl, const model::Profile& profile);

// ---- the overview ----

struct OverviewCard {
  const model::PageSpec* page;
  model::Rect outer;
  model::Rect preview;
};

constexpr int kOverviewHeader = 64;
constexpr int kOverviewGap = 24;
// One card per page, in up to four columns, below the header.
std::vector<OverviewCard> overview_cards(const std::vector<model::PageSpec>& pages, const model::Profile& profile);
float overview_card_top(const model::Profile& profile);

// ---- tiles ----

// What a tap at (x, y) does on a light or switch tile `box`.
struct TileAction {
  enum class Kind { None, Toggle, Adjust, Preset };
  Kind kind = Kind::None;
  int percent = 0;  // Preset
};
TileAction tile_action(const model::WidgetSpec& widget, const model::Rect& box, bool dimmer, bool unavailable,
                       float x, float y);

// Pills along the bottom of a tile: presets, scene pills, cover buttons.
std::vector<model::Rect> preset_boxes(const model::Rect& box, int count, float height = 48.0f);
// The indoor band at the bottom of a weather tile with `options.climate`.
model::Rect climate_band(const model::Rect& box);

bool contains(const model::Rect& box, float x, float y);

// ---- the week calendar ----

// A week widget narrower than 700 px (portrait) is stacked: title, then a row of pills, then the days.
bool week_stacked(const model::Rect& box);
std::vector<model::Rect> week_pills(const model::Rect& box, int count);
model::Rect week_grid(const model::Rect& box);
std::vector<model::Rect> week_day_boxes(const model::Rect& box);

// ---- overlay sheets ----

// The dimmer and heating sheet, and the details sheet: 784 px wide (less on a narrower grid),
// centred on the content area, 560 and 440 px high (less on a lower screen).
struct Sheets {
  model::Rect overlay;
  model::Rect details;
  model::Rect close(const model::Rect& panel) const;
  model::Rect slider() const;
  std::vector<model::Rect> preset_boxes(int count) const;
  std::vector<model::Rect> heat_modes(int count) const;
  std::vector<model::Rect> heat_presets(int count) const;
  model::Rect heat_slider(int preset_count) const;
};
Sheets sheets(const model::Profile& profile);

// ---- motion ----

// cubic-bezier(0.2, 0, 0, 1), the panel's ease for opacity and position (Motion.kt).
float ease(float t);
float progress(std::int64_t now, std::int64_t start, std::int64_t duration);
constexpr std::int64_t kPressMs = 150;
constexpr std::int64_t kFadeMs = 150;
constexpr std::int64_t kOverlayInMs = 180;
constexpr std::int64_t kOverlayOutMs = 150;
constexpr float kSlidePx = 16.0f;

}  // namespace fz::client::panel
