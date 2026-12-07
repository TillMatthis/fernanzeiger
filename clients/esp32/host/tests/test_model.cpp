#include <filesystem>
#include <set>

#include "doctest.h"
#include "fz/model.h"
#include "fz/rest.h"
#include "fz/proto.h"
#include "support.h"

using namespace fz;
using namespace fz::model;

namespace {

json::Value parse_json(const std::string& text) {
  auto result = json::parse(text);
  REQUIRE_MESSAGE(result.ok, result.error);
  return result.value;
}

std::string profile_error(const std::string& text) {
  ProfileResult result = parse_profile(parse_json(text));
  return result.profile ? std::string() : result.error;
}

// A template with one widget, for the validation cases. `widget` and `extra` are JSON fragments.
std::string template_text(const std::string& widgets, const std::string& rail =
                              R"([{"page":"home","icon":"house","label":"Home"}])",
                          const std::string& idle = R"({"home_page":"home"})") {
  return R"({"version":1,"frame_id":"f","pages":[{"id":"home","title":"Home","type":"grid","widgets":[)" +
         widgets + R"(]}],"rail":)" + rail + R"(,"idle":)" + idle +
         R"(,"night":{"lux_on":3,"lux_off":12,"delay_s":30}})";
}

std::string widget(const std::string& id, int col, int row, int w, int h, const std::string& extra = "") {
  return R"({"id":")" + id + R"(","kind":"light","entity_id":"light.a","col":)" + std::to_string(col) +
         R"(,"row":)" + std::to_string(row) + R"(,"w":)" + std::to_string(w) + R"(,"h":)" +
         std::to_string(h) + extra + "}";
}

std::string template_error(const std::string& text, const Profile& profile) {
  TemplateResult result = parse_template(parse_json(text), profile);
  return result.value ? std::string() : result.error;
}

const Profile& wall_1280() { return *Profiles::builtin().find("wall-1280x800"); }
const Profile& wall_1024() { return *Profiles::builtin().find("wall-1024x600"); }

}  // namespace

TEST_CASE("profiles: the built-in ones are the files in protocol/profiles") {
  const Profiles& profiles = Profiles::builtin();
  std::set<std::string> embedded;
  for (const Profile& p : profiles.all()) {
    embedded.insert(p.id);
    CHECK(p.validate().empty());
  }
  std::set<std::string> on_disk;
  for (const auto& entry : std::filesystem::directory_iterator(support::repo("protocol/profiles"))) {
    on_disk.insert(entry.path().stem().string());
  }
  CHECK(embedded == on_disk);
  REQUIRE(profiles.find("wall-1280x800") != nullptr);
  REQUIRE(profiles.find("wall-1024x600") != nullptr);
  CHECK(profiles.find("nope") == nullptr);
}

TEST_CASE("profiles: the 7 inch panel is 5x3 cells of 168 px") {
  const Profile& p = wall_1024();
  CHECK(p.width == 1024);
  CHECK(p.height == 600);
  CHECK(p.rail.size == 88);
  CHECK(p.grid.cols == 5);
  CHECK(p.grid.rows == 3);
  CHECK(p.pitch() == 184);
  CHECK(p.cell_x(0) == 88 + 16);
  CHECK(p.cell_y(0) == 32);
  CHECK(p.span(1) == 168);
  CHECK(p.span(4) == 4 * 168 + 3 * 16);
  Rect habitat = p.rect(0, 0, 4, 2);
  CHECK(habitat.left == 104.0f);
  CHECK(habitat.width() == 720.0f);
  CHECK(habitat.height() == 352.0f);
  // the last cell ends where the right margin starts
  CHECK(p.rect(4, 2, 1, 1).right == static_cast<float>(p.width - p.margin.x));
  CHECK(p.rect(4, 2, 1, 1).bottom == static_cast<float>(p.height - p.margin.y));
}

