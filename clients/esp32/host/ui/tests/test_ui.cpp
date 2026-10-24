// The panel rendered headless. Each widget kind at each span it has on the demo templates is
// compared with a picture in ui/golden/ (FZ_UPDATE_GOLDEN=1 writes them anew; look at the diff
// before committing). The behaviour checks drive the app with touches and read what the session
// sends to the hub.
#include <cstdlib>
#include <string>

#include "../stage.h"
#include "doctest.h"

namespace {

using fz::model::Rect;

std::string repo() { return FZ_REPO_ROOT; }

// Pixels whose channels differ by more than `tolerance`.
int differing(const pngio::Image& a, const pngio::Image& b, int tolerance) {
  int count = 0;
  for (std::size_t i = 0; i + 2 < a.rgb.size(); i += 3) {
    int d = 0;
    for (std::size_t c = 0; c < 3; ++c) d = std::max(d, std::abs(static_cast<int>(a.rgb[i + c]) - static_cast<int>(b.rgb[i + c])));
    if (d > tolerance) ++count;
  }
  return count;
}

pngio::Image crop(const pngio::Image& image, const Rect& r) {
  return image.crop(static_cast<int>(r.left), static_cast<int>(r.top), static_cast<int>(r.width()), static_cast<int>(r.height()));
}

// Compare with ui/golden/<name>.png. Anti-aliasing may move a few edge pixels between compilers;
// more than 0.05 % of the picture (at least 16 pixels) is a change.
void golden(const pngio::Image& actual, const std::string& name) {
  std::string path = repo() + "/clients/esp32/host/ui/golden/" + name + ".png";
  if (std::getenv("FZ_UPDATE_GOLDEN") != nullptr) {
    REQUIRE(pngio::write(path, actual));
    return;
  }
  pngio::Image expected;
  REQUIRE_MESSAGE(pngio::read(path, expected), "no picture " << path << ": run fz_ui_tests with FZ_UPDATE_GOLDEN=1");
  REQUIRE(expected.width == actual.width);
  REQUIRE(expected.height == actual.height);
  int bad = differing(expected, actual, 40);
  int allowed = std::max(16, actual.width * actual.height / 2000);
  if (bad > allowed) {
    const char* dir = std::getenv("FZ_RENDER_DIR");
    std::string out = std::string(dir != nullptr ? dir : ".") + "/" + name + ".actual.png";
    pngio::write(out, actual);
    FAIL_CHECK(name << ": " << bad << " pixels differ (allowed " << allowed << "), wrote " << out);
  }
}

std::uint32_t at(const pngio::Image& image, float x, float y) { return image.pixel(static_cast<int>(x), static_cast<int>(y)); }

const fz::theme::Palette& colours() { return fz::theme::builtin().day; }

// The commands the session sent since the last call.
std::vector<fz::proto::Command> commands(host::Stage& s) {
  std::vector<fz::proto::Command> out;
  for (const fz::client::Action& a : s.session().take_actions()) {
    if (a.kind != fz::client::Action::Kind::Send) continue;
    auto parsed = fz::proto::parse(a.text);
    if (!parsed.ok()) continue;
    if (const auto* c = std::get_if<fz::proto::Command>(&parsed.envelope->message)) out.push_back(*c);
  }
  return out;
}

std::vector<std::string> sent_kinds(host::Stage& s) {
  std::vector<std::string> out;
  for (const fz::client::Action& a : s.session().take_actions()) {
    if (a.kind == fz::client::Action::Kind::Send) out.push_back(a.text);
  }
  return out;
}

host::Stage seven_inch() {
  return host::Stage(repo(), repo() + "/clients/esp32/host/ui/demo-7zoll.json", "wand-7zoll-demo", "wall-1024x600");
}

void rail_tap(host::Stage& s, std::size_t index) {
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  const Rect& b = rail[index].box;
  s.tap((b.left + b.right) / 2, (b.top + b.bottom) / 2);
}

}  // namespace

