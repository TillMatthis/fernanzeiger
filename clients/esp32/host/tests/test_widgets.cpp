// The text, time, calendar, navigation and message logic: ClockFormatTest, FeedLogicTest,
// PanelNavTest, MessageLayoutTest and the checks on the German strings.
#include <memory>
#include <set>

#include "doctest.h"
#include "fz/assistant.h"
#include "fz/calendar.h"
#include "fz/model.h"
#include "fz/nav.h"
#include "fz/panel.h"
#include "fz/text.h"
#include "fz/time.h"
#include "support.h"

using namespace fz;
using namespace fz::client;

namespace {

model::FrameTemplate family() {
  auto doc = json::parse(support::read(support::repo("protocol/templates/kueche-flur.json")));
  REQUIRE(doc.ok);
  auto parsed = model::parse_template(doc.value, *model::Profiles::builtin().find("wall-1280x800"));
  REQUIRE_MESSAGE(parsed.value.has_value(), parsed.error);
  return *parsed.value;
}

std::int64_t berlin(int y, int m, int d, int hh, int mm) {
  return time::ms_from_civil(y, m, d, hh, mm, 0, 0, time::Zone::central_europe());
}

proto::CalendarEvent event(const std::string& entity, const std::string& summary, std::int64_t start,
                           std::int64_t end, bool all_day = false) {
  proto::CalendarEvent e;
  e.entity_id = entity;
  e.summary = summary;
  e.start_ms = start;
  e.end_ms = end;
  e.all_day = all_day;
  return e;
}

proto::ForecastSlot slot(const std::string& at, std::optional<int> temperature, const std::string& condition,
                         std::optional<int> low = std::nullopt) {
  proto::ForecastSlot s;
  s.at = at;
  s.temperature = temperature;
  s.condition = condition;
  s.low = low;
  return s;
}

}  // namespace

// ---- time ----

TEST_CASE("time: civil dates, weekdays and ISO weeks") {
  time::Civil epoch = time::civil_from_ms(0, time::Zone::utc());
  CHECK(epoch.year == 1970);
  CHECK(epoch.weekday == 4);  // a Thursday
  CHECK(epoch.iso_week == 1);
  CHECK(time::civil_from_ms(-1, time::Zone::utc()).year == 1969);
  CHECK(time::civil_from_ms(-1, time::Zone::utc()).hour == 23);
  CHECK(time::weekday_of(2026, 10, 15) == 4);
  CHECK(time::weekday_of(2000, 2, 29) == 2);  // a leap day, a Tuesday
  time::Civil leap = time::civil_from_ms(time::ms_from_civil(2024, 2, 29, 12, 30, 45, 250, time::Zone::utc()), time::Zone::utc());
  CHECK((leap.year == 2024 && leap.month == 2 && leap.day == 29 && leap.hour == 12 && leap.minute == 30 &&
         leap.second == 45 && leap.millisecond == 250));
  // ISO weeks at the turn of the year
  auto week = [](int y, int m, int d) { return time::civil_from_ms(time::ms_from_civil(y, m, d, 12, 0, 0, 0, time::Zone::utc()), time::Zone::utc()).iso_week; };
  CHECK(week(2021, 1, 3) == 53);
  CHECK(week(2021, 1, 4) == 1);
  CHECK(week(2024, 12, 30) == 1);
  CHECK(week(2026, 1, 1) == 1);
  CHECK(week(2026, 12, 31) == 53);
  CHECK(week(2026, 10, 15) == 42);
}

