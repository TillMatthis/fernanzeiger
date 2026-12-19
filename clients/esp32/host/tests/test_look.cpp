// The look shared with Android: tokens.json, icons.json (IconPathTest, IconsContractTest) and the
// sheet and tile geometry of PanelHit.kt (PanelNavTest).
#include <cmath>
#include <fstream>

#include "doctest.h"
#include "fz/icons.h"
#include "fz/model.h"
#include "fz/panel.h"
#include "fz/theme.h"
#include "support.h"

using namespace fz;
using namespace fz::client;

TEST_CASE("theme: the embedded tokens read, with the values PanelTheme.kt has") {
  const theme::Theme& t = theme::builtin();
  CHECK(t.day.bg == 0x12151cu);
  CHECK(t.day.rail == 0x0d1015u);
  CHECK(t.day.accent == 0xffb249u);
  CHECK(t.day.on_indigo == 0xc9c7f2u);
  CHECK(t.night.text == 0x5c4a2au);
  CHECK(t.backdrop == 0x12151cu);
  CHECK(t.backdrop_alpha == 210);
  CHECK(t.regular.clock == 120.0f);
  CHECK(t.regular.clock_l == 96.0f);
  CHECK(t.regular.clock_display_em == doctest::Approx(4.0f));
  CHECK(t.regular.clock_semi_em == doctest::Approx(3.1f));
  CHECK(t.regular.label_size(1, 1) == 13.0f);
  CHECK(t.regular.label_size(2, 1) == 14.0f);
  CHECK(t.regular.label_tracking(1, 1) == doctest::Approx(0.06f));
  CHECK(t.regular.track_value == doctest::Approx(-0.02f));
  CHECK(t.shape.radius == 16);
  CHECK(t.shape.tile_pad == 16);
  // 2×2 clockL is capped to the tile pad on 168 and 176 cells (widest HH:MM).
  const float pad = static_cast<float>(t.shape.tile_pad);
  CHECK(t.regular.clock_size(1, 1, 168.0f, pad) == doctest::Approx(40.0f));
  CHECK(t.regular.clock_size(2, 1, 352.0f, pad) == doctest::Approx(72.0f));
  CHECK(t.regular.clock_size(2, 2, 352.0f, pad) == doctest::Approx(80.0f));   // 168-cell 2-wide
  CHECK(t.regular.clock_size(2, 2, 368.0f, pad) == doctest::Approx(84.0f));   // 176-cell 2-wide
  CHECK(t.regular.clock_size(4, 2, 720.0f, pad) == doctest::Approx(120.0f));
  // Assistant clock: capped so 00:00 fits between the scaled anchor and the right pad.
  // Habitat ref is 760×368 (4×2); base_px=40, anchor_x=24.
  {
    // 4×2 landscape (1024×600 profile): 720×352 tile, sx≈0.947, sy≈0.957.
    const float w4 = 720.0f, h4 = 352.0f;
    const float sx4 = w4 / 760.0f, sy4 = h4 / 368.0f;
    const float nominal4 = 40.0f * sy4;
    const float anchor4 = 24.0f * sx4;
    // Small mode (scale=1): plenty of room, no capping.
    CHECK(t.regular.assistant_clock_size(nominal4, w4, pad, anchor4, 1.0f) == doctest::Approx(nominal4));
    // Large mode (scale=4): still fits on 4×2, no capping.
    CHECK(t.regular.assistant_clock_size(nominal4, w4, pad, anchor4, 4.0f) == doctest::Approx(nominal4));
  }
  {
    // 3×2 portrait (600×1024 profile): 536×352 tile, sx≈0.705, sy≈0.957.
    const float w3 = 536.0f, h3 = 352.0f;
    const float sx3 = w3 / 760.0f, sy3 = h3 / 368.0f;
    const float nominal3 = 40.0f * sy3;
    const float anchor3 = 24.0f * sx3;
    // Small mode (scale=1): fits, no capping.
    CHECK(t.regular.assistant_clock_size(nominal3, w3, pad, anchor3, 1.0f) == doctest::Approx(nominal3));
    // Large mode (scale=4): too narrow, capped so 00:00 stays inside the right pad.
    const float room3 = w3 - pad - anchor3;
    const float capped3 = room3 / (t.regular.clock_display_em * 4.0f);
    CHECK(capped3 < nominal3);
    CHECK(t.regular.assistant_clock_size(nominal3, w3, pad, anchor3, 4.0f) == doctest::Approx(capped3));
  }
  // tints are triples of tokens, unknown names are the off tile
  CHECK(t.tint(std::string("indigo")).bg == t.day.indigo);
  CHECK(t.tint(std::string("indigo")).sub == t.day.on_indigo);
  CHECK(t.tint(std::string("lime")).fg == t.day.ink);
  CHECK(t.tint(std::string("nope")).bg == t.day.surface);
  CHECK(t.tint(std::nullopt).bg == t.day.surface);
  CHECK(t.calendar_color("lime") == 0xd9e84au);
  CHECK(t.calendar_color("aqua") == 0x3f9c95u);
  CHECK(t.calendar_color("aqua", true) == 0x2a6b66u);
  CHECK(t.calendar_color("unknown") == t.day.khaki);
  CHECK(theme::Theme::calendar_ink("amber"));
  CHECK_FALSE(theme::Theme::calendar_ink("indigo"));
  // every font file is in design/fonts
  for (theme::Face face : {theme::Face::Display, theme::Face::Regular, theme::Face::Semi, theme::Face::Bold,
                           theme::Face::Mono}) {
    std::ifstream file(support::repo("design/fonts/" + t.font(face)), std::ios::binary);
    CHECK(file.good());
  }
}

