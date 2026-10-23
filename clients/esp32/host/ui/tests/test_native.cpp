// The panel built from LVGL objects (fz_lv, docs/esp32-rendering.md): it looks like the drawn panel,
// a tap redraws only the tile it changed, and redrawing only what changed leaves nothing behind.
#include <algorithm>
#include <cstdlib>
#include <string>

#include "../stage.h"
#include "doctest.h"

namespace {

using fz::model::Rect;

std::string repo() { return FZ_REPO_ROOT; }
std::string portrait() { return repo() + "/protocol/templates/wand-7zoll-hochkant.json"; }

int differing(const pngio::Image& a, const pngio::Image& b, int tolerance) {
  int count = 0;
  for (std::size_t i = 0; i + 2 < a.rgb.size(); i += 3) {
    int d = 0;
    for (std::size_t c = 0; c < 3; ++c) d = std::max(d, std::abs(static_cast<int>(a.rgb[i + c]) - static_cast<int>(b.rgb[i + c])));
    if (d > tolerance) ++count;
  }
  return count;
}

void rail_tap(host::Stage& s, std::size_t i) {
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  s.tap((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2);
}

void rest(host::Stage& s) {
  for (int i = 0; i < 150; ++i) s.frame();  // the eyes come to rest
}

}  // namespace

TEST_CASE("native: each page looks like the drawn one") {
  host::Stage drawn(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024");
  host::Stage native(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  rest(drawn);
  rest(native);
  // Home: every kind on it is native. Text, tiles and eyes come from the same fonts, tokens and
  // rasterizer, so the pictures agree but for anti-aliasing at the edges.
  int bad = differing(drawn.shoot(), native.shoot(), 40);
  int allowed = drawn.width() * drawn.height() / 200;  // 0.5 %
  CHECK_MESSAGE(bad <= allowed, "home: " << bad << " pixels differ (allowed " << allowed << ")");
}

TEST_CASE("native: the rail shows pages, and a tap redraws only the tile it changes") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  rest(s);
  REQUIRE(s.native() != nullptr);
  CHECK(s.native()->shown_page() == "home");
  rail_tap(s, 1);
  s.frame();
  CHECK(s.native()->shown_page() == "licht");
  rail_tap(s, 0);
  rest(s);
  CHECK(s.native()->shown_page() == "home");

  const fz::model::PageSpec* home = s.app().nav().frame_template()->page("home");
  REQUIRE(home != nullptr);
  const fz::model::WidgetSpec* light = nullptr;
  for (const auto& w : home->widgets) {
    if (w.kind == "light") light = &w;
  }
  REQUIRE(light != nullptr);
  Rect tile = s.rect(light->col, light->row, light->w, light->h);
  pngio::Image before = s.shoot();
  s.take_flushed();
  s.tap((tile.left + tile.right) / 2, tile.top + 24);  // the toggle area
  for (int i = 0; i < 5; ++i) s.frame();
  std::vector<lv_area_t> drawn = s.take_flushed();
  REQUIRE_FALSE(drawn.empty());
  // LVGL adds a pixel around a rounded box for its anti-aliased edge.
  int left = static_cast<int>(tile.left) - 1, top = static_cast<int>(tile.top) - 1;
  int right = static_cast<int>(tile.right) + 1, bottom = static_cast<int>(tile.bottom) + 1;
  for (const lv_area_t& a : drawn) {
    CHECK_MESSAGE((a.x1 >= left && a.y1 >= top && a.x2 < right && a.y2 < bottom),
                  "drew " << a.x1 << "," << a.y1 << ".." << a.x2 << "," << a.y2 << " outside the light tile");
  }
  // and the tile did change: the light was on (amber) and is off now
  pngio::Image after = s.image();
  int cx = static_cast<int>((tile.left + tile.right) / 2), cy = static_cast<int>((tile.top + tile.bottom) / 2);
  CHECK(before.pixel(cx, cy) != after.pixel(cx, cy));
}

TEST_CASE("native: redrawing only what changed leaves nothing behind, and the eyes are the current ones") {
  // The same moods and page switches on the drawn panel and on the native one.
  host::Stage drawn(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024");
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  for (host::Stage* stage : {&drawn, &s}) {
    stage->frame();
    for (const char* preset : {"freut_sich", "wuetend", "wach_neutral", "freut_sich"}) {
      fz::proto::Assistant cue;
      cue.preset = preset;
      stage->session().on_text(stage->hub().text(cue));
      for (int i = 0; i < 20; ++i) stage->frame();
    }
    rail_tap(*stage, 1);
    stage->frame();
    rail_tap(*stage, 0);
    rest(*stage);
  }
  pngio::Image partial = s.image();
  pngio::Image full = s.shoot();
  int bad = differing(partial, full, 8);
  CHECK_MESSAGE(bad <= 16, bad << " pixels differ between the partial and the full redraw");
  // A full redraw shows the eye picture the renderer holds; the drawn panel rasterizes the rig as it
  // is now. They agree only if the native eyes followed every move.
  int stale = differing(full, drawn.shoot(), 40);
  int allowed = s.width() * s.height() / 200;
  CHECK_MESSAGE(stale <= allowed, stale << " pixels differ from the drawn panel (allowed " << allowed << ")");
}