TEST_CASE("time: central europe switches at 01:00 UTC on the last Sundays of March and October") {
  time::Zone berlin_zone = time::Zone::central_europe();
  auto utc = [](int y, int m, int d, int hh, int mm) { return time::ms_from_civil(y, m, d, hh, mm, 0, 0, time::Zone::utc()); };
  CHECK(berlin_zone.offset_minutes(utc(2026, 3, 29, 0, 59)) == 60);
  CHECK(berlin_zone.offset_minutes(utc(2026, 3, 29, 1, 0)) == 120);
  CHECK(berlin_zone.offset_minutes(utc(2026, 10, 25, 0, 59)) == 120);
  CHECK(berlin_zone.offset_minutes(utc(2026, 10, 25, 1, 0)) == 60);
  CHECK(berlin_zone.offset_minutes(utc(2026, 7, 1, 0, 0)) == 120);
  CHECK(berlin_zone.offset_minutes(utc(2026, 1, 1, 0, 0)) == 60);
  // a day with the clocks going back is 25 hours long
  std::int64_t midnight = berlin(2026, 10, 25, 0, 0);
  CHECK(time::start_of_next_day_ms(midnight, berlin_zone) - midnight == 25 * time::kMsPerHour);
  std::int64_t spring = berlin(2026, 3, 29, 0, 0);
  CHECK(time::start_of_next_day_ms(spring, berlin_zone) - spring == 23 * time::kMsPerHour);
  CHECK(time::start_of_day_ms(berlin(2026, 10, 15, 11, 7), berlin_zone) == berlin(2026, 10, 15, 0, 0));
}

// ---- strings ----

TEST_CASE("text: German upper case and first letters") {
  CHECK(text::upper_de("Heizen") == "HEIZEN");
  CHECK(text::upper_de("K\xC3\xBChlen") == "K\xC3\x9CHLEN");
  CHECK(text::upper_de("Stra\xC3\x9F" "e") == "STRASSE");
  CHECK(text::upper_de("Tippen zum Schlie\xC3\x9F" "en") == "TIPPEN ZUM SCHLIESSEN");
  CHECK(text::capitalize_first("heat") == "Heat");
  CHECK(text::capitalize_first("\xC3\xB6" "l") == "\xC3\x96" "l");
  CHECK(text::capitalize_first("").empty());
}

TEST_CASE("climate text: degrees, steps and labels") {
  using namespace text::climate;
  CHECK(degrees(206) == "20,6");
  CHECK(degrees(180) == "18");
  CHECK(degrees(-5) == "-0,5");
  CHECK(fixed(210) == "21,0");
  CHECK(snap(203) == 205);
  CHECK(snap(999) == 250);
  CHECK(snap(0) == 150);
  CHECK(snap(207) == 205);
  CHECK(snap(208) == 210);
  CHECK(from_fraction(0.0f) == 150);
  CHECK(from_fraction(1.0f) == 250);
  CHECK(from_fraction(0.5f) == 200);
  CHECK(fraction(250) == doctest::Approx(1.0f));
  CHECK(heating(std::string("heating")));
  CHECK_FALSE(heating(std::string("idle")));
  CHECK_FALSE(heating(std::nullopt));
  CHECK(mode_label("auto") == "Auto");
  CHECK(mode_label("heat") == "Heizen");
  CHECK(mode_label("cool") == "K\xC3\xBChlen");
  CHECK(mode_label("fan_only") == "L\xC3\xBC" "ften");
  CHECK(mode_label("eco") == "Eco");
  CHECK(soll(210) == "Soll 21,0\xC2\xB0");
  CHECK(soll(205) == "Soll 20,5\xC2\xB0");
  CHECK(soll(std::nullopt) == "Soll \xE2\x80\x94");
  CHECK(mode_pill("auto") == "AUTO");
  CHECK(mode_pill("off") == "AUS");
  CHECK(preset_label("Eco", 180) == "Eco 18\xC2\xB0");
  CHECK(preset_label("Normal", 205) == "Normal 20,5\xC2\xB0");
  CHECK(indoor_value(206, std::string("auto")) == "20,6\xC2\xB0 \xC2\xB7 Auto");
  CHECK(indoor_value(std::nullopt, std::nullopt) == "\xE2\x80\x94 \xC2\xB7 \xE2\x80\x94");
  CHECK(presets().size() == 3);
  CHECK(modes().size() == 3);
  CHECK(std::string(kIndoor) == "Innen");
}