TEST_CASE("theme: a token file without a colour is refused") {
  auto doc = json::parse(support::read(support::repo("design/tokens.json")));
  REQUIRE(doc.ok);
  CHECK(theme::parse(doc.value).theme.has_value());
  auto& day = const_cast<json::Value::Object&>(doc.value.find("color")->find("day")->members());
  day.erase(day.begin());
  auto broken = theme::parse(doc.value);
  CHECK_FALSE(broken.theme.has_value());
  CHECK(broken.error == "bad colour bg");
}

TEST_CASE("icons: paths parse as Android parses them") {
  icons::Icon ops;
  REQUIRE(icons::parse_path("M10 10 h-5 v5", ops));
  REQUIRE(ops.size() == 3);
  CHECK(ops[0].kind == icons::Op::Kind::Move);
  CHECK((ops[1].x == 5.0f && ops[1].y == 10.0f));
  CHECK((ops[2].x == 5.0f && ops[2].y == 15.0f));
  icons::Icon pair;
  REQUIRE(icons::parse_path("M1 2 3 4", pair));
  CHECK(pair[1].kind == icons::Op::Kind::Line);
  CHECK((pair[1].x == 3.0f && pair[1].y == 4.0f));
  icons::Icon arc;
  REQUIRE(icons::parse_path("M10 10 A6 6 0 0 0 6 8", arc));
  CHECK(arc.back().kind == icons::Op::Kind::Cubic);
  CHECK((arc.back().x == 6.0f && arc.back().y == 8.0f));
  // flags without separators (`a2 2 0 00-2.4`), relative cubics and smooth curves
  icons::Icon packed;
  REQUIRE(icons::parse_path("M15.914 4a1.5 1.5 0 00-2.474-1.561l-9 9", packed));
  CHECK(packed.back().kind == icons::Op::Kind::Line);
  icons::Icon bad;
  std::string why;
  CHECK_FALSE(icons::parse_path("10 10", bad, &why));
  CHECK(why == "path does not start with a command");
  CHECK_FALSE(icons::parse_path("M10", bad, &why));
  CHECK_FALSE(icons::parse_path("M1 1 X2 2", bad, &why));
}