TEST_CASE("pictures: every widget on the 7 inch demo") {
  host::Stage s = seven_inch();
  s.session().take_actions();
  pngio::Image home = s.shoot();
  golden(crop(home, s.rect(0, 0, 4, 2)), "7in-assistant-4x2");
  golden(crop(home, s.rect(4, 0, 1, 1)), "7in-weather-1x1");
  golden(crop(home, s.rect(4, 1, 1, 1)), "7in-light-1x1-dimmed");
  golden(crop(home, s.rect(0, 2, 5, 1)), "7in-scene_bar-5x1");
  golden(crop(home, {0, 0, 88, 600}), "7in-rail");

  rail_tap(s, 1);
  pngio::Image licht = s.shoot();
  golden(crop(licht, s.rect(0, 0, 2, 2)), "7in-light-2x2-dimmed");
  golden(crop(licht, s.rect(2, 0, 1, 1)), "7in-switch-1x1-on");
  golden(crop(licht, s.rect(3, 0, 1, 1)), "7in-light-1x1-todo");
  golden(crop(licht, s.rect(4, 0, 1, 1)), "7in-cover-1x1-open");
  golden(crop(licht, s.rect(2, 1, 2, 1)), "7in-light-2x1-off");
  golden(crop(licht, s.rect(4, 1, 1, 1)), "7in-scene-1x1");
  golden(crop(licht, s.rect(0, 2, 2, 1)), "7in-cover-2x1-buttons");
  golden(crop(licht, s.rect(2, 2, 2, 1)), "7in-cover_group-2x1");
  golden(crop(licht, s.rect(4, 2, 1, 1)), "7in-scene-1x1-khaki");

  Rect esstisch = s.rect(0, 0, 2, 2);
  s.tap(esstisch.left + 60, esstisch.top + 120);
  fz::client::panel::Sheets sheets = fz::client::panel::sheets(s.app().view().profile());
  golden(crop(s.shoot(), sheets.overlay), "7in-sheet-dimmer");
  s.tap(sheets.overlay.left - 20, sheets.overlay.top + 20);

  rail_tap(s, 2);
  pngio::Image klima = s.shoot();
  golden(crop(klima, s.rect(0, 0, 2, 2)), "7in-weather-2x2-climate");
  golden(crop(klima, s.rect(2, 0, 2, 2)), "7in-climate-2x2");
  golden(crop(klima, s.rect(4, 0, 1, 1)), "7in-clock-1x1");
  golden(crop(klima, s.rect(4, 1, 1, 1)), "7in-calendar-1x1");
  golden(crop(klima, s.rect(0, 2, 5, 1)), "7in-calendar-5x1");
  auto heat = s.cell(2, 0, 2, 2);
  s.tap(heat.first, heat.second);
  golden(crop(s.shoot(), sheets.overlay), "7in-sheet-heat");
  s.tap(sheets.overlay.left - 20, sheets.overlay.top + 20);

  rail_tap(s, 3);
  golden(crop(s.shoot(), s.rect(0, 0, 5, 3)), "7in-calendar-5x3-week");
}

TEST_CASE("pictures: the Android panel's template on the 10 inch profile") {
  host::Stage s(repo(), repo() + "/protocol/templates/kueche-flur.json", "kueche-flur", "wall-1280x800");
  pngio::Image home = s.shoot();
  golden(crop(home, s.rect(4, 0, 2, 2)), "10in-weather-2x2-climate");
  golden(crop(home, s.rect(0, 2, 1, 1)), "10in-light-1x1-dimmed");
  golden(crop(home, s.rect(4, 2, 2, 2)), "10in-calendar-2x2");
  golden(crop(home, s.rect(0, 3, 1, 1)), "10in-scene-1x1-todo");
}

TEST_CASE("the tiles have their colours: on is amber, off is the surface") {
  host::Stage s = seven_inch();
  rail_tap(s, 1);
  pngio::Image licht = s.shoot();
  auto inside = [&](int col, int row) {
    Rect r = s.rect(col, row, 1, 1);
    return at(licht, r.left + 8, r.bottom - 4);
  };
  CHECK(inside(2, 0) == colours().accent);    // the switch is on
  CHECK(inside(4, 0) == colours().accent);    // the cover is open
  CHECK(inside(3, 0) == colours().surface);   // the TODO light
  CHECK(inside(4, 2) == colours().khaki);     // the tinted scene
  CHECK(at(licht, 300, 2) == colours().bg);   // the page background
  CHECK(at(licht, 4, 300) == colours().rail);
}