TEST_CASE("profiles: the 7 inch panel in portrait is 3x5 cells of 168 above a bottom rail") {
  const Profile& p = *Profiles::builtin().find("wall-600x1024");
  CHECK(p.width == 600);
  CHECK(p.height == 1024);
  CHECK(p.rail.position == RailPosition::Bottom);
  CHECK(p.rail_across());
  CHECK(p.grid.cols == 3);
  CHECK(p.grid.rows == 5);
  // a bottom rail takes nothing off the left
  CHECK(p.cell_x(0) == 32);
  CHECK(p.cell_y(0) == 16);
  CHECK(p.rect(2, 4, 1, 1).right == static_cast<float>(p.width - p.margin.x));
  CHECK(p.rect(2, 4, 1, 1).bottom == static_cast<float>(p.height - p.rail.size - p.margin.y));
  Rect band = p.rail_box();
  CHECK(band.top == 936.0f);
  CHECK(band.bottom == 1024.0f);
  CHECK(band.width() == 600.0f);
  Rect content = p.content();
  CHECK(content.top == 0.0f);
  CHECK(content.bottom == 936.0f);
  auto allowed = p.allowed_sizes();
  std::set<std::pair<int, int>> got(allowed.begin(), allowed.end());
  std::set<std::pair<int, int>> want{{1, 1}, {2, 1}, {2, 2}, {2, 3}, {3, 1}, {3, 2}, {3, 5}};
  CHECK(got == want);
  // the same profile with the rail on top moves the grid down by the rail
  Profile top = p;
  top.rail.position = RailPosition::Top;
  CHECK(top.validate().empty());
  CHECK(top.cell_y(0) == 88 + 16);
  CHECK(top.rail_box().bottom == 88.0f);
  CHECK(top.content().top == 88.0f);
  // a left rail counts in the width, so these sums no longer hold
  Profile left = p;
  left.rail.position = RailPosition::Left;
  CHECK(left.validate().find("rail + 2 * margin.x") != std::string::npos);
  // and a rail across counts in the height
  Profile taller = p;
  taller.rail.size = 96;
  CHECK(taller.validate().find("rail + 2 * margin.y") != std::string::npos);
}

TEST_CASE("profiles: the Android panel is the 6x4 grid it always was") {
  const Profile& p = wall_1280();
  CHECK(p.grid.cols == 6);
  CHECK(p.grid.rows == 4);
  CHECK(p.cell_x(0) == 128);  // PanelGrid.CONTENT_X
  CHECK(p.cell_y(0) == 24);   // PanelGrid.CONTENT_Y
  CHECK(p.pitch() == 192);    // PanelGrid.PITCH
  auto allowed = p.allowed_sizes();
  std::set<std::pair<int, int>> got(allowed.begin(), allowed.end());
  std::set<std::pair<int, int>> want{{1, 1}, {2, 1}, {2, 2}, {2, 3}, {4, 2}, {6, 1}, {6, 2}, {6, 4}};
  CHECK(got == want);
  auto small = wall_1024().allowed_sizes();
  std::set<std::pair<int, int>> got5(small.begin(), small.end());
  std::set<std::pair<int, int>> want5{{1, 1}, {2, 1}, {2, 2}, {2, 3}, {4, 2}, {5, 1}, {5, 2}, {5, 3}};
  CHECK(got5 == want5);
}

TEST_CASE("profiles: screen selection") {
  const Profiles& profiles = Profiles::builtin();
  CHECK(profiles.for_screen(1024, 600).id == "wall-1024x600");
  CHECK(profiles.for_screen(1280, 800).id == "wall-1280x800");
  CHECK(profiles.for_exact_screen(1366, 768) == nullptr);
  CHECK(profiles.for_screen(1366, 768).id == kDefaultProfile);
}

TEST_CASE("profiles: the sums and the lattice are checked") {
  auto make = [](int width, int rail_size, int cell, int margin_x) {
    return R"({"id":"x","width":)" + std::to_string(width) + R"(,"height":600,"scale":1,"rail":{"position":"left","size":)" +
           std::to_string(rail_size) + R"(,"item":72},"margin":{"x":)" + std::to_string(margin_x) +
           R"(,"y":32},"grid":{"cols":5,"rows":3,"cell":)" + std::to_string(cell) +
           R"(,"gutter":16},"type_scale":"regular"})";
  };
  CHECK(profile_error(make(1024, 88, 168, 16)).empty());
  CHECK(profile_error(make(1024, 88, 160, 16)).find("not the width") != std::string::npos);
  CHECK(profile_error(make(1020, 84, 168, 16)).find("not a multiple of 8") != std::string::npos);
  CHECK(profile_error(R"({"id":"x"})").find("missing fields") != std::string::npos);
  CHECK(profile_error(R"({"id":"X","width":1,"height":1,"scale":1,"rail":{"position":"none","size":0,"item":0},"margin":{"x":0,"y":0},"grid":{"cols":1,"rows":1,"cell":8,"gutter":0},"type_scale":"regular"})")
            .find("lowercase") != std::string::npos);
  CHECK(profile_error(R"({"id":"x","width":8,"height":8,"scale":1,"rail":{"position":"none","size":8,"item":0},"margin":{"x":0,"y":0},"grid":{"cols":1,"rows":1,"cell":8,"gutter":0},"type_scale":"regular"})")
            .find("without a rail") != std::string::npos);
  CHECK(profile_error(R"({"id":"x","width":8,"height":8,"scale":1,"rail":{"position":"none","size":0,"item":0},"margin":{"x":0,"y":0},"grid":{"cols":1,"rows":1,"cell":8,"gutter":0},"type_scale":"regular","extra":1})")
            .find("unknown fields") != std::string::npos);
}

