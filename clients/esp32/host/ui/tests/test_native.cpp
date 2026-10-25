// The panel built from LVGL objects (fz_lv, docs/esp32-rendering.md): it looks like the drawn panel,
// a tap redraws only the tile it changed, and redrawing only what changed leaves nothing behind.
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>

#include "../stage.h"
#include "fz/text.h"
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
  // Every page. Text, tiles and eyes come from the same fonts, tokens and rasterizer, so the pictures
  // agree but for anti-aliasing at the edges (a missing TODO chip is about 300 pixels).
  // The overview (last rail item) compares page miniatures; allow more drift there.
  auto rail = fz::client::panel::rail(*drawn.app().nav().frame_template(), drawn.app().view().profile());
  for (std::size_t page = 0; page < rail.size(); ++page) {
    rail_tap(drawn, page);
    rail_tap(native, page);
    rest(drawn);
    rest(native);
    int allowed = rail[page].overview ? drawn.width() * drawn.height() / 50 : 200;
    int bad = differing(drawn.shoot(), native.shoot(), 40);
    CHECK_MESSAGE(bad <= allowed, "page " << page << ": " << bad << " pixels differ (allowed " << allowed << ")");
  }
}

TEST_CASE("native: the rail shows pages, and a tap redraws only the tile it changes") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  rest(s);
  REQUIRE(s.native() != nullptr);
  CHECK(s.native()->shown_page() == "home");
  rail_tap(s, 1);
  s.frame();
  CHECK(s.native()->shown_page() == "raeume");
  rail_tap(s, 0);
  rest(s);
  CHECK(s.native()->shown_page() == "home");

  const fz::model::PageSpec* home = s.app().nav().frame_template()->page("home");
  REQUIRE(home != nullptr);
  const fz::model::WidgetSpec* room = nullptr;
  for (const auto& w : home->widgets) {
    if (w.kind == "room") {
      room = &w;
      break;
    }
  }
  REQUIRE(room != nullptr);
  Rect tile = s.rect(room->col, room->row, room->w, room->h);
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
                  "drew " << a.x1 << "," << a.y1 << ".." << a.x2 << "," << a.y2 << " outside the room tile");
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

namespace {

// Stands in for the other core: holds one job and runs it when the test says so.
struct LaterWorker : fz::lv::Worker {
  std::function<void()> job;
  int posted = 0;
  bool post(std::function<void()> j) override {
    if (job) return false;
    job = std::move(j);
    ++posted;
    return true;
  }
  void run() {
    if (!job) return;
    std::function<void()> j = std::move(job);
    job = nullptr;
    j();
  }
  void wait() override { run(); }
};

}  // namespace

TEST_CASE("native: eyes painted elsewhere show one tick later and follow the rig") {
  LaterWorker worker;  // outlives the stage, which waits for it when it goes
  host::Stage drawn(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024");
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  s.native()->set_worker(&worker);
  for (host::Stage* stage : {&drawn, &s}) {
    for (const char* preset : {"freut_sich", "wuetend", "wach_neutral"}) {
      fz::proto::Assistant cue;
      cue.preset = preset;
      stage->session().on_text(stage->hub().text(cue));
      for (int i = 0; i < 20; ++i) {
        stage->frame();
        if (stage == &s) worker.run();  // the other core finishes within the tick
      }
    }
  }
  CHECK(worker.posted > 10);
  // While the worker is slow the UI goes on: frames without a finished picture neither block nor
  // start a second job.
  int before = worker.posted;
  fz::proto::Assistant cue;
  cue.preset = "freut_sich";
  s.session().on_text(s.hub().text(cue));
  for (int i = 0; i < 5; ++i) s.frame();
  CHECK(worker.posted == before + 1);
  // Let both come to rest the same way, the worker keeping up again.
  drawn.session().on_text(drawn.hub().text(cue));
  for (int i = 0; i < 5; ++i) drawn.frame();
  for (int i = 0; i < 150; ++i) {
    drawn.frame();
    s.frame();
    worker.run();
  }
  s.frame();  // shows the last picture
  pngio::Image partial = s.image();
  pngio::Image full = s.shoot();
  int bad = differing(partial, full, 8);
  CHECK_MESSAGE(bad <= 16, bad << " pixels differ between the partial and the full redraw");
  int stale = differing(full, drawn.shoot(), 40);
  int allowed = s.width() * s.height() / 200;
  CHECK_MESSAGE(stale <= allowed, stale << " pixels differ from the drawn panel (allowed " << allowed << ")");
}

TEST_CASE("native: half-resolution eyes leave nothing behind either") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  s.native()->set_eyes_half(true);
  for (const char* preset : {"freut_sich", "wuetend", "wach_neutral"}) {
    fz::proto::Assistant cue;
    cue.preset = preset;
    s.session().on_text(s.hub().text(cue));
    for (int i = 0; i < 20; ++i) s.frame();
  }
  s.native()->set_eyes_half(false);
  s.frame();
  s.native()->set_eyes_half(true);
  rest(s);
  pngio::Image partial = s.image();
  pngio::Image full = s.shoot();
  int bad = differing(partial, full, 8);
  CHECK_MESSAGE(bad <= 16, bad << " pixels differ between the partial and the full redraw");
}