TEST_CASE("a tap toggles a switch at once and sends the command") {
  host::Stage s = seven_inch();
  rail_tap(s, 1);
  s.session().take_actions();
  auto decke = s.cell(2, 0);
  s.tap(decke.first, decke.second);
  auto sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].service == "switch.turn_off");
  CHECK(sent[0].entity_id == "switch.kueche_decke");
  Rect r = s.rect(2, 0, 1, 1);
  CHECK(at(s.shoot(), r.left + 8, r.bottom - 4) == colours().surface);
  // a light whose id is still TODO toggles like any other, as on Android; the hub answers an
  // unknown entity with an error ack, which puts the tile back
  auto flur = s.cell(3, 0);
  s.tap(flur.first, flur.second);
  sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].entity_id == "TODO.flur_licht");
}

TEST_CASE("the dimmer sheet: a drag sends throttled levels and the last one on release") {
  host::Stage s = seven_inch();
  rail_tap(s, 1);
  Rect esstisch = s.rect(0, 0, 2, 2);
  s.tap(esstisch.left + 60, esstisch.top + 120);
  REQUIRE(s.app().nav().overlay_key() == std::string("licht/esstisch"));
  s.session().take_actions();
  fz::client::panel::Sheets sheets = fz::client::panel::sheets(s.app().view().profile());
  Rect slider = sheets.slider();
  float x = (slider.left + slider.right) / 2;
  s.app().touch_down(x, slider.bottom - 10, s.now());
  for (int i = 1; i <= 10; ++i) {
    s.settle(20);
    s.app().touch_move(x, slider.bottom - static_cast<float>(i) * slider.height() / 10.0f, s.now());
  }
  s.app().touch_up(x, slider.top, false, s.now());
  s.settle(300);
  auto sent = commands(s);
  REQUIRE(sent.size() >= 2);
  REQUIRE(sent.size() <= 4);  // 150 ms apart while moving, not one per move
  CHECK(sent.back().service == "light.turn_on");
  CHECK(sent.back().data.find("brightness")->as_int() == 255);
  pngio::Image image = s.shoot();
  CHECK(at(image, x, slider.top + 30) == colours().accent);  // filled to the top
  // a preset pill sets the level and closes nothing
  auto pills = sheets.preset_boxes(5);
  s.tap((pills[0].left + pills[0].right) / 2, (pills[0].top + pills[0].bottom) / 2);
  sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].service == "light.turn_off");
  // the close button closes it
  Rect close = sheets.close(sheets.overlay);
  s.tap((close.left + close.right) / 2, (close.top + close.bottom) / 2);
  CHECK_FALSE(s.app().nav().overlay_key().has_value());
}

TEST_CASE("scenes light up after a tap, covers send their button") {
  host::Stage s = seven_inch();
  rail_tap(s, 1);
  s.session().take_actions();
  auto film = s.cell(4, 1);
  s.tap(film.first, film.second);
  auto sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].service == "scene.turn_on");
  Rect r = s.rect(4, 1, 1, 1);
  CHECK(at(s.shoot(), r.left + 8, r.bottom - 4) == colours().accent);
  s.settle(1300);
  CHECK(at(s.shoot(), r.left + 8, r.bottom - 4) == colours().surface);

  Rect ess = s.rect(0, 2, 2, 1);
  auto buttons = fz::client::panel::preset_boxes(ess, 3);
  s.tap((buttons[2].left + buttons[2].right) / 2, (buttons[2].top + buttons[2].bottom) / 2);
  sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].service == "cover.close_cover");
  CHECK(sent[0].entity_id == "cover.esstisch");
  Rect group = s.rect(2, 2, 2, 1);
  auto two = fz::client::panel::preset_boxes(group, 2);
  s.tap((two[0].left + two[0].right) / 2, (two[0].top + two[0].bottom) / 2);
  sent = commands(s);
  REQUIRE(sent.size() == 3);  // one per cover in the group
  CHECK(sent[0].service == "cover.open_cover");
}

