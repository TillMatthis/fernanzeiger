// Draws the assistant's eyes into a pixel buffer, with anti-aliasing and no GPU: the reference
// renderer. The shapes, the Minkowski-rounded fill and the outline ring follow the Android
// drawing (AssistantView.kt, EyeGeometry.kt). Each pixel is covered by a signed distance to the
// silhouette in the eye's own space; under a squash the distance is converted to device pixels
// along its gradient, so a flattened eye keeps a clean edge.
//
// This is the readable version. A faster one (analytic shapes, dirty rectangles) can replace it
// and has to match its output in the image tests.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "fz/rig.h"

namespace fz::raster {

// A rectangle of whole pixels, left and top included, right and bottom not.
struct IntRect {
  int left = 0, top = 0, right = 0, bottom = 0;
  bool empty() const { return right <= left || bottom <= top; }
  int width() const { return right - left; }
  int height() const { return bottom - top; }
  bool operator==(const IntRect& o) const {
    return left == o.left && top == o.top && right == o.right && bottom == o.bottom;
  }
  IntRect united(const IntRect& o) const {
    if (empty()) return o;
    if (o.empty()) return *this;
    return {left < o.left ? left : o.left, top < o.top ? top : o.top, right > o.right ? right : o.right,
            bottom > o.bottom ? bottom : o.bottom};
  }
};

// 0xAARRGGBB, straight alpha, rows top to bottom. An opaque surface (the default) is treated as
// opaque by blend(); a transparent one keeps its alpha, to be laid over something else.
struct Surface {
  int width = 0;
  int height = 0;
  bool transparent = false;
  std::vector<std::uint32_t> pixels;

  Surface() = default;
  Surface(int w, int h, std::uint32_t color = 0xFF000000u)
      : width(w), height(h), pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), color) {}

  std::uint32_t& at(int x, int y) {
    return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
  }
  std::uint32_t at(int x, int y) const {
    return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
  }
  void fill(std::uint32_t color) { std::fill(pixels.begin(), pixels.end(), color); }
};

// Source-over of `color` at `alpha` (0..1) onto the pixel. The surface is treated as opaque.
void blend(Surface& surface, int x, int y, std::uint32_t color, float alpha);

// A rounded rectangle in one color, anti-aliased. Used for the tile background.
void fill_round_rect(Surface& surface, float left, float top, float right, float bottom, float radius,
                     std::uint32_t color);

// Px per dp for a tile: `tile_px` scales the layout, `eye_px` scales the eyes.
struct TileScale {
  float tile_px = 1.0f;
  float eye_px = 1.0f;
};

// Size bucket of a tile ("2x1", "2x2", "4x2", "6x2", "fullscreen") and the scale the Android
// view derives from it.
std::string tile_bucket(int width_px, int height_px, float density);
TileScale tile_scale(const fz::motion::AssistantMotion& doc, int width_px, int height_px, float density);

// One eye at (cx, cy), `eye_px` pixels per dp. Draws nothing when it is under a pixel.
void draw_eye(Surface& surface, const fz::motion::RigRuntime& rig, const fz::motion::EyePose& eye,
              float cx, float cy, float eye_px, std::int64_t now);

// The pixels of the tile (px, from its top left) that the two eyes can touch now, clipped to the tile.
// Empty when no eye is visible.
IntRect eyes_bounds(const fz::motion::RigRuntime& rig, float width, float height, const TileScale& scale,
                    std::int64_t now);

// The eyes alone, over transparent pixels, into a transparent `surface` that holds the tile's `area`
// (from eyes_bounds) and has been cleared to 0. The UI lays it over the tile's background.
void draw_eyes_only(Surface& surface, const IntRect& area, const fz::motion::RigRuntime& rig, float width,
                    float height, const TileScale& scale, std::int64_t now);

// The tile: background, then both eyes at the pair position. The clock and the z glyphs are text
// and belong to the UI layer.
void draw_assistant(Surface& surface, const fz::motion::RigRuntime& rig, float width, float height,
                    const TileScale& scale, std::int64_t now);

}  // namespace fz::raster
