// The Lucide icons of design/icons/lucide/icons.json (embedded at build time): the SVG path subset
// Lucide uses, parsed into absolute moves, lines and cubics (arcs and quadratics become cubics),
// and a stroke rasterizer that turns an icon into an anti-aliased coverage mask. Port of
// IconPath.kt; the drawing matches Android's round-capped, round-joined stroke.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fz/json.h"

namespace fz::icons {

struct Op {
  enum class Kind { Move, Line, Cubic, Close };
  Kind kind = Kind::Move;
  float c1x = 0, c1y = 0, c2x = 0, c2y = 0;  // cubic controls
  float x = 0, y = 0;                        // end point (Move, Line, Cubic)
};

using Icon = std::vector<Op>;

// Parse an SVG path `d` (M L H V C S Q T A Z, absolute and relative) and append it to `out`.
// False with a reason on text Lucide never writes.
bool parse_path(std::string_view d, Icon& out, std::string* error = nullptr);
Icon circle(float cx, float cy, float r);
Icon round_rect(float x, float y, float w, float h, float rx);

class IconSet {
 public:
  const Icon* get(const std::string& name) const;
  // The template's icon when it names one, else the default for the widget kind.
  const Icon* for_kind(const std::string& kind, const std::optional<std::string>& icon) const;
  float view_box() const { return view_box_; }
  float stroke() const { return stroke_; }
  std::vector<std::string> names() const;

  static std::optional<IconSet> parse(const json::Value& doc, std::string* error = nullptr);
  static const IconSet& builtin();

 private:
  std::map<std::string, Icon> icons_;
  std::map<std::string, std::string> kind_default_;
  float view_box_ = 24;
  float stroke_ = 2;
};

// One byte of coverage per pixel, `size` x `size`, rows top to bottom.
struct Mask {
  int size = 0;
  std::vector<std::uint8_t> alpha;
};

// The icon stroked at `size` px: the view box scaled to the square, the stroke scaled with it.
Mask rasterize(const Icon& icon, int size, float view_box = 24, float stroke = 2);

}  // namespace fz::icons