TEST_CASE("the heating sheet: presets and modes") {
  host::Stage s = seven_inch();
  rail_tap(s, 2);
  auto heat = s.cell(2, 0, 2, 2);
  s.tap(heat.first, heat.second);
  REQUIRE(s.app().nav().overlay_key() == std::string("heat/climate.zuhause"));
  s.session().take_actions();
  fz::client::panel::Sheets sheets = fz::client::panel::sheets(s.app().view().profile());
  auto presets = sheets.heat_presets(3);
  s.tap((presets[0].left + presets[0].right) / 2, (presets[0].top + presets[0].bottom) / 2);
  auto sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].service == "climate.set_temperature");
  CHECK(sent[0].data.find("temperature")->as_double() == doctest::Approx(18.0));
  auto modes = sheets.heat_modes(3);
  s.tap((modes[2].left + modes[2].right) / 2, (modes[2].top + modes[2].bottom) / 2);
  sent = commands(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].service == "climate.set_hvac_mode");
  CHECK(sent[0].data.find("hvac_mode")->as_string() == "off");
}

TEST_CASE("navigation: rail, overview cards, the week filter, details, idle") {
  host::Stage s = seven_inch();
  rail_tap(s, 3);
  CHECK(s.app().nav().page_id() == "woche");
  Rect week = s.rect(0, 0, 5, 3);
  auto pills = fz::client::panel::week_pills(week, 4);
  s.tap((pills[2].left + pills[2].right) / 2, (pills[2].top + pills[2].bottom) / 2);
  CHECK(s.app().view().picture().feed.week_filters.at("woche") == "schule");
  // leaving the page resets the filter (filter_reset: leave_page)
  rail_tap(s, 0);
  rail_tap(s, 3);
  CHECK(s.app().view().picture().feed.week_filters.at("woche") == "alle");

  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  s.tap(rail.back().box.left + 20, rail.back().box.top + 20);
  CHECK(s.app().nav().overview());
  auto cards = fz::client::panel::overview_cards(s.app().nav().frame_template()->pages, s.app().view().profile());
  s.tap(cards[1].outer.left + 30, cards[1].outer.top + 30);
  CHECK_FALSE(s.app().nav().overview());
  CHECK(s.app().nav().page_id() == "licht");

  auto decke = s.cell(2, 0);
  s.long_press(decke.first, decke.second);
  CHECK(s.app().nav().details_key() == std::string("licht/decke"));
  s.tap(10, 10);
  CHECK_FALSE(s.app().nav().details_key().has_value());

  s.settle(61000);
  CHECK(s.app().nav().page_id() == "home");
}

TEST_CASE("messages: a bubble on the tile, a takeover that a tap acknowledges") {
  host::Stage s = seven_inch();
  fz::proto::MessageShow m;
  m.id = "m1";
  m.text = "Die Waschmaschine ist fertig.";
  m.priority = fz::proto::MessagePriority::Normal;
  m.surface = fz::proto::MessageSurface::Bubble;
  m.sender = "agent";
  m.unread = 1;
  s.session().on_text(s.hub().text(m));
  s.settle(1500);
  Rect tile = s.rect(0, 0, 4, 2);
  CHECK(at(s.shoot(), tile.right - 40, tile.bottom - 40) == colours().ink);  // the bubble
  s.session().take_actions();
  auto centre = s.cell(0, 0, 4, 2);
  s.tap(centre.first, centre.second);
  auto sent = sent_kinds(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].find("message_ack") != std::string::npos);
  CHECK_FALSE(s.app().assistant().shown().has_value());

  fz::proto::MessageShow alarm = m;
  alarm.id = "m2";
  alarm.priority = fz::proto::MessagePriority::Critical;
  alarm.surface = fz::proto::MessageSurface::Takeover;
  s.session().on_text(s.hub().text(alarm));
  s.settle(200);
  CHECK(s.app().view().has_takeover());
  // clearing another message leaves the takeover up
  fz::proto::MessageClear other;
  other.id = "m1";
  s.session().on_text(s.hub().text(other));
  s.settle(100);
  CHECK(s.app().view().has_takeover());
  CHECK(at(s.shoot(), 512, 300) == colours().critical);
  s.tap(512, 300);
  sent = sent_kinds(s);
  REQUIRE(sent.size() == 1);
  CHECK(sent[0].find("\"m2\"") != std::string::npos);
  CHECK_FALSE(s.app().view().has_takeover());
}