TEST_CASE("icons: every icon of icons.json reads and stays in the view box") {
  const icons::IconSet& set = icons::IconSet::builtin();
  CHECK(set.names().size() == 22);
  CHECK(set.view_box() == 24.0f);
  CHECK(set.stroke() == 2.0f);
  for (const std::string& name : set.names()) {
    const icons::Icon* icon = set.get(name);
    REQUIRE(icon != nullptr);
    CHECK_FALSE(icon->empty());
    bool inside = true;
    for (const icons::Op& op : *icon) {
      for (float v : {op.x, op.y, op.c1x, op.c1y, op.c2x, op.c2y}) inside = inside && v >= -2.0f && v <= 26.0f;
    }
    CHECK_MESSAGE(inside, name);
  }
  CHECK(set.for_kind("light", std::nullopt) == set.get("lightbulb"));
  CHECK(set.for_kind("light", std::string("sofa")) == set.get("sofa"));
  CHECK(set.for_kind("light", std::string("no-such-icon")) == set.get("lightbulb"));
  CHECK(set.for_kind("cover_group", std::nullopt) == set.get("blinds"));
  CHECK(set.for_kind("sensor", std::nullopt) == set.get("gauge"));
  CHECK(set.for_kind("binary_sensor", std::nullopt) == set.get("gauge"));
  CHECK(set.for_kind("clock", std::nullopt) == nullptr);
}

TEST_CASE("icons: the x is a stroked cross with anti-aliased edges") {
  const icons::Icon* x = icons::IconSet::builtin().get("x");
  REQUIRE(x != nullptr);
  icons::Mask mask = icons::rasterize(*x, 24);
  REQUIRE(mask.size == 24);
  auto at = [&](int px, int py) { return mask.alpha[static_cast<std::size_t>(py * 24 + px)]; };
  CHECK(at(11, 11) == 255);  // the crossing
  CHECK(at(0, 0) == 0);      // outside the strokes
  CHECK(at(0, 23) == 0);
  CHECK(at(12, 2) == 0);     // between the arms
  // the strokes are symmetric about both diagonals
  int asymmetric = 0, partial = 0;
  for (int py = 0; py < 24; ++py) {
    for (int px = 0; px < 24; ++px) {
      if (std::abs(static_cast<int>(at(px, py)) - static_cast<int>(at(py, px))) > 1) ++asymmetric;
      if (at(px, py) > 0 && at(px, py) < 255) ++partial;
    }
  }
  CHECK(asymmetric == 0);
  CHECK(partial > 20);
  // the stroke scales with the icon: twice the size, about four times the ink
  icons::Mask big = icons::rasterize(*x, 48);
  long ink24 = 0, ink48 = 0;
  for (std::uint8_t a : mask.alpha) ink24 += a;
  for (std::uint8_t a : big.alpha) ink48 += a;
  CHECK(static_cast<double>(ink48) / static_cast<double>(ink24) == doctest::Approx(4.0).epsilon(0.1));
  CHECK(icons::rasterize(*x, 0).alpha.empty());
}

TEST_CASE("sheets: on the Android panel they are where PanelHit.kt puts them") {
  const model::Profile& p = *model::Profiles::builtin().find("wall-1280x800");
  panel::Sheets s = panel::sheets(p);
  CHECK((s.overlay.left == 304.0f && s.overlay.top == 120.0f && s.overlay.right == 1088.0f && s.overlay.bottom == 680.0f));
  CHECK((s.details.top == 180.0f && s.details.bottom == 620.0f));
  model::Rect close = s.close(s.overlay);
  CHECK((close.left == 1088.0f - 32.0f - 64.0f && close.top == 152.0f && close.width() == 64.0f));
  model::Rect slider = s.slider();
  CHECK((slider.left == 336.0f && slider.top == 232.0f && slider.right == 496.0f && slider.bottom == 648.0f));
  auto presets = s.preset_boxes(5);
  REQUIRE(presets.size() == 5);
  CHECK(presets.front().left == 536.0f);
  CHECK(presets.back().right == 1056.0f);
  CHECK(presets.front().height() == 64.0f);
  auto heat = s.heat_presets(3);
  CHECK(heat.front().top == presets.front().top - 76.0f);
  CHECK(s.heat_slider(3).bottom == heat.front().top - 16.0f);
}