TEST_CASE("native: the room sheet opens over the page, and dragging its slider redraws only the sheet") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  rest(s);
  // Home: Flur is a 1x1 room; the lower band opens the room / dimmer sheet.
  Rect flur = s.rect(0, 2, 1, 1);
  s.tap((flur.left + flur.right) / 2, flur.bottom - 24);
  s.frame();
  REQUIRE(s.app().nav().overlay_key().has_value());
  fz::client::panel::Sheets sheets = fz::client::panel::sheets(s.app().view().profile());
  Rect panel = sheets.overlay, slider = sheets.slider();
  pngio::Image open = s.image();
  const auto& c = fz::theme::builtin().day;
  CHECK(open.pixel(static_cast<int>(panel.left + 300), static_cast<int>(panel.top + 200)) == c.surface);  // the panel is up
  s.take_flushed();
  float x = (slider.left + slider.right) / 2;
  s.app().touch_down(x, slider.bottom - 40, s.now());
  s.frame();
  for (int i = 1; i <= 6; ++i) {
    s.app().touch_move(x, slider.bottom - 40 - static_cast<float>(i) * 40, s.now());
    s.frame();
  }
  s.app().touch_up(x, slider.bottom - 280, false, s.now());
  for (int i = 0; i < 5; ++i) s.frame();
  // The sheet, and the room tile behind the backdrop, whose value follows the slider as well.
  auto inside = [](const lv_area_t& a, const Rect& r) {
    return a.x1 >= static_cast<int>(r.left) - 1 && a.y1 >= static_cast<int>(r.top) - 1 && a.x2 <= static_cast<int>(r.right) &&
           a.y2 <= static_cast<int>(r.bottom);
  };
  for (const lv_area_t& a : s.take_flushed()) {
    CHECK_MESSAGE((inside(a, panel) || inside(a, flur)),
                  "drew " << a.x1 << "," << a.y1 << ".." << a.x2 << "," << a.y2 << " outside the sheet and the tile");
  }
  // the level followed the finger: the slider is accent higher up now
  int probe_y = static_cast<int>(slider.bottom - 200);
  CHECK(s.image().pixel(static_cast<int>(slider.left + 20), probe_y) == c.accent);
}