TEST_CASE("weather text: lines, icons, high and low") {
  std::vector<proto::ForecastSlot> hourly = {slot("2026-10-15T12:00:00+02:00", 140, "cloudy"),
                                             slot("2026-10-15T15:00:00+02:00", 130, "rainy")};
  CHECK(text::weather::line("cloudy", hourly, 11) == "Regen ab 15 Uhr");
  CHECK(text::weather::line("rainy", hourly, 11) == "Regen");
  CHECK(text::weather::line("cloudy", hourly, 15) == "Bew\xC3\xB6lkt");  // the rain is not later any more
  CHECK(text::weather::weekday("2026-10-16") == "Fr");
  CHECK(text::weather::weekday("nonsense") == "");
  CHECK(text::weather::icon("clear-night") == "sun");
  CHECK(text::weather::icon("pouring") == "droplet");
  CHECK(text::weather::icon("unknown-condition") == "cloud");
  CHECK(text::weather::label("partlycloudy") == "Teils bew\xC3\xB6lkt");
  CHECK(text::weather::label("") == "\xE2\x80\x94");
  CHECK(text::weather::label("windy-variant") == "Windig");
  CHECK(text::weather::label("some-new-thing") == "Some new thing");
  CHECK(text::weather::hour_of("2026-10-15T15:00:00+02:00") == 15);
  CHECK_FALSE(text::weather::hour_of("2026-10-15").has_value());
  CHECK_FALSE(text::weather::hour_of("2026-10-15T99:00").has_value());
  CHECK(text::weather::date_of("2026-10-15T15:00:00") == "2026-10-15");
  CHECK_FALSE(text::weather::date_of("15.10.2026").has_value());

  CHECK_FALSE(text::weather::shows_hourly_strip(1));
  CHECK(text::weather::shows_hourly_strip(2));
  std::vector<proto::ForecastSlot> daily = {slot("2026-10-16", 152, "cloudy", 80)};
  CHECK(text::weather::hi_lo(daily, {}, "2026-10-16") == "15,2\xC2\xB0 / 8\xC2\xB0");
  std::vector<proto::ForecastSlot> hours = {slot("2026-10-15T08:00:00+02:00", 90, "cloudy"),
                                            slot("2026-10-15T15:00:00+02:00", 140, "rainy")};
  CHECK(text::weather::hi_lo({}, hours, "2026-10-15") == "14\xC2\xB0 / 9\xC2\xB0");
  CHECK(text::weather::hi_lo({}, {}, "2026-10-15") == "\xE2\x80\x94");
  CHECK(text::weather::today(berlin(2026, 10, 15, 23, 30), time::Zone::central_europe()) == "2026-10-15");
  CHECK(text::weather::today(berlin(2026, 10, 15, 23, 30), time::Zone::utc()) == "2026-10-15");
  CHECK(text::weather::today(berlin(2026, 10, 15, 0, 30), time::Zone::utc()) == "2026-10-14");
}

TEST_CASE("clock face: October 15th 2026 is a Thursday in ISO week 42") {
  text::ClockFace face = text::clock_face(berlin(2026, 10, 15, 11, 7), time::Zone::central_europe());
  CHECK(face.time == "11:07");
  CHECK(face.date == "Donnerstag, 15. Oktober");
  CHECK(face.week == "KW 42");
  CHECK(text::clock_face(berlin(2026, 3, 1, 9, 5), time::Zone::central_europe()).date == "Sonntag, 1. M\xC3\xA4rz");
}

TEST_CASE("labels: wrapping, titles, captions") {
  using namespace text::labels;
  CHECK(wrap_two("Guten Morgen", [](const std::string&) { return true; }) == std::vector<std::string>{"Guten Morgen"});
  CHECK(wrap_two("Guten Morgen", [](const std::string&) { return false; }) == std::vector<std::string>{"Guten", "Morgen"});
  CHECK(wrap_two("Essen", [](const std::string&) { return false; }) == std::vector<std::string>{"Essen"});
  CHECK(wrap_two("Ganz langer Szenenname", [](const std::string& s) { return s.size() <= 12; }) ==
        std::vector<std::string>{"Ganz langer", "Szenenname"});
  CHECK(entities(1) == "1 entity");
  CHECK(entities(24) == "24 entities");
  CHECK(kind_title("cover_group") == "Rollo");
  CHECK(kind_title("hologram") == "hologram");
  CHECK(overview_caption(1, 0) == "1 Seite \xC2\xB7 Tippen zum \xC3\x96" "ffnen");
  CHECK(overview_caption(5, 2) == "5 Seiten \xC2\xB7 2 versteckt \xC2\xB7 Tippen zum \xC3\x96" "ffnen");
  CHECK(std::string(kCoverClosing) == "Schlie\xC3\x9F" "t");
}

// ---- calendar ----