TEST_CASE("templates: every file in protocol/templates is valid for the profile it names") {
  int seen = 0;
  for (const auto& entry : std::filesystem::directory_iterator(support::repo("protocol/templates"))) {
    if (entry.path().extension() != ".json") continue;
    CAPTURE(entry.path().filename().string());
    json::Value root = parse_json(support::read(entry.path().string()));
    TemplateResult parsed = parse_template(root);
    REQUIRE_MESSAGE(parsed.value.has_value(), parsed.error);
    std::string profile_id = parsed.value->profile.value_or(kDefaultProfile);
    const Profile* profile = Profiles::builtin().find(profile_id);
    REQUIRE_MESSAGE(profile != nullptr, "unknown profile " << profile_id);
    CHECK_MESSAGE(parsed.value->validate(*profile).empty(), parsed.value->validate(*profile));
    ++seen;
  }
  CHECK(seen >= 3);
}

TEST_CASE("templates: dump_template round-trips without a retained DOM") {
  // Phase F item 3: Session keeps FrameTemplate only; cache rebuilds JSON from it.
  json::Value root = parse_json(support::read(support::repo("protocol/templates/wand-7zoll.json")));
  TemplateResult parsed = parse_template(root, wall_1024());
  REQUIRE_MESSAGE(parsed.value.has_value(), parsed.error);
  std::string wire = dump_template(*parsed.value);
  TemplateResult again = parse_template(parse_json(wire), wall_1024());
  REQUIRE_MESSAGE(again.value.has_value(), again.error);
  CHECK(again.value->frame_id == parsed.value->frame_id);
  CHECK(again.value->pages.size() == parsed.value->pages.size());
  CHECK(again.value->rail.size() == parsed.value->rail.size());
  CHECK(again.value->idle.home_page == parsed.value->idle.home_page);
}

TEST_CASE("templates: the 7 inch wall template") {
  json::Value root = parse_json(support::read(support::repo("protocol/templates/wand-7zoll.json")));
  TemplateResult parsed = parse_template(root, wall_1024());
  REQUIRE_MESSAGE(parsed.value.has_value(), parsed.error);
  const FrameTemplate& t = *parsed.value;
  CHECK(t.frame_id == "wand-7zoll");
  CHECK(t.profile == "wall-1024x600");
  REQUIRE(t.page("home") != nullptr);
  CHECK(t.page("home")->widgets.size() == 4);
  const PageSpec* page = nullptr;
  const WidgetSpec* assistant = t.widget("home/assistent", &page);
  REQUIRE(assistant != nullptr);
  CHECK(page->id == "home");
  CHECK(assistant->kind == "assistant");
  CHECK((assistant->w == 4 && assistant->h == 2));
  CHECK(assistant->entity.kind == EntityRef::Kind::None);
  CHECK(assistant->option_bool("wander"));
  CHECK(assistant->option_text("clock") == "auto");
  const WidgetSpec* light = t.widget("home/licht_gruppe_1");
  REQUIRE(light != nullptr);
  CHECK(light->placeholder());  // TODO.* entity id
  CHECK(light->label() == "Gruppe 1");
  CHECK(light->entity.single() != nullptr);
  const WidgetSpec* scenes = t.widget("home/szenen");
  REQUIRE(scenes != nullptr);
  CHECK(scenes->entity.kind == EntityRef::Kind::Many);
  CHECK(scenes->entity.ids.size() == 5);
  CHECK(t.widget("home/nope") == nullptr);
  CHECK(t.widget("nope/x") == nullptr);
  CHECK(t.widget("home") == nullptr);
  CHECK(widget_key("home", "x") == "home/x");
  // the same file does not fit the Android panel's grid
  CHECK_FALSE(t.validate(wall_1280()).empty());
}