TEST_CASE("native: the heating sheet looks like the drawn one, after the dimmer sheet was open") {
  // Heating lives on the portrait demo's Klima page; the EG wall template has no climate tile.
  std::string demo = repo() + "/clients/esp32/host/ui/demo-hochkant.json";
  host::Stage drawn(repo(), demo, "wand-hochkant-demo", "wall-600x1024");
  host::Stage native(repo(), demo, "wand-hochkant-demo", "wall-600x1024", true);
  fz::client::panel::Sheets sheets = fz::client::panel::sheets(native.app().view().profile());
  Rect panel = sheets.overlay;
  for (host::Stage* s : {&drawn, &native}) {
    rest(*s);
    rail_tap(*s, 1);
    Rect esstisch = s->rect(0, 0, 2, 2);
    s->tap(esstisch.left + 60, esstisch.top + 120);  // the dimmer sheet, with its knob, level and presets
    s->settle(100);
    s->tap(panel.left + 20, panel.top - 20);  // above the sheet: closes it
    s->settle(100);
    rail_tap(*s, 2);
    Rect heizung = s->rect(0, 2, 2, 2);
    s->tap(heizung.left + 60, heizung.top + 200);
    s->settle(100);
    REQUIRE(s->app().nav().overlay_key().has_value());
    CHECK(s->app().nav().overlay_key()->rfind("heat/", 0) == 0);
  }
  int allowed = native.width() * native.height() / 200;
  int bad = differing(drawn.shoot(), native.shoot(), 40);
  CHECK_MESSAGE(bad <= allowed, bad << " pixels differ (allowed " << allowed << ")");
  // Nothing of the dimmer sheet is left: its knob lay across the middle of the slider.
  Rect slider = sheets.heat_slider(static_cast<int>(fz::text::climate::presets().size()));
  auto crop = [&](const pngio::Image& i) {
    return i.crop(static_cast<int>(slider.left), static_cast<int>(slider.top), static_cast<int>(slider.width()),
                  static_cast<int>(slider.height()));
  };
  int knob_area = differing(crop(drawn.shoot()), crop(native.shoot()), 40);
  CHECK_MESSAGE(knob_area <= 100, knob_area << " pixels of the slider differ");
  // a mode: both redraw, and the native one only inside the sheet
  native.take_flushed();
  auto modes = sheets.heat_modes(static_cast<int>(fz::text::climate::modes().size()));
  REQUIRE(!modes.empty());
  for (host::Stage* s : {&drawn, &native}) {
    s->tap((modes.back().left + modes.back().right) / 2, (modes.back().top + modes.back().bottom) / 2);
    s->settle(20);
  }
  for (const lv_area_t& a : native.take_flushed()) {
    CHECK_MESSAGE((a.x1 >= static_cast<int>(panel.left) - 1 && a.y1 >= static_cast<int>(panel.top) - 1 &&
                   a.x2 <= static_cast<int>(panel.right) && a.y2 <= static_cast<int>(panel.bottom)),
                  "drew " << a.x1 << "," << a.y1 << ".." << a.x2 << "," << a.y2 << " outside the sheet");
  }
  bad = differing(drawn.shoot(), native.shoot(), 40);
  CHECK_MESSAGE(bad <= allowed, "after the mode: " << bad << " pixels differ (allowed " << allowed << ")");
}

