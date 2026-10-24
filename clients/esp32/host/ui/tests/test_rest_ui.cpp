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

// Asleep as the eyes show it: the sleeping tile and the z (sleep_close ends so, whatever the preset is called).
bool sleeping_look(host::Stage& s) {
  const auto& rig = s.app().assistant().rig();
  return rig.tile_state == "sleep" && rig.zz_since() >= 0 && rig.night;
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
  // Sharp: the sleeping z and the night colours differ by little (dark ink on slate).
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

TEST_CASE("rest: the night face is black with the assistant asleep in the middle, the same in both renderers") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });  // sleep_close, then the z
  const auto& night = fz::theme::builtin().night;
  for (host::Stage* s : {&b.drawn, &b.native}) {
    REQUIRE(s->app().rest().night_face());
    CHECK(s->app().assistant().asleep());
    CHECK(sleeping_look(*s));
    pngio::Image image = s->shoot();
    Rect box = s->app().view().night_box();
    CHECK(box.width() == doctest::Approx(536.0));
    CHECK(box.height() < 300.0f);  // as tall as the habitat is, not the whole grid
    CHECK(image.pixel(2, 2) == night.bg);                    // the corners are black
    CHECK(image.pixel(300, 20) == night.bg);                 // so is the top: no page, no rail
    CHECK(image.pixel(300, 1010) == night.bg);               // and the bottom: no rail
    CHECK(image.pixel(40, static_cast<int>(box.top) + 10) != night.bg);  // the tile
  }
  CHECK(b.drawn_light.back() == 10);
  CHECK(b.native_light.back() == 10);
  b.compare("night face");
  // The sleeping z drift up and right from the left eye (three, 800 ms apart, 2.4 s loops): the pixel
  // comparison above is too coarse to see them (dark ink on slate), so count them on the native side
  // and compare the picture of the drawn side with two moments of the animation.
  CHECK(b.native.native()->sleeping_z_shown() >= 1);
  CHECK(b.native.native()->sleeping_z_shown() <= 3);
  b.each([](host::Stage& s) { s.settle(1200); });
  CHECK(b.native.native()->sleeping_z_shown() >= 1);
  b.compare("night face, a moment later");
  // a native renderer has no objects of the rail on show
  CHECK(b.native.native()->shown_page() == "__night");
}

TEST_CASE("rest: the first touch at night only wakes, then the home page shows dimmed until idle") {
  Both b;
  b.each([](host::Stage& s) { night_mode(s, fz::proto::NightMode::On); });
  b.each([](host::Stage& s) { s.settle(5000); });
  // a touch on where a light is on the home page
  for (host::Stage* s : {&b.drawn, &b.native}) {
    const fz::model::PageSpec* home = s->app().nav().frame_template()->page("home");
    const fz::model::WidgetSpec* light = nullptr;
    for (const auto& w : home->widgets) {
      if (w.kind == "light") light = &w;
    }
    REQUIRE(light != nullptr);
    Rect r = s->rect(light->col, light->row, light->w, light->h);
    s->session().take_actions();
    s->tap(r.left + r.width() / 2, r.top + 24);
    CHECK_MESSAGE(s->session().take_actions().empty(), "the waking touch was no tap on the light");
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
      if (w.kind != "light") continue;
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
  CHECK(s.app().nav().page_id() == "licht");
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
  CHECK(s.app().nav().page_id() == "licht");
}

TEST_CASE("rest: by day the assistant dozes after five minutes and a touch rouses it and counts") {
  Both b;
  b.each([](host::Stage& s) { s.settle(500); });
  b.each([](host::Stage& s) { s.settle(301000); });
  for (host::Stage* s : {&b.drawn, &b.native}) {
    CHECK(s->app().rest().state() == fz::client::RestState::Dozing);
    CHECK(preset(*s) == "doest");
    CHECK_FALSE(s->app().rest().night_face());
  }
  b.compare("dozing");
  for (host::Stage* s : {&b.drawn, &b.native}) {
    rail_tap(*s, 1);  // not swallowed: this tap changed the page
    CHECK(s->app().nav().page_id() == "licht");
    CHECK(s->app().rest().state() == fz::client::RestState::Awake);
  }
  b.each([](host::Stage& s) { s.settle(1000); });
  for (host::Stage* s : {&b.drawn, &b.native}) CHECK(preset(*s) == "wach_neutral");
  CHECK(b.drawn_light.empty());  // the backlight is 100 all day: reported once at the start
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
