// The look every client draws with, read from design/tokens.json (embedded at build time):
// colours, tile tints, the calendar palette, font roles, the type scale and the shape constants.
// Mirrors PanelTheme.kt; DesignTokensTest pins that file against the same tokens.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "fz/json.h"

namespace fz::theme {

// 0xRRGGBB.
using Color = std::uint32_t;

// A tile tint: background, foreground and secondary text.
struct Ink {
  Color bg = 0, fg = 0, sub = 0;
};

enum class Face { Display, Regular, Semi, Bold, Mono };

struct Palette {
  Color bg = 0, rail = 0, surface = 0, surface2 = 0, text = 0, muted = 0, accent = 0, cream = 0, ink = 0;
  Color indigo = 0, khaki = 0, lime = 0, magenta = 0, teal = 0, critical = 0;
  Color on_accent = 0, on_cream = 0, on_lime = 0, on_indigo = 0;
};

struct NightPalette {
  Color bg = 0, text = 0, muted = 0, accent = 0, critical = 0;
};

// Sizes in px and tracking in em, for one `type_scale`.
struct TypeScale {
  float clock = 0, clock_night = 0, clock_m = 0, clock_l = 0, title = 0, title_critical = 0;
  float value_xl = 0, value_l = 0, value = 0, unit = 0, unit_xl = 0, name = 0, body = 0, label = 0;
  float label_compact = 0, button = 0, button_overlay = 0, button_critical = 0, rail_label = 0, overview_name = 0;
  float track_label = 0, track_label_compact = 0, track_button = 0, track_rail = 0, track_value = 0;
  // type.clockFit: worst-case HH:MM advance / font px (Display vs Semi).
  float clock_display_em = 4.0f, clock_semi_em = 3.1f;

  // A 1x1 tile uses the compact label.
  float label_size(int cols, int rows) const { return cols == 1 && rows == 1 ? label_compact : label; }
  float label_tracking(int cols, int rows) const { return cols == 1 && rows == 1 ? track_label_compact : track_label; }

  // Nominal clock face for the span (Display when cols >= 2, else Semi value).
  float clock_nominal(int cols, int rows) const {
    if (cols >= 4 && rows >= 2) return clock;
    if (rows >= 2 && cols >= 2) return clock_l;
    if (cols >= 2) return clock_m;
    return value;
  }

  // Span token, capped so 00:00 fits inside tileWidth − 2·tilePad on this profile's cell size.
  float clock_size(int cols, int rows, float tile_width, float tile_pad) const {
    float nominal = clock_nominal(cols, rows);
    float em = cols >= 2 ? clock_display_em : clock_semi_em;
    if (em <= 0.0f) return nominal;
    float room = tile_width - 2.0f * tile_pad;
    if (room <= 0.0f) return nominal;
    float capped = room / em;
    return capped < nominal ? capped : nominal;
  }

  // Assistant clock face, capped so 00:00 fits between the scaled anchor and the right pad.
  // nominal_px is the uncapped font size (habitat.base_px * sy), anchor_x the scaled anchor
  // offset (habitat.anchor_x * sx), clock_scale the current rig clock scale. Returns the font
  // size to draw at; the caller's scale transform then brings it to nominal_px * clock_scale
  // when there is room, or less when the tile is too narrow.
  float assistant_clock_size(float nominal_px, float tile_width, float tile_pad, float anchor_x,
                             float clock_scale) const {
    if (clock_display_em <= 0.0f || clock_scale <= 0.0f) return nominal_px;
    float room = tile_width - tile_pad - anchor_x;
    if (room <= 0.0f) return nominal_px;
    float capped = room / (clock_display_em * clock_scale);
    return capped < nominal_px ? capped : nominal_px;
  }
};

struct Shape {
  int unit = 8, tile_pad = 16, overlay_pad = 32, radius = 16, radius_sm = 8;
};

struct Theme {
  Palette day;
  NightPalette night;
  Color backdrop = 0;
  int backdrop_alpha = 255;
  TypeScale regular;
  Shape shape;
  // Font file of each face, relative to design/fonts.
  std::string font_file[5];

  const std::string& font(Face face) const { return font_file[static_cast<int>(face)]; }
  // The tint of a tile by token name; anything unknown is the off tile.
  Ink tint(const std::optional<std::string>& name) const;
  Ink on_light() const { return {day.accent, day.ink, day.on_accent}; }
  Ink off_tile() const { return {day.surface, day.text, day.muted}; }
  // Calendar colours by name; anything unknown is khaki. `lime` is the lighter calendar lime.
  Color calendar_color(const std::string& name, bool night_mode = false) const;
  // Light calendar colours take ink text.
  static bool calendar_ink(const std::string& name) { return name == "lime" || name == "amber" || name == "cream"; }
  const TypeScale& type(const std::string& scale) const;

  Color calendar_lime = 0, aqua_day = 0, aqua_night = 0;
};

struct ThemeResult {
  std::optional<Theme> theme;
  std::string error;
};

// Read tokens.json. Every colour and size the clients use has to be present.
ThemeResult parse(const json::Value& tokens);

// The tokens built into the firmware.
const Theme& builtin();

}  // namespace fz::theme
