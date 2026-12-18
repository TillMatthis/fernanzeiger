// The panel at rest (protocol/README.md "Rest and night"): the night face, the touch that only wakes,
// dozing, and what a message does to a sleeper. Both renderers, against each other.
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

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

void night_mode(host::Stage& s, fz::proto::NightMode mode) {
  fz::proto::Config config;
  config.night_mode = mode;
  config.profile = "wall-600x1024";
  s.session().on_text(s.hub().text(config));
  s.settle(100);
}

fz::proto::MessageShow message(const std::string& id, fz::proto::MessageSurface surface, fz::proto::MessagePriority priority) {
  fz::proto::MessageShow m;
  m.id = id;
  m.title = "Claude";
  m.text = "Die Waschmaschine ist fertig.";
  m.priority = priority;
  m.surface = surface;
  m.sender = "agent";
  m.unread = 1;
  return m;
}

std::string preset(host::Stage& s) { return s.app().assistant().rig().active_preset().value_or(""); }

// Asleep as the eyes show it after sleep_close: sleeping tile colours, night look, pose held (no z).
bool sleeping_look(host::Stage& s) {
  const auto& rig = s.app().assistant().rig();
  return rig.tile_state == "sleep" && rig.night && s.app().assistant().rest_static();
}

struct Both {
  host::Stage drawn{repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024"};
  host::Stage native{repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true};
  std::vector<int> drawn_light, native_light;
  Both() {
    drawn.app().set_on_backlight([this](int p) { drawn_light.push_back(p); });
    native.app().set_on_backlight([this](int p) { native_light.push_back(p); });
  }
  void each(const std::function<void(host::Stage&)>& step) {
    step(drawn);
    step(native);
  }
  // Sharp: anti-aliasing differs at glyph and eye edges.
  void compare(const char* what, int allowed = 200, int tolerance = 12) {
    int bad = differing(drawn.shoot(), native.shoot(), tolerance);
    CHECK_MESSAGE(bad <= allowed, what << ": " << bad << " pixels differ (allowed " << allowed << ")");
  }
};

void rail_tap(host::Stage& s, std::size_t i) {
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  s.tap((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2);
}

}  // namespace

TEST_CASE("rest: the night face is black with the assistant asleep in its own space, then static") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });  // sleep_close, eyes to the corner, then freeze
  const auto& night = fz::theme::builtin().night;
  for (host::Stage* s : {&b.drawn, &b.native}) {
    REQUIRE(s->app().rest().night_face());
    CHECK(s->app().assistant().asleep());
    CHECK(sleeping_look(*s));
    pngio::Image image = s->shoot();
    // the tile is where the assistant is on the home page by day; nothing else of the page
    const fz::model::PageSpec* home = s->app().nav().frame_template()->page("home");
    const fz::model::WidgetSpec* tile = nullptr;
    for (const auto& w : home->widgets) {
      if (w.kind == "assistant") tile = &w;
    }
    REQUIRE(tile != nullptr);
    Rect own = s->rect(tile->col, tile->row, tile->w, tile->h);
    Rect box = s->app().view().night_box();
    CHECK(box.left == doctest::Approx(own.left));
    CHECK(box.top == doctest::Approx(own.top));
    CHECK(box.width() == doctest::Approx(own.width()));
    CHECK(box.height() == doctest::Approx(own.height()));
    CHECK(image.pixel(2, 2) == night.bg);                                   // the corners are black
    CHECK(image.pixel(300, static_cast<int>(box.bottom) + 40) == night.bg); // no widgets under the tile
    CHECK(image.pixel(300, 1010) == night.bg);                              // and the bottom: no rail
    CHECK(image.pixel(40, static_cast<int>(box.top) + 10) == night.bg);     // no card fill
    int bright = 0;
    for (int y = static_cast<int>(box.top); y < static_cast<int>(box.bottom); ++y) {
      for (int x = static_cast<int>(box.left); x < static_cast<int>(box.right); ++x) {
        auto pixel = image.pixel(x, y);
        if ((pixel & 0xFFu) > 200 && ((pixel >> 8) & 0xFFu) > 200 && ((pixel >> 16) & 0xFFu) > 200) ++bright;
      }
    }
    CHECK(bright > 100);
  }
  CHECK(b.drawn_light.back() == 10);
  CHECK(b.native_light.back() == 10);
  b.compare("night face");
  CHECK(b.native.native()->sleeping_z_shown() == 0);  // frozen: no drifting z
  b.each([](host::Stage& s) { s.settle(1200); });
  CHECK(b.native.native()->sleeping_z_shown() == 0);
  b.compare("night face, a moment later");
  CHECK(b.native.native()->shown_page() == "__night");
}