TEST_CASE("sheets: on the 7 inch panel they fit the screen and the content area") {
  const model::Profile& p = *model::Profiles::builtin().find("wall-1024x600");
  panel::Sheets s = panel::sheets(p);
  CHECK(s.overlay.width() == 784.0f);
  CHECK(s.overlay.top == 32.0f);
  CHECK(s.overlay.bottom == 568.0f);
  CHECK(s.overlay.left >= static_cast<float>(p.cell_x(0)));
  CHECK(s.overlay.right <= static_cast<float>(p.cell_x(0) + p.span(p.grid.cols)));
  CHECK((s.overlay.left + s.overlay.right) / 2.0f == static_cast<float>(p.cell_x(0)) + static_cast<float>(p.span(p.grid.cols)) / 2.0f);
  CHECK(s.details.height() == 440.0f);
  CHECK(s.heat_slider(3).height() > 200.0f);
}

TEST_CASE("tiles: a dimmer value opens the overlay, a switch toggles anywhere (PanelNavTest)") {
  model::WidgetSpec spots;
  spots.kind = "light";
  spots.w = 2;
  spots.h = 1;
  model::Rect box{128.0f, 408.0f, 128.0f + 368.0f, 408.0f + 176.0f};
  CHECK(panel::tile_action(spots, box, true, false, 168.0f, 408.0f + 160.0f).kind == panel::TileAction::Kind::Adjust);
  CHECK(panel::tile_action(spots, box, true, false, 168.0f, 408.0f + 30.0f).kind == panel::TileAction::Kind::Toggle);
  CHECK(panel::tile_action(spots, box, false, false, 168.0f, 408.0f + 160.0f).kind == panel::TileAction::Kind::Toggle);
  CHECK(panel::tile_action(spots, box, true, true, 168.0f, 408.0f + 160.0f).kind == panel::TileAction::Kind::None);
  CHECK(panel::tile_action(spots, box, true, false, 10.0f, 10.0f).kind == panel::TileAction::Kind::None);
  model::WidgetSpec scene = spots;
  scene.kind = "scene";
  CHECK(panel::tile_action(scene, box, false, false, 168.0f, 420.0f).kind == panel::TileAction::Kind::None);

  model::WidgetSpec large = spots;
  large.h = 2;
  model::Rect big{128.0f, 24.0f, 496.0f, 392.0f};
  auto pills = panel::preset_boxes(big, 3);
  auto preset = panel::tile_action(large, big, true, false, pills[2].left + 4.0f, pills[2].top + 4.0f);
  CHECK(preset.kind == panel::TileAction::Kind::Preset);
  CHECK(preset.percent == 100);
  CHECK(panel::tile_action(large, big, true, false, 200.0f, 24.0f + 100.0f).kind == panel::TileAction::Kind::Adjust);
  CHECK(panel::tile_action(large, big, true, false, 200.0f, 24.0f + 30.0f).kind == panel::TileAction::Kind::Toggle);
}