TEST_CASE("templates: the template of the config fixture parses through proto and model") {
  auto config = proto::parse(support::read(support::repo("protocol/fixtures/config.json")));
  REQUIRE(config.ok());
  const auto& body = std::get<proto::Config>(config.envelope->message);
  REQUIRE(body.template_json.has_value());
  TemplateResult parsed = parse_template(*body.template_json, *Profiles::builtin().find(*body.profile));
  REQUIRE_MESSAGE(parsed.value.has_value(), parsed.error);
  CHECK(parsed.value->frame_id == "panel-kitchen");
  const WidgetSpec* dining = parsed.value->widget("home/dining");
  REQUIRE(dining != nullptr);
  CHECK(dining->wants_dimmer());
  CHECK(parsed.value->idle.timeout_s == 60);
  CHECK(parsed.value->night.lux_on == 3);
}

TEST_CASE("templates: geometry") {
  const Profile& p = wall_1024();
  CHECK(template_error(template_text(widget("a", 0, 0, 1, 1)), p).empty());
  CHECK(template_error(template_text(widget("a", 4, 0, 2, 1)), p).find("outside the 5x3 grid") != std::string::npos);
  CHECK(template_error(template_text(widget("a", 0, 0, 3, 3)), p).find("has size 3x3") != std::string::npos);
  CHECK(template_error(template_text(widget("a", 0, 0, 6, 1)), p).find("has size 6x1") != std::string::npos);
  CHECK(template_error(template_text(widget("a", 0, 0, 5, 1)), p).empty());
  CHECK(template_error(template_text(widget("a", 0, 0, 2, 2) + "," + widget("b", 1, 1, 1, 1)), p).find("overlap") != std::string::npos);
  CHECK(template_error(template_text(widget("a", 0, 0, 1, 1) + "," + widget("a", 1, 0, 1, 1)), p).find("duplicate widget id a") != std::string::npos);
  CHECK(template_error(template_text(widget("a", -1, 0, 1, 1)), p).find("outside") != std::string::npos);
  // a 6x4 widget is fine on the Android panel and not on the 7 inch one
  CHECK(template_error(template_text(widget("a", 0, 0, 6, 4)), wall_1280()).empty());
  CHECK_FALSE(template_error(template_text(widget("a", 0, 0, 6, 4)), p).empty());
}

TEST_CASE("templates: identity, rail, idle and calendars") {
  const Profile& p = wall_1024();
  const std::string w = widget("a", 0, 0, 1, 1);
  CHECK(template_error(template_text(w, R"([{"page":"nope","icon":"i","label":"l"}])"), p).find("is not a page") != std::string::npos);
  CHECK(template_error(template_text(w, R"([{"page":"home","icon":"i","label":"l"},{"page":"home","icon":"i","label":"l"}])"), p).find("duplicate rail entry") != std::string::npos);
  CHECK(template_error(template_text(w, R"([{"page":"home","icon":"i","label":"l","position":"bottom"}])"), p).find("only the overview") != std::string::npos);
  CHECK(template_error(template_text(w, R"([{"page":"__overview","icon":"i","label":"l"}])"), p).find("must use position bottom") != std::string::npos);
  CHECK(template_error(template_text(w, R"([{"page":"__overview","icon":"i","label":"l","position":"bottom"}])"), p).empty());
  CHECK(template_error(template_text(w, R"([{"page":"home","icon":"i","label":"l","position":null}])"), p).find("omitted, not null") != std::string::npos);
  CHECK(template_error(template_text(w, R"([])", R"({"home_page":"elsewhere"})"), p).find("is not a page") != std::string::npos);
  CHECK(template_error(template_text(w, R"([])", R"({"home_page":"home","timeout_s":0})"), p).find("at least 1") != std::string::npos);
  CHECK(template_error(template_text(widget("a", 0, 0, 1, 1, R"(,"options":{"calendars":["x"]})")), p).find("unknown calendar x") != std::string::npos);
  CHECK(template_error(template_text(widget("a", 0, 0, 1, 1, R"(,"options":{"calendars":"x"})")), p).find("array of ids") != std::string::npos);
  CHECK(template_error(template_text(w).replace(template_text(w).find("\"lux_on\":3"), 10, "\"lux_on\":30"), p).find("lux_on must be below") != std::string::npos);
  // no rail on a profile without one
  Profile satellite = p;
  satellite.rail = {RailPosition::None, 0, 0};
  CHECK(template_error(template_text(w), satellite).find("has no rail") != std::string::npos);
  CHECK(template_error(template_text(w, "[]"), satellite).empty());
}