TEST_CASE("rest: the first touch at night only wakes, then the home page shows dimmed until idle") {
  Both b;
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });
  // a touch on where a room tile is on the home page
  for (host::Stage* s : {&b.drawn, &b.native}) {
    const fz::model::PageSpec* home = s->app().nav().frame_template()->page("home");
    const fz::model::WidgetSpec* room = nullptr;
    for (const auto& w : home->widgets) {
      if (w.kind == "room") {
        room = &w;
        break;
      }
    }
    REQUIRE(room != nullptr);
    Rect r = s->rect(room->col, room->row, room->w, room->h);
    s->session().take_actions();
    s->tap(r.left + r.width() / 2, r.top + 24);
    CHECK_MESSAGE(s->session().take_actions().empty(), "the waking touch was no tap on the room");
    CHECK(s->app().rest().state() == fz::client::RestState::AwakeAtNight);
    CHECK_FALSE(s->app().rest().night_face());
    CHECK(s->app().nav().page_id() == "home");
    CHECK_FALSE(s->app().assistant().asleep());
  }
  CHECK(b.drawn_light.back() == 50);
  CHECK(b.native_light.back() == 50);
  b.each([](host::Stage& s) { s.settle(1500); });
  b.compare("woken");
  // the next touch is a tap
  for (host::Stage* s : {&b.drawn, &b.native}) {
    const fz::model::PageSpec* home = s->app().nav().frame_template()->page("home");
    for (const auto& w : home->widgets) {
      if (w.kind != "room") continue;
      Rect r = s->rect(w.col, w.row, w.w, w.h);
      s->session().take_actions();
      s->tap(r.left + r.width() / 2, r.top + 24);
      CHECK_FALSE(s->session().take_actions().empty());
      break;
    }
  }
  // idle: asleep again
  b.each([](host::Stage& s) { s.settle(61000); });
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(s->app().rest().night_face());
  CHECK(b.drawn_light.back() == 10);
}

TEST_CASE("rest: a drag that began with the waking touch is swallowed to its end") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  night_mode(s, fz::proto::NightMode::On);
  s.settle(5000);
  s.app().touch_down(300, 400, s.now());
  s.frame();
  s.app().touch_move(300, 300, s.now());
  s.app().touch_long(s.now());
  s.app().touch_up(300, 200, false, s.now());
  s.frame();
  CHECK(s.app().rest().state() == fz::client::RestState::AwakeAtNight);
  CHECK(s.session().take_actions().empty());
  // the next one is not swallowed
  rail_tap(s, 1);
  CHECK(s.app().nav().page_id() == "raeume");
}

TEST_CASE("rest: a waking touch whose release never comes does not leave the panel deaf") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  night_mode(s, fz::proto::NightMode::On);
  s.settle(5000);
  s.app().touch_down(300, 400, s.now());  // wakes the panel; LVGL never reports the release
  s.frame();
  CHECK(s.app().rest().state() == fz::client::RestState::AwakeAtNight);
  s.settle(500);
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  float x = (rail[1].box.left + rail[1].box.right) / 2, y = (rail[1].box.top + rail[1].box.bottom) / 2;
  s.tap(x, y);  // the next touch must count in full
  CHECK(s.app().nav().page_id() == "raeume");
}