TEST_CASE("tiles: pills, the climate band and the week calendar") {
  model::Rect box{0.0f, 0.0f, 368.0f, 176.0f};
  auto pills = panel::preset_boxes(box, 3);
  REQUIRE(pills.size() == 3);
  CHECK((pills[0].left == 16.0f && pills[0].bottom == 160.0f && pills[0].top == 112.0f));
  CHECK(pills[2].right == 352.0f);
  CHECK(pills[1].left - pills[0].right == doctest::Approx(8.0f));
  CHECK(panel::preset_boxes(box, 0).empty());
  model::Rect band = panel::climate_band(box);
  CHECK((band.top == 112.0f && band.bottom == 176.0f));
  model::Rect week{128.0f, 24.0f, 1264.0f, 776.0f};
  auto chips = panel::week_pills(week, 4);
  CHECK(chips.back().right == 1248.0f);
  CHECK(chips.front().width() == 156.0f);
  auto days = panel::week_day_boxes(week);
  REQUIRE(days.size() == 7);
  CHECK(days.front().left == panel::week_grid(week).left);
  CHECK(days.back().right == doctest::Approx(panel::week_grid(week).right));
  CHECK(days[0].top == 24.0f + 88.0f);
  CHECK_FALSE(panel::week_stacked(week));
  // a narrow week (portrait) puts the pills in a row under the title, all inside the box
  model::Rect narrow{32.0f, 16.0f, 568.0f, 920.0f};
  CHECK(panel::week_stacked(narrow));
  auto row = panel::week_pills(narrow, 4);
  REQUIRE(row.size() == 4);
  CHECK(row.front().left == 48.0f);
  CHECK(row.back().right <= narrow.right - 16.0f);
  for (std::size_t i = 1; i < row.size(); ++i) {
    CHECK(row[i].left >= row[i - 1].right);
    CHECK(row[i].top == row[0].top);
  }
  CHECK(row[0].top > narrow.top + 48.0f);  // below the title
  auto narrow_days = panel::week_day_boxes(narrow);
  CHECK(narrow_days[0].top >= row[0].bottom);
  CHECK(panel::week_grid(narrow).top >= narrow_days[0].bottom);
}

TEST_CASE("motion: the panel ease is cubic-bezier(0.2, 0, 0, 1)") {
  CHECK(panel::ease(0.0f) == 0.0f);
  CHECK(panel::ease(1.0f) == 1.0f);
  CHECK(panel::ease(-1.0f) == 0.0f);
  CHECK(panel::ease(0.5f) > 0.8f);  // fast out, long settle
  float previous = 0.0f;
  bool rising = true;
  for (int i = 1; i <= 20; ++i) {
    float v = panel::ease(static_cast<float>(i) / 20.0f);
    rising = rising && v >= previous;
    previous = v;
  }
  CHECK(rising);
  CHECK(panel::progress(100, 100, 150) == 0.0f);
  CHECK(panel::progress(250, 100, 150) == 1.0f);
  CHECK(panel::progress(5, 0, 0) == 1.0f);
}

TEST_CASE("sheets: the dimmer presets wrap into two rows on a narrow sheet, one row elsewhere") {
  const model::Profile& portrait = *model::Profiles::builtin().find("wall-600x1024");
  panel::Sheets narrow = panel::sheets(portrait);
  auto boxes = narrow.preset_boxes(5);
  REQUIRE(boxes.size() == 5);
  for (const auto& b : boxes) {
    CHECK(b.width() >= 80.0f);
    CHECK((b.left >= narrow.overlay.left && b.right <= narrow.overlay.right && b.bottom <= narrow.overlay.bottom));
  }
  CHECK(boxes[0].top == boxes[2].top);        // three in the first row
  CHECK(boxes[3].top > boxes[0].bottom);      // two in the second
  CHECK(boxes[3].left == boxes[0].left);
  CHECK(boxes[4].bottom == narrow.overlay.bottom - 32.0f);
  for (const char* id : {"wall-1280x800", "wall-1024x600"}) {
    panel::Sheets wide = panel::sheets(*model::Profiles::builtin().find(id));
    auto row = wide.preset_boxes(5);
    for (const auto& b : row) CHECK(b.top == row[0].top);
  }
}
