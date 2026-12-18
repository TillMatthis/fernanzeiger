// The reference renderer: shape sanity, and a preset sheet written as PNG when FZ_RENDER_DIR is set.
#include <cstdlib>
#include <string>

#include "doctest.h"
#include "fz/raster.h"
#include "png.h"
#include "support.h"

using namespace fz;
using namespace fz::motion;
using namespace fz::raster;

namespace {

AssistantMotion bundled() {
  return load_motion(support::read(support::repo("design/motion/assistant-motion.json")));
}

// A rig settled on a preset, with the random idle off.
void settle(RigRuntime& rig, const std::string& preset) {
  rig.blink_enabled = false;
  rig.saccade_enabled = false;
  rig.wander_enabled = false;
  rig.start(0);
  rig.apply_preset(preset, 0);
  rig.advance_to(3000);
}

std::uint8_t luma(std::uint32_t p) {
  return static_cast<std::uint8_t>(((p >> 16) & 0xFF) * 30 / 100 + ((p >> 8) & 0xFF) * 59 / 100 + (p & 0xFF) * 11 / 100);
}

bool dark(const Surface& s, int x, int y) { return luma(s.at(x, y)) < 100; }

}  // namespace

TEST_CASE("raster: the neutral eyes are two dark pills on the cream tile") {
  RigRuntime rig(bundled(), 1);
  settle(rig, "wach_neutral");
  Surface s(368, 368, 0xFF000000u);
  TileScale scale = tile_scale(rig.doc(), 368, 368, 1.0f);
  CHECK(scale.tile_px == doctest::Approx(1.0f));
  CHECK(scale.eye_px == doctest::Approx(1.0f));
  draw_assistant(s, rig, 368, 368, scale, 3000);

  // background corner is cream, rounded away at the very corner
  CHECK(s.at(184, 4) == 0xFFF6EFD3u);
  CHECK(s.at(0, 0) == 0xFF000000u);
  // the pair sits at (0.55,0.56) of the inner box; the eyes are 34 wide, 95 tall, 17 apart
  float px = 16 + rig.pair_x.value() * 336;
  float py = 16 + rig.pair_y.value() * 336;
  int lx = static_cast<int>(px - (17.0f + 34.0f) / 2.0f);
  int rx = static_cast<int>(px + (17.0f + 34.0f) / 2.0f);
  int cy = static_cast<int>(py);
  CHECK(dark(s, lx, cy));
  CHECK(dark(s, rx, cy));
  CHECK_FALSE(dark(s, static_cast<int>(px), cy));  // between the eyes
  CHECK_FALSE(dark(s, lx, cy - 80));               // above the pill
  CHECK(dark(s, lx, cy + 40));                     // inside its lower half
}

TEST_CASE("raster: a sleeping eye is a thin slit") {
  RigRuntime rig(bundled(), 1);
  settle(rig, "schlaeft");
  Surface s(368, 368, 0xFF000000u);
  draw_assistant(s, rig, 368, 368, tile_scale(rig.doc(), 368, 368, 1.0f), 3000);
  int dark_rows = 0;
  int widest = 0;
  for (int y = 0; y < s.height; ++y) {
    int run = 0;
    for (int x = 1; x < s.width - 1; ++x) {
      if (dark(s, x, y) && luma(s.at(x, y)) < 60) ++run;
    }
    if (run > 0) ++dark_rows;
    widest = std::max(widest, run);
  }
  CHECK(dark_rows > 0);
  CHECK(dark_rows < 40);   // a slit, not a pill (95 px tall)
  CHECK(widest > 30);
}

TEST_CASE("raster: night sleep has no card fill and has white eyes") {
  RigRuntime rig(bundled(), 1);
  settle(rig, "schlaeft");
  rig.night = true;
  Surface s(368, 368, 0xFF123456u);
  draw_assistant(s, rig, 368, 368, tile_scale(rig.doc(), 368, 368, 1.0f), 3000);
  CHECK(s.at(184, 4) == 0xFF123456u);
  CHECK(s.at(0, 0) == 0xFF123456u);
  int white = 0;
  for (std::uint32_t pixel : s.pixels) {
    if ((pixel >> 24) != 0 && (pixel & 0x00FFFFFFu) == 0x00FFFFFFu) ++white;
  }
  CHECK(white > 30);
}