TEST_CASE("calendar: the school filter renames the page and resets on leave and idle") {
  model::FrameTemplate t = family();
  const model::PageSpec* page = t.page("kalender");
  REQUIRE(page != nullptr);
  auto chips = calendar::chips(*page, t.calendars);
  REQUIRE(chips.size() == 3);
  CHECK(chips[0].id == "familie");
  CHECK(chips[1].id == "schule");
  CHECK(chips[2].id == "martina");
  CHECK(chips[1].title == "Schulplan");
  CHECK(chips[2].color == "martina");
  CHECK(chips[2].label == "Martina");
  CHECK(chips[2].title == "Martina Arbeit");
  CHECK(calendar::title(*page, calendar::kAll, chips) == "Familienkalender");
  CHECK(calendar::title(*page, "schule", chips) == "Schulplan");
  CHECK(calendar::resets_on_leave(*page));
  CHECK(calendar::resets_on_idle(*page));

  calendar::CalendarFilters filters;
  filters.select(page->id, "schule");
  CHECK(filters.current(*page) == "schule");
  filters.leave(page);
  CHECK(filters.current(*page) == "alle");
  filters.select(page->id, "martina");
  filters.idle(t.pages);
  CHECK(filters.current(*page) == "alle");
}

TEST_CASE("calendar: the widget subset, the week and overlapping events") {
  model::FrameTemplate t = family();
  const model::PageSpec* home = t.page("home");
  REQUIRE(home != nullptr);
  const model::WidgetSpec* widget = nullptr;
  for (const model::WidgetSpec& w : home->widgets) {
    if (w.kind == "calendar") widget = &w;
  }
  REQUIRE(widget != nullptr);
  auto allowed = calendar::widget_ids(widget->options);
  REQUIRE(allowed.has_value());
  CHECK(*allowed == std::vector<std::string>{"familie", "schule", "martina"});
  CHECK(calendar::matches("alle", std::string("schule"), allowed));
  CHECK_FALSE(calendar::matches("familie", std::string("schule"), allowed));
  CHECK_FALSE(calendar::matches("alle", std::string("other"), allowed));
  CHECK(calendar::matches("alle", std::nullopt, std::nullopt));
  CHECK_FALSE(calendar::matches("schule", std::nullopt, std::nullopt));

  time::Zone zone = time::Zone::central_europe();
  std::int64_t now = berlin(2026, 10, 15, 11, 7);
  auto days = calendar::week(now, zone);
  REQUIRE(days.size() == 7);
  CHECK(days.front().ymd == "2026-10-12");
  CHECK(days.back().ymd == "2026-10-18");
  CHECK(days.front().label == "Mo 12.");
  const calendar::DayWindow* thursday = nullptr;
  for (const auto& d : days) {
    if (d.ymd == "2026-10-15") {
      thursday = &d;
      CHECK(d.today);
    } else {
      CHECK_FALSE(d.today);
    }
  }
  REQUIRE(thursday != nullptr);
  // the week with the clocks going back has a 25 hour day
  auto autumn = calendar::week(berlin(2026, 10, 22, 9, 0), zone);
  CHECK(autumn[6].end_ms - autumn[6].start_ms == 25 * time::kMsPerHour);

  auto school = event("calendar.stundenplan", "Schule", berlin(2026, 10, 15, 7, 45), berlin(2026, 10, 15, 13, 15));
  auto swim = event("calendar.familie", "Schwimmen", berlin(2026, 10, 15, 16, 30), berlin(2026, 10, 15, 17, 30));
  CHECK(calendar::today_events({swim, school}, *thursday).size() == 2);
  CHECK(calendar::today_events({swim, school}, *thursday)[0].summary == "Schule");
  auto placed = calendar::place({school, swim});
  for (const auto& p : placed) CHECK(p.columns == 1);
  auto clash = event("calendar.familie", "Parallel", school.start_ms, school.end_ms);
  auto overlap = calendar::place({school, clash});
  std::set<int> columns;
  for (const auto& p : overlap) {
    columns.insert(p.column);
    CHECK(p.columns == 2);
  }
  CHECK(columns == std::set<int>{0, 1});
}

