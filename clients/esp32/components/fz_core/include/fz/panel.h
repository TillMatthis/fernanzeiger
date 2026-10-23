// The decisions behind a tap, and the page chrome (rail and overview) laid out from a screen
// profile. Ported from PanelHit.kt without its 1280x800 constants: geometry comes from the
// Profile, and the hit testing itself is the UI toolkit's job (each pill is a widget there), so
// what stays here is which button means what.
#pragma once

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

// Space above the first rail icon and between icons, in px. Design constants of the rail.
constexpr int kRailPadY = 24;
constexpr int kRailGap = 8;

struct RailSlot {
  std::string page, label, icon;
  bool overview = false;
  model::Rect box;
};

// The rail of a template laid out on a profile: the pages top to bottom while they fit, and the
// overview button at the bottom. Empty when the profile has no rail.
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

}  // namespace fz::client::panel