TEST_CASE("portrait: the bottom rail switches pages and its background opens the settings") {
  host::Stage s(repo(), repo() + "/clients/esp32/host/ui/demo-hochkant.json", "wand-hochkant-demo", "wall-600x1024");
  CHECK(s.app().view().profile().id == "wall-600x1024");
  rail_tap(s, 1);
  CHECK(s.app().nav().page_id() == "licht");
  rail_tap(s, 3);
  CHECK(s.app().nav().page_id() == "woche");
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  s.tap(rail.back().box.left + 20, rail.back().box.top + 20);
  CHECK(s.app().nav().overview());
  // the overview cards sit above the rail and open their page
  auto cards = fz::client::panel::overview_cards(s.app().nav().frame_template()->pages, s.app().view().profile());
  REQUIRE(cards.size() >= 2);
  s.tap(cards[1].outer.left + 20, cards[1].outer.top + 20);
  CHECK(s.app().nav().page_id() == "licht");
  // a long press between the items, on the rail, is the settings; one above it is not
  int opened = 0;
  s.app().set_on_settings([&] { ++opened; });
  s.long_press(440, 980);
  CHECK(opened == 1);
  s.long_press(440, 900);
  CHECK(opened == 1);
}

TEST_CASE("the rail background opens the settings on a long press") {
  host::Stage s = seven_inch();
  int opened = 0;
  s.app().set_on_settings([&] { ++opened; });
  s.long_press(44, 450);
  CHECK(opened == 1);
}

TEST_CASE("the eyes: redrawing only where they moved leaves nothing behind") {
  host::Stage s(repo(), repo() + "/protocol/templates/wand-7zoll-hochkant.json", "wand-7zoll-hochkant", "wall-600x1024");
  s.frame();
  for (const char* preset : {"freut_sich", "wuetend", "wach_neutral", "freut_sich"}) {
    fz::proto::Assistant cue;
    cue.preset = preset;
    s.session().on_text(s.hub().text(cue));
    for (int i = 0; i < 20; ++i) s.frame();
  }
  for (int i = 0; i < 150; ++i) s.frame();  // until the eyes have stopped, so that one more frame changes nothing
  pngio::Image partial = s.image();
  pngio::Image full = s.shoot();  // draws the whole screen again
  int bad = differing(partial, full, 8);
  int x0 = full.width, y0 = full.height, x1 = -1, y1 = -1;
  for (int y = 0; y < full.height; ++y) {
    for (int x = 0; x < full.width; ++x) {
      std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(full.width) + static_cast<std::size_t>(x)) * 3;
      int d = 0;
      for (std::size_t c = 0; c < 3; ++c) d = std::max(d, std::abs(static_cast<int>(partial.rgb[i + c]) - static_cast<int>(full.rgb[i + c])));
      if (d > 8) {
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x);
        y1 = std::max(y1, y);
      }
    }
  }
  CHECK_MESSAGE(bad <= 16, bad << " pixels differ between the partial and the full redraw, in x " << x0 << ".." << x1 << ", y " << y0 << ".." << y1);
}

TEST_CASE("the eyes are drawn once for however many times LVGL asks for the tile") {
  host::Stage s(repo(), repo() + "/protocol/templates/wand-7zoll-hochkant.json", "wand-7zoll-hochkant", "wall-600x1024");
  for (int i = 0; i < 150; ++i) s.frame();  // until the eyes rest
  s.shoot();
  s.app().view().take_eye_stats();
  for (int i = 0; i < 3; ++i) s.shoot();    // three full draws of an unchanged screen
  fz::ui::PanelView::EyeStats stats = s.app().view().take_eye_stats();
  // On the board LVGL draws a full screen in 25 slices and asks for the tile in each; the eyes are
  // 40 ms of work and the picture is the same every time.
  CHECK_MESSAGE(stats.frames == 0, "the eyes were drawn " << stats.frames << " times for an unchanged screen");
}