TEST_CASE("calendar: all-day events use UTC dates, upcoming picks the next one") {
  time::Zone zone = time::Zone::central_europe();
  auto days = calendar::week(berlin(2026, 10, 15, 11, 7), zone);
  auto utc_midnight = [](int d) { return time::ms_from_civil(2026, 10, d, 0, 0, 0, 0, time::Zone::utc()); };
  proto::CalendarEvent holiday = event("calendar.familie", "Ferien", utc_midnight(14), utc_midnight(17), true);
  CHECK(calendar::on_day(holiday, days[2]));   // Wed 14th
  CHECK(calendar::on_day(holiday, days[3]));   // Thu 15th
  CHECK(calendar::on_day(holiday, days[4]));   // Fri 16th
  CHECK_FALSE(calendar::on_day(holiday, days[5]));  // Sat 17th: the end is exclusive
  CHECK_FALSE(calendar::on_day(holiday, days[1]));
  CHECK(calendar::utc_date(utc_midnight(15)) == "2026-10-15");

  // timed events come before all-day ones in a day's list
  auto timed = event("calendar.familie", "Zahnarzt", berlin(2026, 10, 15, 14, 0), berlin(2026, 10, 15, 15, 0));
  auto list = calendar::today_events({holiday, timed}, days[3]);
  REQUIRE(list.size() == 2);
  CHECK(list[0].summary == "Zahnarzt");

  std::int64_t now = berlin(2026, 10, 15, 11, 7);
  auto soon = event("a", "soon", berlin(2026, 10, 15, 12, 0), berlin(2026, 10, 15, 13, 0));
  auto later = event("a", "later", berlin(2026, 10, 16, 12, 0), berlin(2026, 10, 16, 13, 0));
  auto past = event("a", "past", berlin(2026, 10, 14, 12, 0), berlin(2026, 10, 14, 13, 0));
  CHECK(calendar::upcoming({later, soon, past}, now)->summary == "soon");
  CHECK(calendar::upcoming({past}, now)->summary == "past");   // nothing ahead: the latest one
  CHECK_FALSE(calendar::upcoming({}, now).has_value());
}

// ---- navigation ----

TEST_CASE("nav: idle returns home and closes the overlay") {
  PanelNav nav;
  nav.apply_template(family());
  nav.touch(0);
  nav.open_page("raeume");
  nav.open_overlay("raeume/r_kueche");
  CHECK_FALSE(nav.idle_due(59999));
  CHECK(nav.idle_due(60000));
  CHECK(nav.go_idle());
  CHECK(nav.page_id() == "home");
  CHECK_FALSE(nav.overview());
  CHECK_FALSE(nav.overlay_key().has_value());
  CHECK_FALSE(nav.go_idle());
}

TEST_CASE("nav: pages, overview, overlays and details") {
  PanelNav nav;
  CHECK_FALSE(nav.idle_due(1000000));  // no template, no timeout
  nav.open_page("home");
  CHECK_FALSE(nav.frame_template() != nullptr);
  nav.apply_template(family());
  nav.open_page("nope");
  CHECK(nav.page_id() == "home");
  nav.open_overview();
  CHECK(nav.overview());
  nav.open_page("raeume");
  CHECK_FALSE(nav.overview());
  nav.open_heat("climate.a");
  CHECK(nav.overlay_key() == "heat/climate.a");
  nav.open_details("raeume/r_kueche");
  CHECK(nav.details_key() == "raeume/r_kueche");
  CHECK_FALSE(nav.overlay_key().has_value());
  nav.open_overlay("raeume/nope");
  CHECK_FALSE(nav.overlay_key().has_value());
  // a template without the open page sends the tile home
  model::FrameTemplate small;
  small.frame_id = "x";
  model::PageSpec only;
  only.id = "start";
  only.title = "Start";
  small.pages = {only};
  small.idle.home_page = "start";
  nav.apply_template(small);
  CHECK(nav.page_id() == "start");
  CHECK_FALSE(nav.details_key().has_value());
}