TEST_CASE("raster: sleep and doze slits are stadiums, not squashed pills") {
  // Android EyePass.SLIT / drawSlit: identity squash + horizontal pill sized to w·sx × h·sy.
  for (const char* preset : {"schlaeft", "doest", "schlaefrig"}) {
    RigRuntime rig(bundled(), 1);
    settle(rig, preset);
    TileScale scale = tile_scale(rig.doc(), 368, 368, 1.0f);
    EyesFrame frame = eyes_frame(rig, 368, 368, scale, 3000);
    CHECK(frame.left.sx == doctest::Approx(1.0f));
    CHECK(frame.left.sy == doctest::Approx(1.0f));
    CHECK(frame.right.sx == doctest::Approx(1.0f));
    CHECK(frame.right.sy == doctest::Approx(1.0f));
    REQUIRE(frame.left.parts.size() == 1);
    const auto& path = frame.left.parts[0].path;
    REQUIRE(path.n > 4);
    float min_x = 1e30f, max_x = -1e30f, min_y = 1e30f, max_y = -1e30f;
    for (int i = 0; i < path.n; ++i) {
      min_x = std::min(min_x, path.pts[static_cast<std::size_t>(i)].x);
      max_x = std::max(max_x, path.pts[static_cast<std::size_t>(i)].x);
      min_y = std::min(min_y, path.pts[static_cast<std::size_t>(i)].y);
      max_y = std::max(max_y, path.pts[static_cast<std::size_t>(i)].y);
    }
    float bw = max_x - min_x, bh = max_y - min_y;
    CHECK(bw > bh);  // horizontal bar
    // Round ends: a point near the left tip is on-path; the AABB corner is outside.
    float tip_x = min_x;
    float mid_y = (min_y + max_y) / 2.0f;
    float corner_x = min_x;
    float corner_y = min_y;
    auto near = [&](float px, float py) {
      float best = 1e30f;
      for (int i = 0; i < path.n; ++i) {
        float dx = path.pts[static_cast<std::size_t>(i)].x - px;
        float dy = path.pts[static_cast<std::size_t>(i)].y - py;
        best = std::min(best, dx * dx + dy * dy);
      }
      return best;
    };
    CHECK(near(tip_x, mid_y) < 1.0f);
    CHECK(near(corner_x, corner_y) > (bh * 0.2f) * (bh * 0.2f));
  }
}

TEST_CASE("raster: tile buckets and scale follow the Android view") {
  CHECK(tile_bucket(368, 368, 1.0f) == "2x2");
  CHECK(tile_bucket(720, 352, 1.0f) == "4x2");
  CHECK(tile_bucket(1136, 368, 1.0f) == "6x2");
  CHECK(tile_bucket(1280, 800, 1.0f) == "fullscreen");
  CHECK(tile_bucket(368, 176, 1.0f) == "2x1");
  CHECK(tile_bucket(0, 0, 1.0f) == "2x2");
  // wand-7zoll: the 4x2 habitat is 720x352 px on the 1024x600 profile
  AssistantMotion doc = bundled();
  TileScale habitat = tile_scale(doc, 720, 352, 1.0f);
  CHECK(habitat.tile_px == doctest::Approx(352.0f / 368.0f));
  CHECK(habitat.eye_px == doctest::Approx(44.0f / 34.0f * 352.0f / 368.0f));
}

TEST_CASE("raster: nothing is drawn outside the surface, and a tiny eye is skipped") {
  RigRuntime rig(bundled(), 1);
  settle(rig, "wach_neutral");
  Surface s(64, 64, 0xFF112233u);
  draw_eye(s, rig, rig.left, -500, -500, 1.0f, 3000);
  draw_eye(s, rig, rig.left, 32, 32, 0.001f, 3000);
  for (std::uint32_t p : s.pixels) CHECK(p == 0xFF112233u);
}

TEST_CASE("raster: every preset draws without leaving the tile or tripping the sanitizers") {
  const char* dir = std::getenv("FZ_RENDER_DIR");
  AssistantMotion doc = bundled();
  std::vector<std::string> names;
  for (const auto& entry : doc.presets) names.push_back(entry.first);
  REQUIRE(names.size() == 24);

  constexpr int kCols = 6;
  constexpr int kTile = 368;
  Surface sheet(kCols * kTile, (static_cast<int>(names.size()) + kCols - 1) / kCols * kTile, 0xFF202020u);
  int index = 0;
  for (const std::string& name : names) {
    RigRuntime rig(doc, 1);
    settle(rig, name);
    Surface tile(kTile, kTile, 0xFF202020u);
    draw_assistant(tile, rig, kTile, kTile, tile_scale(doc, kTile, kTile, 1.0f), 3000);
    int ox = (index % kCols) * kTile, oy = (index / kCols) * kTile;
    for (int y = 0; y < kTile; ++y) {
      for (int x = 0; x < kTile; ++x) sheet.at(ox + x, oy + y) = tile.at(x, y);
    }
    ++index;
  }
  if (dir != nullptr) {
    CHECK(png::write(std::string(dir) + "/presets.png", sheet));
  }
}