fz::proto::Assistant cue_preset(const char* preset_name) {
  fz::proto::Assistant cue;
  cue.preset = preset_name;
  return cue;
}

TEST_CASE("rest: by day the assistant idles after two minutes and a touch rouses it and counts") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { s.settle(121000); });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::Dozing);
    CHECK(preset(*s) == "doest");
    CHECK_FALSE(s->app().rest().night_face());
  }
  b.compare("dozing");
  for (host::Stage* s : {&b.drawn, &b.native}) {
    rail_tap(*s, 1);  // not swallowed: this tap changed the page
    CHECK(s->app().nav().page_id() == "raeume");
    CHECK(s->app().rest().state() == fz::client::RestState::Awake);
  }
  b.each([](host::Stage& s) { s.settle(1000); });
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(preset(*s) == "wach_neutral");
  CHECK(b.drawn_light.empty());  // the backlight is 100 all day: reported once at the start
}

TEST_CASE("rest: after five minutes it falls asleep by day, the page stays and dims, the first touch only wakes it") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { s.settle(305000); });  // and the eyes close: sleep_close takes 3.6 s
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::DaySleep);
    // day nap: sleep pose held static, but the tile keeps its day colors (night look is for
    // the real night face only)
    CHECK(s->app().assistant().rig().tile_state == "sleep");
    CHECK_FALSE(s->app().assistant().rig().night);
    CHECK(s->app().assistant().rest_static());
    CHECK_FALSE(s->app().rest().night_face());  // not the night face: the page is still there
    CHECK_FALSE(s->app().assistant().asleep());  // the night rules for messages are for the night
    CHECK(s->app().assistant().napping());
    CHECK(s->app().assistant().rest_static());
  }
  CHECK(b.drawn_light.back() == 30);
  CHECK(b.native_light.back() == 30);
  b.compare("napping");
  // a touch on the rail: only wakes, the page does not change
  for (host::Stage* s : {&b.drawn, &b.native}) {
    s->session().take_actions();
    rail_tap(*s, 1);
    CHECK(s->app().nav().page_id() == "home");
    CHECK(s->app().rest().state() == fz::client::RestState::Awake);
    CHECK_FALSE(s->app().assistant().napping());
    CHECK(s->session().take_actions().empty());
  }
  CHECK(b.drawn_light.back() == 100);
  CHECK(b.native_light.back() == 100);
  b.each([](host::Stage& s) { s.settle(1500); });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(preset(*s) == "wach_neutral");
    CHECK_FALSE(sleeping_look(*s));
    rail_tap(*s, 1);  // the next touch counts
    CHECK(s->app().nav().page_id() == "raeume");
  }
  b.compare("awake again");
}

TEST_CASE("rest: a cue from the hub wakes a dozing or napping assistant and starts the count again") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { s.settle(121000); });  // idle
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(cue_preset("zuhoeren")));
    s.settle(100);
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::Awake);
    CHECK(preset(*s) == "zuhoeren");
  }
  // 100 s later it would still be before the doze that the cue pushed back; 130 s later it is idle again
  b.each([](host::Stage& s) { s.settle(100000); });
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(s->app().rest().state() == fz::client::RestState::Awake);
  b.each([](host::Stage& s) { s.settle(30000); });
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(s->app().rest().state() == fz::client::RestState::Dozing);
  b.each([](host::Stage& s) { s.settle(200000); });  // asleep by day
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(s->app().rest().state() == fz::client::RestState::DaySleep);
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(cue_preset("freut_sich")));
    s.settle(300);
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::Awake);
    CHECK_FALSE(sleeping_look(*s));
    CHECK(preset(*s) == "freut_sich");
  }
  CHECK(b.drawn_light.back() == 100);
  CHECK(b.native_light.back() == 100);
}