TEST_CASE("drawing a page in slices, as LVGL does on the board, gives the same picture as drawing it whole") {
  host::Stage s(repo(), repo() + "/protocol/templates/wand-7zoll-hochkant.json", "wand-7zoll-hochkant", "wall-600x1024");
  for (int i = 0; i < 150; ++i) s.frame();  // the eyes rest
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  for (std::size_t page = 0; page + 1 < rail.size(); ++page) {
    s.tap((rail[page].box.left + rail[page].box.right) / 2, (rail[page].box.top + rail[page].box.bottom) / 2);
    for (int i = 0; i < 40; ++i) s.frame();
    pngio::Image whole = s.shoot();
    // the same picture again, built from stripes of 41 rows over a cleared screen
    s.redraw_area(0, 0, s.width() - 1, s.height() - 1);
    for (int top = 0; top < s.height(); top += 41) s.redraw_area(0, top, s.width() - 1, std::min(top + 40, s.height() - 1));
    int bad = differing(whole, s.image(), 8);
    CHECK_MESSAGE(bad <= 16, "page " << page << ": " << bad << " pixels differ between the whole and the sliced drawing");
  }
}

// ---- sensors ----

namespace {

host::Stage sensor_page() {
  return host::Stage(repo(), repo() + "/clients/esp32/host/ui/demo-sensoren.json", "wand-7zoll-demo", "wall-1024x600");
}

}  // namespace

TEST_CASE("pictures: sensors and binary sensors in each state") {
  host::Stage s = sensor_page();
  pngio::Image page = s.shoot();
  golden(crop(page, s.rect(0, 0, 1, 1)), "7in-sensor-1x1-temperature");
  golden(crop(page, s.rect(1, 0, 1, 1)), "7in-sensor-1x1-humidity");
  golden(crop(page, s.rect(2, 0, 2, 1)), "7in-sensor-2x1-power");
  golden(crop(page, s.rect(4, 0, 1, 1)), "7in-sensor-1x1-door-open");
  golden(crop(page, s.rect(0, 1, 2, 2)), "7in-sensor-2x2-energy");
  golden(crop(page, s.rect(2, 1, 1, 1)), "7in-sensor-1x1-motion-off");
  golden(crop(page, s.rect(3, 1, 1, 1)), "7in-sensor-1x1-text");
  golden(crop(page, s.rect(4, 1, 1, 1)), "7in-sensor-1x1-unavailable");
  golden(crop(page, s.rect(2, 2, 2, 1)), "7in-sensor-2x1-tint");
  golden(crop(page, s.rect(4, 2, 1, 1)), "7in-sensor-1x1-todo");
}

TEST_CASE("sensors: the tile follows the hub, a tap does nothing, a long press opens the details") {
  host::Stage s = sensor_page();
  const Rect door = s.rect(4, 0, 1, 1);
  const Rect hall = s.rect(0, 0, 1, 1);
  pngio::Image before = s.shoot();
  CHECK(at(before, door.left + 8, door.bottom - 4) == colours().accent);  // the door is open: amber
  CHECK(at(before, hall.left + 8, hall.bottom - 4) == colours().surface);
  CHECK(at(before, s.rect(0, 1, 2, 2).left + 8, s.rect(0, 1, 2, 2).bottom - 4) == colours().lime);  // options.tint

  // The door closes: the entity_delta turns the tile into the off tile.
  fz::proto::EntityDelta delta;
  fz::proto::EntityState closed = demo::entity("binary_sensor.haustuer", fz::proto::EntityKind::BinarySensor, "Haustür", "off");
  closed.device_class = "door";
  delta.entities = {closed};
  s.session().on_text(s.hub().text(delta));
  s.settle(100);
  pngio::Image after = s.shoot();
  CHECK(at(after, door.left + 8, door.bottom - 4) == colours().surface);

  // A tap neither sends a command nor opens anything.
  s.session().take_actions();
  s.tap((hall.left + hall.right) / 2, (hall.top + hall.bottom) / 2);
  CHECK(sent_kinds(s).empty());
  CHECK_FALSE(s.app().nav().overlay_key().has_value());
  CHECK_FALSE(s.app().nav().details_key().has_value());

  s.long_press((hall.left + hall.right) / 2, (hall.top + hall.bottom) / 2);
  CHECK(s.app().nav().details_key() == std::string("sensoren/flur"));
  fz::client::panel::Sheets sheets = fz::client::panel::sheets(s.app().view().profile());
  golden(crop(s.shoot(), sheets.details), "7in-sheet-sensor-details");
  s.tap(10, 10);
  CHECK_FALSE(s.app().nav().details_key().has_value());
}