TEST_CASE("rail and overview: the family template on the Android panel") {
  model::FrameTemplate t = family();
  const model::Profile& p = *model::Profiles::builtin().find("wall-1280x800");
  auto slots = panel::rail(t, p);
  REQUIRE_FALSE(slots.empty());
  CHECK(slots.front().page == "home");
  CHECK(slots.back().overview);
  CHECK(slots.back().box.top == static_cast<float>(p.height - panel::kRailPadY - p.rail.item));  // PanelNavTest
  for (const auto& s : slots) CHECK(s.page != "diagnose");
  // the slots stack from the top, one item and one gap apart, and none reaches the overview button
  REQUIRE(slots.size() >= 3);
  // (24 px above, 8 px between: the Android panel's values, written out so the constants cannot drift)
  CHECK(slots[0].box.top == 24.0f);
  for (std::size_t i = 1; i + 1 < slots.size(); ++i) {
    CHECK(slots[i].box.top == slots[i - 1].box.top + static_cast<float>(p.rail.item) + 8.0f);
    CHECK(slots[i].box.bottom + 8.0f <= slots.back().box.top);
  }
  auto cards = panel::overview_cards(t.pages, p);
  CHECK(cards.size() == t.pages.size());
  bool any_hidden = false;
  for (const auto& c : cards) any_hidden = any_hidden || c.page->hidden;
  CHECK(any_hidden);
  CHECK(cards.front().outer.width() == 272.0f);
}

TEST_CASE("rail and overview: the 7 inch panel") {
  const model::Profile& p = *model::Profiles::builtin().find("wall-1024x600");
  auto doc = json::parse(support::read(support::repo("protocol/templates/wand-7zoll.json")));
  REQUIRE(doc.ok);
  auto parsed = model::parse_template(doc.value, p);
  REQUIRE(parsed.value.has_value());
  auto slots = panel::rail(*parsed.value, p);
  REQUIRE(slots.size() == 2);  // Home and the overview button
  CHECK(slots[0].page == "home");
  CHECK(slots[1].overview);
  CHECK(slots[1].box.top == 600.0f - 24.0f - 72.0f);
  CHECK(slots[1].box.height() == 72.0f);
  CHECK(slots[0].box.left == (88.0f - 72.0f) / 2.0f);
  // one page: one card, in the content area
  auto cards = panel::overview_cards(parsed.value->pages, p);
  REQUIRE(cards.size() == 1);
  CHECK(cards[0].outer.left == static_cast<float>(p.cell_x(0)));
  CHECK(cards[0].outer.width() == static_cast<float>(p.span(5)));
  // a profile without a rail has no rail slots
  model::Profile satellite = p;
  satellite.rail = {model::RailPosition::None, 0, 0};
  CHECK(panel::rail(*parsed.value, satellite).empty());
}

TEST_CASE("rail and overview: a bottom rail runs left to right") {
  model::FrameTemplate t = family();
  const model::Profile& p = *model::Profiles::builtin().find("wall-600x1024");
  auto slots = panel::rail(t, p);
  REQUIRE(slots.size() >= 3);
  CHECK(slots.front().page == "home");
  CHECK(slots.back().overview);
  // centred across the 88 px rail at the bottom: 8 px above and below a 72 px item
  for (const auto& s : slots) {
    CHECK(s.box.top == 1024.0f - 88.0f + 8.0f);
    CHECK(s.box.height() == 72.0f);
  }
  // 24 px in from the left, one item and one gap apart, the overview button 24 px from the right
  CHECK(slots[0].box.left == 24.0f);
  for (std::size_t i = 1; i + 1 < slots.size(); ++i) {
    CHECK(slots[i].box.left == slots[i - 1].box.left + 72.0f + 8.0f);
    CHECK(slots[i].box.right + 8.0f <= slots.back().box.left);
  }
  CHECK(slots.back().box.left == 600.0f - 24.0f - 72.0f);
  // the overview and the sheets stay above the rail
  float rail_top = p.rail_box().top;
  for (const auto& c : panel::overview_cards(t.pages, p)) CHECK(c.outer.bottom <= rail_top);
  CHECK(panel::overview_card_top(p) == static_cast<float>(16 + panel::kOverviewHeader + panel::kOverviewGap));
  panel::Sheets sheets = panel::sheets(p);
  CHECK(sheets.overlay.bottom <= rail_top);
  CHECK((sheets.overlay.top + sheets.overlay.bottom) / 2.0f == doctest::Approx(rail_top / 2.0f));
  // three cards across, one per grid column, each as tall as its page is (a portrait preview)
  auto cards = panel::overview_cards(t.pages, p);
  REQUIRE(cards.size() >= 4);
  CHECK(cards[0].outer.left == static_cast<float>(p.cell_x(0)));
  CHECK(cards[0].outer.width() == static_cast<float>(p.grid.cell));
  CHECK(cards[1].outer.left == static_cast<float>(p.cell_x(1)));
  CHECK(cards[2].outer.left == static_cast<float>(p.cell_x(2)));
  CHECK(cards[2].outer.right == static_cast<float>(p.cell_x(0) + p.span(3)));
  CHECK(cards[3].outer.left == cards[0].outer.left);  // the fourth page starts the second row
  CHECK(cards[3].outer.top > cards[0].outer.bottom);
  CHECK(cards[0].preview.height() > cards[0].preview.width());
  // on a top rail the content moves down instead
  model::Profile top = p;
  top.rail.position = model::RailPosition::Top;
  auto top_slots = panel::rail(t, top);
  CHECK(top_slots.front().box.top == 8.0f);
  CHECK(panel::overview_card_top(top) == static_cast<float>(88 + 16 + panel::kOverviewHeader + panel::kOverviewGap));
  CHECK(panel::sheets(top).overlay.top >= 88.0f);
}

