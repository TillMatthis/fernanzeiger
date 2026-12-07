// The layout side of the client: screen profiles (geometry on an 8 px lattice) and the frame
// template (pages, widgets on a grid, the rail, idle and night). The profile files in
// `protocol/profiles/` are embedded at build time, so the client has no file to find. Ported from
// the hub's profile.rs and template.rs and the Android Template.kt; `protocol/templates/` is the
// shared proof.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fz/json.h"

namespace fz::model {

// Every length in a profile is a whole number of these.
constexpr int kUnit = 8;
// The profile every frame had before profiles existed.
constexpr const char* kDefaultProfile = "wall-1280x800";
constexpr const char* kOverviewPage = "__overview";
constexpr int kDefaultIdleS = 60;

// Where the rail sits. A left rail takes its size off the width, a top or bottom rail off the height.
enum class RailPosition { Left, Top, Bottom, None };
enum class TypeScale { Regular, Compact };

struct Rail {
  RailPosition position = RailPosition::Left;
  int size = 0;
  int item = 0;
};
struct Margin {
  int x = 0, y = 0;
};
struct Grid {
  int cols = 0, rows = 0, cell = 0, gutter = 0;
};

struct Rect {
  float left = 0, top = 0, right = 0, bottom = 0;
  float width() const { return right - left; }
  float height() const { return bottom - top; }
};

struct Profile {
  std::string id;
  int width = 0, height = 0, scale = 1;
  Rail rail;
  Margin margin;
  Grid grid;
  TypeScale type_scale = TypeScale::Regular;

  // Distance between the origins of two neighbouring cells.
  int pitch() const { return grid.cell + grid.gutter; }
  // True for a rail along the top or bottom edge.
  bool rail_across() const { return rail.position == RailPosition::Top || rail.position == RailPosition::Bottom; }
  // The rail's box, empty without a rail.
  Rect rail_box() const;
  // The screen without the rail: the margins and the grid sit in it.
  Rect content() const;
  // Origin of a cell, in logical px.
  int cell_x(int col) const { return (rail.position == RailPosition::Left ? rail.size : 0) + margin.x + col * pitch(); }
  int cell_y(int row) const { return (rail.position == RailPosition::Top ? rail.size : 0) + margin.y + row * pitch(); }
  // Length of a span of n cells.
  int span(int n) const { return n * grid.cell + (n > 1 ? (n - 1) * grid.gutter : 0); }
  Rect rect(int col, int row, int w, int h) const;

  // The sums and the lattice. Empty when the profile is sound, else the reason.
  std::string validate() const;
  // Spans a widget may have: the small fixed spans that fit, and the full-width bars.
  std::vector<std::pair<int, int>> allowed_sizes() const;
};

struct ProfileResult {
  std::optional<Profile> profile;
  std::string error;
};
ProfileResult parse_profile(const json::Value& value);

// The profiles in protocol/profiles/.
class Profiles {
 public:
  static const Profiles& builtin();
  const Profile* find(std::string_view id) const;
  // The profile for exactly this screen size, or nullptr.
  const Profile* for_exact_screen(int width, int height) const;
  // That profile, else the default one.
  const Profile& for_screen(int width, int height) const;
  const std::vector<Profile>& all() const { return list_; }

 private:
  std::vector<Profile> list_;
};

// ---- template ----

struct EntityRef {
  enum class Kind { None, One, Many } kind = Kind::None;
  std::vector<std::string> ids;  // one for One

  std::vector<std::string> all() const { return ids; }
  const std::string* single() const { return kind == Kind::One ? &ids[0] : nullptr; }
};

enum class PageType { Grid, Fullscreen };

struct CalendarSource {
  std::string id, label, entity_id, color;
  std::optional<std::string> title;
};

struct WidgetSpec {
  std::string id, kind;
  EntityRef entity;
  int col = 0, row = 0, w = 1, h = 1;
  json::Value options = json::Value::object();

  std::optional<std::string> option_text(std::string_view key) const;
  bool option_bool(std::string_view key, bool fallback = false) const;
  std::optional<std::vector<int>> option_ints(std::string_view key) const;
  // A whole number option, or nullopt when it is missing or not a number.
  std::optional<int> option_int(std::string_view key) const;
  // `label`, else `text`, else the kind.
  std::string label() const;
  // `options.placeholder`, or an entity id that starts with TODO.
  bool placeholder() const;
  // A light the template marks as dimmable before the hub reports brightness.
  bool wants_dimmer() const;
};

struct PageSpec {
  std::string id, title;
  bool hidden = false;
  PageType type = PageType::Grid;
  std::vector<WidgetSpec> widgets;
  json::Value options = json::Value::object();
};

struct RailItem {
  std::string page, icon, label;
  std::optional<std::string> position;
};

struct IdleSpec {
  std::string home_page;
  int timeout_s = kDefaultIdleS;
  // Seconds without a touch, cue or message after which the assistant idles (doest, the clock big
  // again), by day; 0 never. Omitted: 120.
  std::optional<int> doze_s;
  // The same, after which the assistant falls asleep by day and the backlight dims; 0 never. Omitted: 300.
  std::optional<int> sleep_s;
  std::optional<int> sleep_brightness;  // percent while it sleeps by day, omitted: 30
};
// Quiet hours in minutes after local midnight; from may be after to (across midnight).
struct QuietSpec {
  int from_min = 0, to_min = 0;
};
struct NightSpec {
  int lux_on = 0, lux_off = 0, delay_s = 0;
  std::optional<QuietSpec> quiet;     // omitted: 22:00 to 07:00
  std::optional<int> brightness;      // percent while the panel sleeps, omitted: 10
  std::optional<int> wake_brightness; // percent while touched awake at night, omitted: 50
};

struct FrameTemplate {
  int version = 1;
  std::string frame_id;
  // The profile the geometry was written for (a template file may name it; the wire never does).
  std::optional<std::string> profile;
  std::vector<CalendarSource> calendars;
  std::vector<PageSpec> pages;
  std::vector<RailItem> rail;
  IdleSpec idle;
  NightSpec night;

  const PageSpec* page(std::string_view id) const;
  // "page/widget", or nullptr.
  const WidgetSpec* widget(std::string_view key, const PageSpec** page_out = nullptr) const;

  // Identity, references and geometry on `profile`. Empty when sound, else the reason.
  // Unknown widget kinds are allowed.
  std::string validate(const Profile& profile) const;
};

struct TemplateResult {
  std::optional<FrameTemplate> value;
  std::string error;
};
// Read the object. Strict: unknown fields and null are rejected. The geometry is not checked;
// call FrameTemplate::validate with the frame's profile.
TemplateResult parse_template(const json::Value& root);
// The same, then validate against `profile`.
TemplateResult parse_template(const json::Value& root, const Profile& profile);

// Compact JSON for NVS / Session::export_cache. Session keeps FrameTemplate only — not a second DOM.
json::Value template_to_json(const FrameTemplate& t);
std::string dump_template(const FrameTemplate& t);

std::string widget_key(std::string_view page_id, std::string_view widget_id);

}  // namespace fz::model