TEST_CASE("rest: a message wakes a napping assistant by day and plays as the sender asked") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { s.settle(301000); });
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(s->app().rest().state() == fz::client::RestState::DaySleep);
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(message("m1", fz::proto::MessageSurface::Bubble, fz::proto::MessagePriority::Normal)));
    s.settle(2000);
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::Awake);
    REQUIRE(s->app().assistant().shown().has_value());
    CHECK(s->app().assistant().shown()->surface == "bubble");  // by day it is not turned into a badge
    CHECK_FALSE(sleeping_look(*s));
  }
  CHECK(b.drawn_light.back() == 100);
}

TEST_CASE("rest: in the night face the assistant ignores agent states") {
  Both b;
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(cue_preset("spricht")));
    s.settle(500);
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().night_face());
    CHECK(sleeping_look(*s));  // still frozen; the cue was ignored
    CHECK(preset(*s) != "spricht");
  }
  CHECK(b.drawn_light.back() == 10);
  // a touched night panel is awake, and then a cue is shown
  b.each([](host::Stage& s) { s.tap(300, 500); });
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(cue_preset("spricht")));
    s.settle(300);
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::AwakeAtNight);
    CHECK(preset(*s) == "spricht");
  }
}

TEST_CASE("rest: at night a message waits as a badge, and the waking touch shows it as a bubble") {
  Both b;
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(message("m1", fz::proto::MessageSurface::Bubble, fz::proto::MessagePriority::Normal)));
    s.settle(2000);
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    REQUIRE(s->app().assistant().shown().has_value());
    CHECK(s->app().assistant().shown()->surface == "badge");  // asked for a bubble, a sleeper gets a badge
    CHECK(sleeping_look(*s));
    CHECK(s->app().rest().night_face());
  }
  b.compare("badge at night");
  b.each([](host::Stage& s) { s.tap(300, 500); });  // the waking touch
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().assistant().shown()->surface == "badge");  // not at once: the eyes wake first
  }
  b.each([](host::Stage& s) { s.settle(1500); });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    REQUIRE(s->app().assistant().shown().has_value());
    CHECK(s->app().assistant().shown()->surface == "bubble");
    CHECK(s->app().nav().page_id() == "home");
    CHECK_FALSE(s->app().rest().night_face());
  }
  b.compare("the badge as a bubble");
}

TEST_CASE("rest: a critical message takes over at full brightness and a tap on it does not wake the panel") {
  Both b;
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });
  b.each([](host::Stage& s) {
    s.session().on_text(s.hub().text(message("alarm", fz::proto::MessageSurface::Takeover, fz::proto::MessagePriority::Critical)));
    s.settle(500);
  });
  CHECK(b.drawn_light.back() == 100);
  CHECK(b.native_light.back() == 100);
  b.compare("takeover at night");
  b.each([](host::Stage& s) {
    s.session().take_actions();
    s.tap(300, 500);
    s.settle(3000);  // the clock grows back (the native one in eighths), the eyes close again
  });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK_FALSE(s->app().view().has_takeover());
    CHECK(s->app().rest().night_face());  // answered, and the panel sleeps on
    CHECK(sleeping_look(*s));
  }
  CHECK(b.drawn_light.back() == 10);
  CHECK(b.native_light.back() == 10);
  b.compare("asleep again after the takeover");
}

TEST_CASE("rest: night_mode off by night stays awake, auto follows the clock again") {
  host::Stage s(repo(), portrait(), "wand-7zoll-hochkant", "wall-600x1024", true);
  night_mode(s, fz::proto::NightMode::On);
  s.settle(3000);
  CHECK(s.app().rest().night_face());
  night_mode(s, fz::proto::NightMode::Off);
  s.settle(2000);
  CHECK_FALSE(s.app().rest().night_face());
  CHECK(s.native()->shown_page() == "home");
  night_mode(s, fz::proto::NightMode::Auto);  // 11:07: day
  s.settle(1000);
  CHECK_FALSE(s.app().rest().night_face());
}