TEST_CASE("templates: the rest settings parse, default and are checked") {
  const Profile& p = wall_1024();
  const std::string w = widget("a", 0, 0, 1, 1);
  auto with_night = [&](const std::string& extra) {
    std::string text = template_text(w);
    text.replace(text.find("\"delay_s\":30"), 12, "\"delay_s\":30" + extra);
    return text;
  };
  TemplateResult plain = parse_template(parse_json(template_text(w)), p);
  REQUIRE_MESSAGE(plain.value, plain.error);
  client::RestSettings defaults = client::RestSettings::from_template(*plain.value);
  CHECK(defaults.doze_s == 120);
  CHECK(defaults.sleep_s == 300);
  CHECK(defaults.day_brightness == 30);
  CHECK(defaults.quiet_from_min == 22 * 60);
  CHECK(defaults.quiet_to_min == 7 * 60);
  CHECK(defaults.brightness == 10);
  CHECK(defaults.wake_brightness == 50);
  std::string text = template_text(w, R"([])", R"({"home_page":"home","timeout_s":45,"doze_s":90,"sleep_s":240,"sleep_brightness":25})");
  text.replace(text.find("\"delay_s\":30"), 12,
               R"("delay_s":30,"quiet":{"from":"23:15","to":"06:30"},"brightness":7,"wake_brightness":35)");
  TemplateResult set = parse_template(parse_json(text), p);
  REQUIRE_MESSAGE(set.value, set.error);
  client::RestSettings s = client::RestSettings::from_template(*set.value);
  CHECK(s.doze_s == 90);
  CHECK(s.sleep_s == 240);
  CHECK(s.day_brightness == 25);
  CHECK(s.idle_s == 45);
  CHECK(s.quiet_from_min == 23 * 60 + 15);
  CHECK(s.quiet_to_min == 6 * 60 + 30);
  CHECK(s.brightness == 7);
  CHECK(s.wake_brightness == 35);
  auto bad = [&](const std::string& extra) { return template_error(with_night(extra), p); };
  CHECK(bad(R"(,"quiet":{"from":"25:00","to":"07:00"})").find("HH:MM") != std::string::npos);
  CHECK(bad(R"(,"quiet":{"from":"9:00","to":"07:00"})").find("HH:MM") != std::string::npos);
  CHECK(bad(R"(,"quiet":{"from":"22:00","to":"22:00"})").find("differ") != std::string::npos);
  CHECK(bad(R"(,"quiet":{"from":"22:00"})").find("to") != std::string::npos);
  CHECK(bad(R"(,"brightness":0)").find("brightness") != std::string::npos);
  CHECK(bad(R"(,"wake_brightness":101)").find("wake_brightness") != std::string::npos);
  CHECK(bad(R"(,"sparkle":1)").find("sparkle") != std::string::npos);
  CHECK(bad(R"(,"quiet":{"from":"22:00","to":"07:00"})").empty());
  // the day-sleep settings of `idle`
  auto idle_error = [&](const std::string& idle) { return template_error(template_text(w, R"([])", idle), p); };
  CHECK(idle_error(R"({"home_page":"home","sleep_brightness":0})").find("sleep_brightness") != std::string::npos);
  CHECK(idle_error(R"({"home_page":"home","sleep_brightness":101})").find("sleep_brightness") != std::string::npos);
  CHECK(idle_error(R"({"home_page":"home","sleep_s":-1})").find("sleep_s") != std::string::npos);
  CHECK(idle_error(R"({"home_page":"home","doze_s":90,"sleep_s":90})").find("above doze_s") != std::string::npos);
  CHECK(idle_error(R"({"home_page":"home","doze_s":0,"sleep_s":60})").empty());
  CHECK(idle_error(R"({"home_page":"home","doze_s":60,"sleep_s":0})").empty());
}

TEST_CASE("templates: unknown fields and nulls are rejected, unknown widget kinds are not") {
  CHECK_FALSE(parse_template(parse_json(R"({"version":1,"frame_id":"f","pages":[],"rail":[],"idle":{"home_page":"h"},"night":{"lux_on":1,"lux_off":2,"delay_s":3},"extra":1})")).value);
  TemplateResult odd = parse_template(parse_json(template_text(R"({"id":"a","kind":"hologram","entity_id":null,"col":0,"row":0,"w":1,"h":1})")), wall_1024());
  CHECK_MESSAGE(odd.value.has_value(), odd.error);
  CHECK(odd.value->pages[0].widgets[0].kind == "hologram");
  CHECK_FALSE(parse_template(parse_json(template_text(R"({"id":"a","kind":"light","entity_id":5,"col":0,"row":0,"w":1,"h":1})"))).value);
}