TEST_CASE("native: the week's filter pills redraw the week and leave nothing behind") {
  host::Stage drawn(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024");
  host::Stage native(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  Rect week = native.rect(0, 0, 3, 5);
  auto pills = fz::client::panel::week_pills(week, 4);  // Alle, Familie, Schule, Martina
  for (host::Stage* s : {&drawn, &native}) {
    rest(*s);
    rail_tap(*s, 2);  // Kalender (week)
    s->settle(20);
  }
  // Schule (fewer events, another pill active), then Martina, then Alle again (all events back)
  for (std::size_t pill : {std::size_t{2}, std::size_t{3}, std::size_t{0}}) {
    native.take_flushed();
    for (host::Stage* s : {&drawn, &native}) {
      s->tap((pills[pill].left + pills[pill].right) / 2, (pills[pill].top + pills[pill].bottom) / 2);
      s->settle(20);
    }
    for (const lv_area_t& a : native.take_flushed()) {
      CHECK_MESSAGE((a.x1 >= static_cast<int>(week.left) - 1 && a.y1 >= static_cast<int>(week.top) - 1 &&
                     a.x2 <= static_cast<int>(week.right) && a.y2 <= static_cast<int>(week.bottom)),
                    "drew " << a.x1 << "," << a.y1 << ".." << a.x2 << "," << a.y2 << " outside the week");
    }
    int bad = differing(drawn.shoot(), native.shoot(), 40);
    CHECK_MESSAGE(bad <= 50, "pill " << pill << ": " << bad << " pixels differ");
  }
}

TEST_CASE("native: the overview shows its cards at once and each page's picture on the ticks after") {
  host::Stage drawn(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024");
  host::Stage native(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  auto rail = fz::client::panel::rail(*native.app().nav().frame_template(), native.app().view().profile());
  std::size_t overview = rail.size() - 1;
  REQUIRE(rail[overview].overview);
  rest(drawn);
  rest(native);
  rail_tap(drawn, overview);
  // the native one by hand: the overview is on screen at once, before any page's picture
  native.native()->take_overview_stats();
  float ox = (rail[overview].box.left + rail[overview].box.right) / 2, oy = (rail[overview].box.top + rail[overview].box.bottom) / 2;
  native.app().touch_down(ox, oy, native.now());
  native.frame();
  native.app().touch_up(ox, oy, false, native.now());
  native.frame();
  REQUIRE(native.app().view().picture().overview);
  CHECK(native.native()->take_overview_stats().snapshots.count == 0);
  auto cards = fz::client::panel::overview_cards(native.app().nav().frame_template()->pages, native.app().view().profile());
  REQUIRE(cards.size() == 4);  // home, raeume, kalender, diagnose
  for (int i = 0; i < 20; ++i) {  // then one tick for each snapshot and one for making it small
    drawn.frame();
    native.frame();
  }
  CHECK(native.native()->take_overview_stats().shrinks.count == 4);
  // The native pictures are the pages made small; the canvas draws the pages again at a small size, so
  // the tiny text differs.
  int allowed = native.width() * native.height() / 50;  // 2 %
  int bad = differing(drawn.shoot(), native.shoot(), 40);
  CHECK_MESSAGE(bad <= allowed, bad << " pixels differ (allowed " << allowed << ")");
  // each card on its own: its picture is the page made small
  for (const auto& card : cards) {
    auto crop = [&](const pngio::Image& i) {
      return i.crop(static_cast<int>(card.outer.left), static_cast<int>(card.outer.top), static_cast<int>(card.outer.width()),
                    static_cast<int>(card.outer.height()));
    };
    int area = static_cast<int>(card.outer.width() * card.outer.height());
    int card_bad = differing(crop(drawn.shoot()), crop(native.shoot()), 40);
    CHECK_MESSAGE(card_bad <= area * 8 / 100, card.page->id << ": " << card_bad << " of " << area << " pixels differ");
  }
  // back to a page: its tiles are themselves again (the assistant has its eyes)
  rail_tap(drawn, 0);
  rail_tap(native, 0);
  rest(drawn);
  rest(native);
  bad = differing(drawn.shoot(), native.shoot(), 40);
  CHECK_MESSAGE(bad <= native.width() * native.height() / 200, "home after the overview: " << bad << " pixels differ");
  // The overview again: only Home changed (it was shown), the other pages keep their pictures.
  native.native()->take_overview_stats();
  rail_tap(native, overview);
  for (int i = 0; i < 20; ++i) native.frame();
  auto again = native.native()->take_overview_stats();
  CHECK(again.shrinks.count == 1);
  CHECK(again.kept == 3);
  // Räume only looked at keeps its picture; toggling a room light dirties Home and Räume (same entities).
  for (bool toggle : {false, true}) {
    rail_tap(native, 1);
    if (toggle) {
      Rect light = native.rect(2, 1, 1, 1);  // Wohnzimmer room on Räume
      native.tap(light.left + light.width() / 2, light.top + 24);
    }
    native.native()->take_overview_stats();
    rail_tap(native, overview);
    for (int i = 0; i < 20; ++i) native.frame();
    auto stats = native.native()->take_overview_stats();
    CHECK_MESSAGE(stats.shrinks.count == (toggle ? 2u : 0u), "toggle " << toggle << ": " << stats.shrinks.count << " made small");
  }
}

TEST_CASE("native: messages, the takeover and the details sheet look like the drawn ones and leave nothing behind") {
  host::Stage drawn(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024");
  host::Stage native(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  int allowed = 200;
  auto both = [&](const std::function<void(host::Stage&)>& step) {
    step(drawn);
    step(native);
  };
  auto compare = [&](const std::string& what) {
    int bad = differing(drawn.shoot(), native.shoot(), 40);

    CHECK_MESSAGE(bad <= allowed, what << ": " << bad << " pixels differ (allowed " << allowed << ")");
  };
  auto message = [](const std::string& id, fz::proto::MessageSurface surface, fz::proto::MessagePriority priority, int unread) {
    fz::proto::MessageShow m;
    m.id = id;
    m.title = "Claude";
    m.text = "Die Waschmaschine ist fertig.\nW\xC3\xA4sche aufh\xC3\xA4ngen?";
    m.priority = priority;
    m.surface = surface;
    m.sender = "agent";
    m.unread = unread;
    return m;
  };
  both([](host::Stage& s) { rest(s); });
  both([&](host::Stage& s) {
    s.session().on_text(s.hub().text(message("m1", fz::proto::MessageSurface::Bubble, fz::proto::MessagePriority::Normal, 1)));
    s.settle(1500);
  });
  const fz::model::PageSpec* home = native.app().nav().frame_template()->page("home");
  REQUIRE(home != nullptr);
  Rect tile = native.rect(home->widgets[0].col, home->widgets[0].row, home->widgets[0].w, home->widgets[0].h);
  CHECK(native.shoot().pixel(static_cast<int>(tile.right - 40), static_cast<int>(tile.bottom - 40)) ==
        fz::theme::builtin().day.ink);  // the bubble
  compare("bubble");
  both([&](host::Stage& s) {
    s.session().on_text(s.hub().text(message("m2", fz::proto::MessageSurface::Takeover, fz::proto::MessagePriority::Critical, 1)));
    s.settle(300);
  });
  CHECK(native.app().view().has_takeover());
  compare("takeover");
  both([](host::Stage& s) {
    s.tap(300, 500);  // acknowledges and closes it
    s.settle(300);
  });
  CHECK_FALSE(native.app().view().has_takeover());
  compare("after the takeover");
  both([&](host::Stage& s) {
    fz::proto::MessageClear clear;
    clear.id = "m1";
    s.session().on_text(s.hub().text(clear));
    s.session().on_text(s.hub().text(message("m3", fz::proto::MessageSurface::Badge, fz::proto::MessagePriority::Normal, 3)));
    rest(s);
  });
  compare("badge");
  // the details sheet: a long press on a room tile (ESP32 long-press opens details)
  both([&](host::Stage& s) {
    Rect r = s.rect(0, 2, 1, 1);  // Flur on Home
    s.long_press(r.left + r.width() / 2, r.top + r.height() / 2);
    s.settle(300);
  });
  REQUIRE(native.app().nav().details_key().has_value());
  // Room details list light + cover lines; native and canvas AA differ more than a plain light.
  {
    int details_allowed = native.width() * native.height() / 100;
    int bad = differing(drawn.shoot(), native.shoot(), 40);
    CHECK_MESSAGE(bad <= details_allowed, "details: " << bad << " pixels differ (allowed " << details_allowed << ")");
  }
  both([](host::Stage& s) {
    s.tap(20, 20);  // outside the sheet: closes it
    s.settle(300);
  });
  CHECK_FALSE(native.app().nav().details_key().has_value());
  compare("after the details");
}

TEST_CASE("native: a slow drag of the dimmer slider goes on after LVGL reports a long press") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  rest(s);
  Rect flur = s.rect(0, 2, 1, 1);
  s.tap((flur.left + flur.right) / 2, flur.bottom - 24);  // the room / dimmer sheet
  s.frame();
  REQUIRE(s.app().nav().overlay_key().has_value());
  Rect slider = fz::client::panel::sheets(s.app().view().profile()).slider();
  float x = (slider.left + slider.right) / 2;
  s.app().touch_down(x, slider.bottom - 40, s.now());
  s.frame();
  s.app().touch_move(x, slider.bottom - 80, s.now());
  s.frame();
  s.app().touch_long(s.now());  // held for a while: LVGL's long press, finger still on the slider
  s.frame();
  for (int i = 1; i <= 5; ++i) {
    s.app().touch_move(x, slider.bottom - 80 - static_cast<float>(i) * 40, s.now());
    s.frame();
  }
  // still dragging: the level followed the finger after the long press
  CHECK(s.shoot().pixel(static_cast<int>(slider.left + 20), static_cast<int>(slider.bottom - 240)) == fz::theme::builtin().day.accent);
  s.app().touch_up(x, slider.bottom - 280, false, s.now());
  for (int i = 0; i < 5; ++i) s.frame();
  CHECK(s.app().nav().overlay_key().has_value());  // the release is no tap: the sheet stays
  CHECK(s.shoot().pixel(static_cast<int>(slider.left + 20), static_cast<int>(slider.bottom - 260)) == fz::theme::builtin().day.accent);
}

TEST_CASE("native: the bench's walk through every page, three times, with the eyes on another core") {
  LaterWorker worker;
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  s.native()->set_worker(&worker);
  s.native()->set_eyes_half(true);
  std::uint32_t seed = 12345;
  auto random = [&] {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 16;
  };
  auto frames = [&](int n) {
    for (int i = 0; i < n; ++i) {
      s.frame();
      if (random() % 3 == 0) worker.run();  // the other core finishes after a few ticks
    }
  };
  auto touch = [&](float x, float y) {
    s.app().touch_down(x, y, s.now());
    frames(3);
    s.app().touch_up(x, y, false, s.now());
  };
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  const fz::model::PageSpec* home = s.app().nav().frame_template()->page("home");
  const fz::model::WidgetSpec* room = nullptr;
  for (const auto& w : home->widgets) {
    if (w.kind == "room" && room == nullptr) room = &w;
  }
  REQUIRE(room != nullptr);
  frames(120);
  for (int cycle = 0; cycle < 3; ++cycle) {
    for (std::size_t i = 0; i < rail.size(); ++i) {
      touch((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2);
      frames(75);
      CHECK(s.native()->shown_page() == (rail[i].overview ? std::string("overview") : rail[i].page));
      if (!rail[i].overview && rail[i].page == home->id) {
        Rect r = s.rect(room->col, room->row, room->w, room->h);
        for (int twice = 0; twice < 2; ++twice) {
          touch(r.left + r.width() / 2, r.top + 24);
          frames(24);
        }
      }
    }
  }
  // back on the home page for good: its eyes are the current ones
  touch((rail[0].box.left + rail[0].box.right) / 2, (rail[0].box.top + rail[0].box.bottom) / 2);
  frames(200);
  worker.run();
  frames(5);
  CHECK(s.native()->shown_page() == "home");
}

TEST_CASE("native: sensor tiles look like the drawn ones, and follow the hub") {
  const std::string path = repo() + "/clients/esp32/host/ui/demo-sensoren.json";
  host::Stage drawn(repo(), path, "wand-7zoll-demo", "wall-1024x600");
  host::Stage native(repo(), path, "wand-7zoll-demo", "wall-1024x600", true);
  rest(drawn);
  rest(native);
  int bad = differing(drawn.shoot(), native.shoot(), 40);
  CHECK_MESSAGE(bad <= 200, bad << " pixels differ (allowed 200)");

  // The same entity_delta on both: the door closes and the power goes up past 1000.
  for (host::Stage* s : {&drawn, &native}) {
    fz::proto::EntityDelta delta;
    fz::proto::EntityState door = demo::entity("binary_sensor.haustuer", fz::proto::EntityKind::BinarySensor, "Haustür", "off");
    door.device_class = "door";
    fz::proto::EntityState power = demo::entity("sensor.leistung", fz::proto::EntityKind::Sensor, "Leistung", "999.96");
    power.unit = "W";
    power.device_class = "power";
    delta.entities = {door, power};
    s->session().on_text(s->hub().text(delta));
    s->settle(200);
  }
  pngio::Image after = native.shoot();
  bad = differing(drawn.shoot(), after, 40);
  CHECK_MESSAGE(bad <= 200, bad << " pixels differ after the delta (allowed 200)");
  Rect door = native.rect(4, 0, 1, 1);
  CHECK(after.pixel(static_cast<int>(door.left) + 8, static_cast<int>(door.bottom) - 4) == fz::theme::builtin().day.surface);

  // A tap on a sensor redraws nothing: no pressed tile, no area drawn.
  Rect hall = native.rect(0, 0, 1, 1);
  native.take_flushed();
  native.tap((hall.left + hall.right) / 2, (hall.top + hall.bottom) / 2);
  for (int i = 0; i < 5; ++i) native.frame();
  CHECK(native.take_flushed().empty());

  // Long press: the details sheet opens natively too.
  native.long_press((hall.left + hall.right) / 2, (hall.top + hall.bottom) / 2);
  CHECK(native.app().nav().details_key() == std::string("sensoren/flur"));
  rest(native);
  rest(drawn);
  drawn.long_press((hall.left + hall.right) / 2, (hall.top + hall.bottom) / 2);
  rest(drawn);
  bad = differing(drawn.shoot(), native.shoot(), 40);
  CHECK_MESSAGE(bad <= 200, bad << " pixels differ with the details sheet (allowed 200)");
}