// ---- messages and the assistant tile ----

TEST_CASE("messages: the clock hides before the bubble grows") {
  using M = MessageLayout;
  CHECK(M::clock_scale(0) == doctest::Approx(1.0f));
  CHECK(M::clock_scale(M::kClockHideMs) == doctest::Approx(0.0f));
  CHECK(M::bubble_fraction(M::kClockHideMs) == doctest::Approx(0.0f));
  CHECK(M::bubble_fraction(299) == doctest::Approx(0.0f));
  CHECK(M::bubble_fraction(M::kBubbleStartMs) == doctest::Approx(M::kBubbleFrom));
  CHECK(M::bubble_fraction(M::kBubbleStartMs + M::kBubbleGrowMs) == doctest::Approx(1.0f));
  CHECK(M::kClockHideMs < M::kBubbleStartMs);
}

TEST_CASE("messages: bubble show times follow the priorities") {
  CHECK(MessageLayout::show_ms("normal", "bubble") == 12000);
  CHECK(MessageLayout::show_ms("important", "bubble") == 30000);
  CHECK_FALSE(MessageLayout::show_ms("critical", "takeover").has_value());
  CHECK_FALSE(MessageLayout::show_ms("info", "badge").has_value());
}

namespace {

// The rig is not copyable, so the controller lives on the heap.
std::unique_ptr<AssistantController> make_controller() {
  auto c = std::make_unique<AssistantController>(
      motion::load_motion(support::read(support::repo("design/motion/assistant-motion.json"))), 1);
  c->rig().blink_enabled = false;
  c->rig().saccade_enabled = false;
  c->rig().wander_enabled = false;
  return c;
}

proto::MessageShow shown(const std::string& id, proto::MessagePriority priority, proto::MessageSurface surface,
                         std::optional<std::int64_t> show_ms = std::nullopt) {
  proto::MessageShow m;
  m.id = id;
  m.text = "The doorbell rang";
  m.priority = priority;
  m.surface = surface;
  m.sender = "api";
  m.show_ms = show_ms;
  m.unread = 1;
  return m;
}

}  // namespace

TEST_CASE("assistant: a bubble plays the message sequence, runs out into a badge, and a tap acknowledges") {
  auto holder = make_controller();
  AssistantController& c = *holder;
  c.tick(0);
  auto takeover = c.show_message(shown("m1", proto::MessagePriority::Normal, proto::MessageSurface::Bubble, 12000), 1000);
  CHECK_FALSE(takeover.has_value());
  REQUIRE(c.shown().has_value());
  CHECK(c.shown()->surface == "bubble");
  CHECK(c.rig().sequence_playing());
  CHECK(c.rig().clock_layout() == "hidden");

  c.tick(1000 + 11999);
  CHECK(c.shown()->surface == "bubble");
  c.tick(1000 + 12000);
  CHECK(c.shown()->surface == "badge");
  CHECK(c.rig().active_preset() == "hat_nachricht");

  // a tap on a message acknowledges it; the caller sends message_ack and clears it
  auto acked = c.on_tap(20000);
  REQUIRE(acked.has_value());
  CHECK(*acked == "m1");
  c.clear_message("m1", 20001);
  CHECK_FALSE(c.shown().has_value());
  CHECK(c.rig().active_preset() == "wach_neutral");
  c.clear_message("m1", 20002);  // clearing what is not there changes nothing
  CHECK(c.rig().active_preset() == "wach_neutral");
}

TEST_CASE("assistant: a takeover is handed to the UI and does not acknowledge by tap") {
  auto holder = make_controller();
  AssistantController& c = *holder;
  c.tick(0);
  auto takeover = c.show_message(shown("c1", proto::MessagePriority::Critical, proto::MessageSurface::Takeover), 500);
  REQUIRE(takeover.has_value());
  CHECK(takeover->id == "c1");
  CHECK(c.rig().active_preset() == "alarm");
  CHECK(c.rig().clock_layout() == "hidden");
  // a tap on the tile does not ack a takeover; the tile reacts instead
  CHECK_FALSE(c.on_tap(600).has_value());
}

TEST_CASE("assistant: a badge picks its eyes, and a coalesced update edits the message in place") {
  auto holder = make_controller();
  AssistantController& c = *holder;
  c.tick(0);
  proto::MessageShow night = shown("n1", proto::MessagePriority::Important, proto::MessageSurface::Badge);
  night.eyes = "doest";
  c.show_message(night, 100);
  CHECK(c.rig().active_preset() == "doest");
  proto::MessageShow plain = shown("n2", proto::MessagePriority::Info, proto::MessageSurface::Badge);
  c.show_message(plain, 200);
  CHECK(c.rig().active_preset() == "hat_nachricht");

  proto::MessageShow update = plain;
  update.coalesced = true;
  update.text = "Two things happened";
  update.unread = 2;
  std::int64_t started = c.shown()->started_at;
  c.show_message(update, 300);
  CHECK(c.shown()->text == "Two things happened");
  CHECK(c.shown()->unread == 2);
  CHECK(c.shown()->started_at == started);  // no new animation
}

TEST_CASE("assistant: cues, taps and the annoyed tile") {
  auto holder = make_controller();
  AssistantController& c = *holder;
  c.tick(0);
  Cue freut;
  freut.preset = "freut_sich";
  c.apply_cue(freut, 100);
  CHECK(c.rig().active_preset() == "freut_sich");
  Cue unknown;
  unknown.preset = "no-such-preset";
  unknown.sequence = "no-such-sequence";
  c.apply_cue(unknown, 200);
  CHECK(c.rig().active_preset() == "freut_sich");
  Cue look;
  look.look_x = 0.2f;
  look.look_y = 0.7f;
  c.apply_cue(look, 300);
  CHECK(c.rig().lock_pair());
  Cue hide;
  hide.clock = motion::ClockOption::Hidden;
  c.apply_cue(hide, 400);
  CHECK(c.rig().clock_layout() == "hidden");

  proto::Assistant wire;
  wire.preset = "lacht";
  wire.clock = proto::ClockMode::Large;
  Cue from_wire = Cue::from_proto(wire);
  CHECK(from_wire.preset == "lacht");
  CHECK(from_wire.clock == motion::ClockOption::Large);

  // five taps in the window: the fifth annoys the tile, then it calms down
  auto tap_holder = make_controller();
  AssistantController& tap = *tap_holder;
  tap.tick(0);
  for (int i = 0; i < 4; ++i) CHECK_FALSE(tap.on_tap(1000 + i * 1000).has_value());
  CHECK_FALSE(tap.on_tap(5000).has_value());
  CHECK(tap.rig().active_preset() == "wuetend");
  tap.tick(5000 + motion::TapConfig::kAnnoyHoldMs);
  CHECK(tap.rig().active_preset() == "wach_neutral");
}

TEST_CASE("assistant: the template clock option") {
  auto holder = make_controller();
  AssistantController& c = *holder;
  c.tick(0);
  c.set_template_clock(std::string("hidden"), 100);
  CHECK(c.rig().clock_layout() == "hidden");
  c.set_template_clock(std::string("nonsense"), 200);  // unknown text means auto
  CHECK(c.rig().clock_layout() == "small");
  c.set_template_clock(std::nullopt, 300);
  CHECK(c.rig().clock_layout() == "small");
}
