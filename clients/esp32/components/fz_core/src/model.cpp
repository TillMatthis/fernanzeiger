#include "fz/model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

namespace fz::model {

// Generated at configure time from protocol/profiles/*.json (see CMakeLists.txt).
extern "C" const char* const fz_builtin_profiles[];
extern "C" const unsigned fz_builtin_profile_count;

namespace {

// "HH:MM" as minutes after midnight, nothing else (two digits each).
std::optional<int> clock_minutes(const std::string& text) {
  if (text.size() != 5 || text[2] != ':') return std::nullopt;
  for (std::size_t i : {0u, 1u, 3u, 4u}) {
    if (text[i] < '0' || text[i] > '9') return std::nullopt;
  }
  int hours = (text[0] - '0') * 10 + (text[1] - '0'), minutes = (text[3] - '0') * 10 + (text[4] - '0');
  if (hours > 23 || minutes > 59) return std::nullopt;
  return hours * 60 + minutes;
}

using json::Value;

struct Err {
  std::string message;
  bool failed() const { return !message.empty(); }
  void fail(std::string text) {
    if (message.empty()) message = std::move(text);
  }
};

// Strict reader of one JSON object.
class Obj {
 public:
  Obj(const Value& v, Err& err, std::string label) : err_(err) {
    if (!v.is_object()) {
      err_.fail(label + " must be an object");
      return;
    }
    object_ = &v;
  }
  bool ok() const { return !err_.failed() && object_ != nullptr; }

  void fields(std::initializer_list<std::string_view> allowed,
              std::initializer_list<std::string_view> required) {
    if (!ok()) return;
    std::string unknown;
    for (const auto& member : object_->members()) {
      bool known = false;
      for (auto name : allowed) known = known || member.first == name;
      if (!known) unknown += (unknown.empty() ? "" : ",") + member.first;
    }
    if (!unknown.empty()) {
      err_.fail("unknown fields " + unknown);
      return;
    }
    for (auto name : required) {
      if (!object_->has(name)) {
        err_.fail("missing fields " + std::string(name));
        return;
      }
    }
  }
  bool has(std::string_view key) const { return ok() && object_->has(key); }
  const Value* get(std::string_view key) {
    if (!ok()) return nullptr;
    const Value* v = object_->find(key);
    if (v == nullptr) err_.fail("missing fields " + std::string(key));
    return v;
  }
  std::string text(std::string_view key) {
    const Value* v = get(key);
    if (v == nullptr) return {};
    if (!v->is_string() || v->as_string().empty()) {
      err_.fail(std::string(key) + " must be a non-empty string");
      return {};
    }
    return to_std(v->as_string());
  }
  int integer(std::string_view key) {
    const Value* v = get(key);
    if (v == nullptr) return 0;
    double number = 0;
    if (v->is_int()) {
      number = static_cast<double>(v->as_int());
    } else if (v->is_double() && std::isfinite(v->as_double()) && std::floor(v->as_double()) == v->as_double()) {
      number = v->as_double();
    } else {
      err_.fail(std::string(key) + " must be an integer");
      return 0;
    }
    if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max()) {
      err_.fail(std::string(key) + " is out of range");
      return 0;
    }
    return static_cast<int>(number);
  }
  bool boolean(std::string_view key) {
    const Value* v = get(key);
    if (v == nullptr) return false;
    if (!v->is_bool()) {
      err_.fail(std::string(key) + " must be a boolean");
      return false;
    }
    return v->as_bool();
  }
  const Value::Array* array(std::string_view key) {
    const Value* v = get(key);
    if (v == nullptr) return nullptr;
    if (!v->is_array()) {
      err_.fail(std::string(key) + " must be an array");
      return nullptr;
    }
    return &v->items();
  }
  const Value* object(std::string_view key) {
    const Value* v = get(key);
    if (v == nullptr) return nullptr;
    if (!v->is_object()) {
      err_.fail(std::string(key) + " must be an object");
      return nullptr;
    }
    return v;
  }

 private:
  Err& err_;
  const Value* object_ = nullptr;
};

std::string size_text(int w, int h) { return std::to_string(w) + "x" + std::to_string(h); }

}  // namespace

// ---- profile ----

Rect Profile::rail_box() const {
  float w = static_cast<float>(width), h = static_cast<float>(height), size = static_cast<float>(rail.size);
  switch (rail.position) {
    case RailPosition::Left: return {0, 0, size, h};
    case RailPosition::Top: return {0, 0, w, size};
    case RailPosition::Bottom: return {0, h - size, w, h};
    case RailPosition::None: break;
  }
  return {};
}

Rect Profile::content() const {
  Rect r{0, 0, static_cast<float>(width), static_cast<float>(height)};
  float size = static_cast<float>(rail.size);
  if (rail.position == RailPosition::Left) r.left = size;
  if (rail.position == RailPosition::Top) r.top = size;
  if (rail.position == RailPosition::Bottom) r.bottom -= size;
  return r;
}

Rect Profile::rect(int col, int row, int w, int h) const {
  Rect r;
  r.left = static_cast<float>(cell_x(col));
  r.top = static_cast<float>(cell_y(row));
  r.right = r.left + static_cast<float>(span(w));
  r.bottom = r.top + static_cast<float>(span(h));
  return r;
}

std::string Profile::validate() const {
  bool well_formed = !id.empty() && id.front() != '-' && id.back() != '-' &&
                     std::all_of(id.begin(), id.end(), [](char c) {
                       return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
                     });
  if (!well_formed) return "profile id \"" + id + "\" must be lowercase letters, digits, and dashes";
  if (width <= 0 || height <= 0) return "profile " + id + ": the screen size must be positive";
  if (scale < 1) return "profile " + id + ": scale must be at least 1";
  if (grid.cols <= 0 || grid.rows <= 0) return "profile " + id + ": the grid needs a column and a row";
  if (grid.cell <= 0) return "profile " + id + ": the cell size must be positive";
  struct Named {
    const char* name;
    int value;
  };
  for (Named n : {Named{"rail.size", rail.size}, Named{"rail.item", rail.item},
                  Named{"margin.x", margin.x}, Named{"margin.y", margin.y},
                  Named{"grid.cell", grid.cell}, Named{"grid.gutter", grid.gutter}}) {
    if (n.value < 0 || n.value % kUnit != 0) {
      return "profile " + id + ": " + n.name + " is " + std::to_string(n.value) +
             ", not a multiple of " + std::to_string(kUnit);
    }
  }
  if (rail.position == RailPosition::None && (rail.size != 0 || rail.item != 0)) {
    return "profile " + id + ": a profile without a rail has rail size and item 0";
  }
  // The rail counts along the axis it takes space from: a left rail in the width, a top or bottom
  // rail in the height.
  int rail_w = rail.position == RailPosition::Left ? rail.size : 0;
  int rail_h = rail_across() ? rail.size : 0;
  long long total_w = rail_w + 2LL * margin.x + static_cast<long long>(grid.cols) * grid.cell +
                      static_cast<long long>(grid.cols - 1) * grid.gutter;
  if (total_w != width) {
    return "profile " + id + ": " + (rail_w ? "rail + " : "") + "2 * margin.x + " + std::to_string(grid.cols) +
           " cells and gutters is " + std::to_string(total_w) + ", not the width " + std::to_string(width);
  }
  long long total_h = rail_h + 2LL * margin.y + static_cast<long long>(grid.rows) * grid.cell +
                      static_cast<long long>(grid.rows - 1) * grid.gutter;
  if (total_h != height) {
    return "profile " + id + ": " + (rail_h ? "rail + " : "") + "2 * margin.y + " + std::to_string(grid.rows) +
           " cells and gutters is " + std::to_string(total_h) + ", not the height " + std::to_string(height);
  }
  return {};
}

std::vector<std::pair<int, int>> Profile::allowed_sizes() const {
  static const std::pair<int, int> kFixed[] = {{1, 1}, {2, 1}, {2, 2}, {2, 3}, {4, 2}};
  std::vector<std::pair<int, int>> sizes;
  for (auto s : kFixed) {
    if (s.first <= grid.cols && s.second <= grid.rows) sizes.push_back(s);
  }
  for (auto full : {std::pair<int, int>{grid.cols, 1}, {grid.cols, 2}, {grid.cols, grid.rows}}) {
    if (full.second <= grid.rows && std::find(sizes.begin(), sizes.end(), full) == sizes.end()) {
      sizes.push_back(full);
    }
  }
  return sizes;
}

ProfileResult parse_profile(const Value& value) {
  ProfileResult result;
  Err err;
  Obj obj(value, err, "profile");
  obj.fields({"id", "width", "height", "scale", "rail", "margin", "grid", "type_scale"},
             {"id", "width", "height", "scale", "rail", "margin", "grid", "type_scale"});
  Profile p;
  if (obj.ok()) {
    p.id = obj.text("id");
    p.width = obj.integer("width");
    p.height = obj.integer("height");
    p.scale = obj.integer("scale");
    if (const Value* rail = obj.object("rail")) {
      Obj r(*rail, err, "rail");
      r.fields({"position", "size", "item"}, {"position", "size", "item"});
      std::string position = r.text("position");
      if (!err.failed()) {
        if (position == "left") p.rail.position = RailPosition::Left;
        else if (position == "top") p.rail.position = RailPosition::Top;
        else if (position == "bottom") p.rail.position = RailPosition::Bottom;
        else if (position == "none") p.rail.position = RailPosition::None;
        else err.fail("unknown rail position " + position);
      }
      p.rail.size = r.integer("size");
      p.rail.item = r.integer("item");
    }
    if (const Value* margin = obj.object("margin")) {
      Obj m(*margin, err, "margin");
      m.fields({"x", "y"}, {"x", "y"});
      p.margin.x = m.integer("x");
      p.margin.y = m.integer("y");
    }
    if (const Value* grid = obj.object("grid")) {
      Obj g(*grid, err, "grid");
      g.fields({"cols", "rows", "cell", "gutter"}, {"cols", "rows", "cell", "gutter"});
      p.grid.cols = g.integer("cols");
      p.grid.rows = g.integer("rows");
      p.grid.cell = g.integer("cell");
      p.grid.gutter = g.integer("gutter");
    }
    std::string type_scale = obj.text("type_scale");
    if (!err.failed()) {
      if (type_scale == "regular") p.type_scale = TypeScale::Regular;
      else if (type_scale == "compact") p.type_scale = TypeScale::Compact;
      else err.fail("unknown type_scale " + type_scale);
    }
  }
  if (err.failed()) {
    result.error = err.message;
    return result;
  }
  std::string problem = p.validate();
  if (!problem.empty()) {
    result.error = problem;
    return result;
  }
  result.profile = std::move(p);
  return result;
}

const Profiles& Profiles::builtin() {
  static const Profiles profiles = [] {
    Profiles out;
    for (unsigned i = 0; i < fz_builtin_profile_count; ++i) {
      json::ParseResult doc = json::parse(fz_builtin_profiles[i]);
      ProfileResult parsed = doc.ok ? parse_profile(doc.value) : ProfileResult{std::nullopt, doc.error};
      // A built-in profile is part of the build; a bad one is a bug, not input.
      if (parsed.profile) out.list_.push_back(std::move(*parsed.profile));
    }
    return out;
  }();
  return profiles;
}

const Profile* Profiles::find(std::string_view id) const {
  for (const Profile& p : list_) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

const Profile* Profiles::for_exact_screen(int width, int height) const {
  for (const Profile& p : list_) {
    if (p.width == width && p.height == height) return &p;
  }
  return nullptr;
}

const Profile& Profiles::for_screen(int width, int height) const {
  if (const Profile* exact = for_exact_screen(width, height)) return *exact;
  const Profile* fallback = find(kDefaultProfile);
  return fallback != nullptr ? *fallback : list_.front();
}

// ---- widget helpers ----

std::optional<std::string> WidgetSpec::option_text(std::string_view key) const {
  const Value* v = options.find(key);
  if (v == nullptr || !v->is_string()) return std::nullopt;
  return to_std(v->as_string());
}

bool WidgetSpec::option_bool(std::string_view key, bool fallback) const {
  const Value* v = options.find(key);
  if (v == nullptr || !v->is_bool()) return fallback;
  return v->as_bool();
}

std::optional<std::vector<int>> WidgetSpec::option_ints(std::string_view key) const {
  const Value* v = options.find(key);
  if (v == nullptr || !v->is_array()) return std::nullopt;
  std::vector<int> out;
  for (const Value& item : v->items()) {
    if (!item.is_number()) return std::nullopt;
    out.push_back(static_cast<int>(item.as_double()));
  }
  return out;
}

std::optional<int> WidgetSpec::option_int(std::string_view key) const {
  const Value* v = options.find(key);
  if (v == nullptr || !v->is_number()) return std::nullopt;
  return static_cast<int>(v->as_double());
}

std::string WidgetSpec::label() const {
  if (auto text = option_text("label")) return *text;
  if (auto text = option_text("text")) return *text;
  return kind;
}

bool WidgetSpec::placeholder() const {
  if (option_bool("placeholder")) return true;
  for (const std::string& entity_id : entity.ids) {
    if (entity_id.rfind("TODO", 0) == 0) return true;
  }
  return false;
}

bool WidgetSpec::wants_dimmer() const {
  return (kind == "light" || kind == "room") && (option_bool("dimmer") || options.has("presets"));
}

const PageSpec* FrameTemplate::page(std::string_view id) const {
  for (const PageSpec& p : pages) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

const WidgetSpec* FrameTemplate::widget(std::string_view key, const PageSpec** page_out) const {
  auto slash = key.find('/');
  if (slash == std::string_view::npos || slash == 0) return nullptr;
  const PageSpec* p = page(key.substr(0, slash));
  if (p == nullptr) return nullptr;
  std::string_view widget_id = key.substr(slash + 1);
  for (const WidgetSpec& w : p->widgets) {
    if (w.id == widget_id) {
      if (page_out != nullptr) *page_out = p;
      return &w;
    }
  }
  return nullptr;
}

std::string widget_key(std::string_view page_id, std::string_view widget_id) {
  return std::string(page_id) + "/" + std::string(widget_id);
}

// ---- parse ----

namespace {

EntityRef parse_entity(const Value& v, Err& err) {
  EntityRef out;
  if (v.is_null()) return out;
  if (v.is_string()) {
    out.kind = EntityRef::Kind::One;
    out.ids.push_back(to_std(v.as_string()));
    return out;
  }
  if (v.is_array()) {
    out.kind = EntityRef::Kind::Many;
    for (const Value& item : v.items()) {
      if (!item.is_string()) {
        err.fail("entity_id must be a string, an array, or null");
        return out;
      }
      out.ids.push_back(to_std(item.as_string()));
    }
    return out;
  }
  err.fail("entity_id must be a string, an array, or null");
  return out;
}

std::vector<WidgetSpec> parse_widgets(const Value::Array& items, Err& err) {
  std::vector<WidgetSpec> out;
  for (const Value& item : items) {
    if (err.failed()) break;
    Obj w(item, err, "widget");
    w.fields({"id", "kind", "entity_id", "col", "row", "w", "h", "options"},
             {"id", "kind", "entity_id", "col", "row", "w", "h"});
    if (!w.ok()) break;
    WidgetSpec spec;
    spec.id = w.text("id");
    spec.kind = w.text("kind");
    if (const Value* entity = w.get("entity_id")) spec.entity = parse_entity(*entity, err);
    spec.col = w.integer("col");
    spec.row = w.integer("row");
    spec.w = w.integer("w");
    spec.h = w.integer("h");
    if (w.has("options")) {
      if (const Value* options = w.object("options")) spec.options = *options;
    }
    out.push_back(std::move(spec));
  }
  return out;
}

}  // namespace

TemplateResult parse_template(const Value& root) {
  TemplateResult result;
  Err err;
  Obj obj(root, err, "template");
  obj.fields({"version", "frame_id", "profile", "calendars", "pages", "rail", "idle", "night"},
             {"version", "frame_id", "pages", "rail", "idle", "night"});
  FrameTemplate t;
  if (obj.ok()) {
    t.version = obj.integer("version");
    t.frame_id = obj.text("frame_id");
    if (obj.has("profile")) t.profile = obj.text("profile");
    if (obj.has("calendars")) {
      if (const Value::Array* items = obj.array("calendars")) {
        for (const Value& item : *items) {
          if (err.failed()) break;
          Obj c(item, err, "calendar");
          c.fields({"id", "label", "entity_id", "color", "title"}, {"id", "label", "entity_id", "color"});
          if (!c.ok()) break;
          CalendarSource source;
          source.id = c.text("id");
          source.label = c.text("label");
          source.entity_id = c.text("entity_id");
          source.color = c.text("color");
          if (c.has("title")) source.title = c.text("title");
          t.calendars.push_back(std::move(source));
        }
      }
    }
    if (const Value::Array* pages = obj.array("pages")) {
      for (const Value& item : *pages) {
        if (err.failed()) break;
        Obj p(item, err, "page");
        p.fields({"id", "title", "hidden", "type", "widgets", "options"}, {"id", "title", "type", "widgets"});
        if (!p.ok()) break;
        PageSpec page;
        page.id = p.text("id");
        page.title = p.text("title");
        if (p.has("hidden")) page.hidden = p.boolean("hidden");
        std::string type = p.text("type");
        if (!err.failed()) {
          if (type == "grid") page.type = PageType::Grid;
          else if (type == "fullscreen") page.type = PageType::Fullscreen;
          else err.fail("unknown page type " + type);
        }
        if (const Value::Array* widgets = p.array("widgets")) page.widgets = parse_widgets(*widgets, err);
        if (p.has("options")) {
          if (const Value* options = p.object("options")) page.options = *options;
        }
        t.pages.push_back(std::move(page));
      }
    }
    if (const Value::Array* rail = obj.array("rail")) {
      for (const Value& item : *rail) {
        if (err.failed()) break;
        Obj r(item, err, "rail item");
        r.fields({"page", "icon", "label", "position"}, {"page", "icon", "label"});
        if (!r.ok()) break;
        if (const Value* position = item.find("position"); position != nullptr && position->is_null()) {
          err.fail("position must be omitted, not null");
          break;
        }
        RailItem entry;
        entry.page = r.text("page");
        entry.icon = r.text("icon");
        entry.label = r.text("label");
        if (r.has("position")) entry.position = r.text("position");
        t.rail.push_back(std::move(entry));
      }
    }
    if (const Value* idle = obj.object("idle")) {
      Obj i(*idle, err, "idle");
      i.fields({"home_page", "timeout_s", "doze_s", "sleep_s", "sleep_brightness"}, {"home_page"});
      t.idle.home_page = i.text("home_page");
      t.idle.timeout_s = i.has("timeout_s") ? i.integer("timeout_s") : kDefaultIdleS;
      if (i.has("doze_s")) t.idle.doze_s = i.integer("doze_s");
      if (i.has("sleep_s")) t.idle.sleep_s = i.integer("sleep_s");
      if (i.has("sleep_brightness")) t.idle.sleep_brightness = i.integer("sleep_brightness");
    }
    if (const Value* night = obj.object("night")) {
      Obj n(*night, err, "night");
      n.fields({"lux_on", "lux_off", "delay_s", "quiet", "brightness", "wake_brightness"}, {"lux_on", "lux_off", "delay_s"});
      t.night.lux_on = n.integer("lux_on");
      t.night.lux_off = n.integer("lux_off");
      t.night.delay_s = n.integer("delay_s");
      if (n.has("brightness")) t.night.brightness = n.integer("brightness");
      if (n.has("wake_brightness")) t.night.wake_brightness = n.integer("wake_brightness");
      if (const Value* quiet = n.has("quiet") ? n.object("quiet") : nullptr) {
        Obj q(*quiet, err, "quiet");
        q.fields({"from", "to"}, {"from", "to"});
        std::optional<int> from = clock_minutes(q.text("from")), to = clock_minutes(q.text("to"));
        if (!from || !to) err.fail("night quiet from and to must be HH:MM");
        else t.night.quiet = QuietSpec{*from, *to};
      }
    }
  }
  if (err.failed()) {
    result.error = err.message;
    return result;
  }
  result.value = std::move(t);
  return result;
}

TemplateResult parse_template(const Value& root, const Profile& profile) {
  TemplateResult result = parse_template(root);
  if (!result.value) return result;
  std::string problem = result.value->validate(profile);
  if (!problem.empty()) {
    result.value.reset();
    result.error = problem;
  }
  return result;
}

// ---- validate ----

namespace {

bool overlaps(const WidgetSpec& a, const WidgetSpec& b) {
  return a.col < b.col + b.w && b.col < a.col + a.w && a.row < b.row + b.h && b.row < a.row + a.h;
}

std::string validate_widgets(const PageSpec& page, const Profile& profile) {
  auto allowed = profile.allowed_sizes();
  std::set<std::string> ids;
  for (const WidgetSpec& w : page.widgets) {
    if (w.id.empty()) return "widget.id is empty";
    if (w.kind.empty()) return "widget.kind is empty";
    if (!ids.insert(w.id).second) return "duplicate widget id " + w.id + " on page " + page.id;
    if (w.entity.kind == EntityRef::Kind::Many && w.entity.ids.empty()) {
      return "widget " + w.id + " on page " + page.id + " has an empty entity_id list";
    }
    for (const std::string& entity : w.entity.ids) {
      if (entity.empty()) return "widget " + w.id + " on page " + page.id + " has an empty entity_id";
    }
    if (std::find(allowed.begin(), allowed.end(), std::make_pair(w.w, w.h)) == allowed.end()) {
      std::string list;
      for (auto& s : allowed) list += (list.empty() ? "" : ", ") + size_text(s.first, s.second);
      return "widget " + w.id + " on page " + page.id + " has size " + size_text(w.w, w.h) +
             " (allowed on " + profile.id + ": " + list + ")";
    }
    if (w.col < 0 || w.row < 0 || w.col + w.w > profile.grid.cols || w.row + w.h > profile.grid.rows) {
      return "widget " + w.id + " on page " + page.id + " is outside the " +
             size_text(profile.grid.cols, profile.grid.rows) + " grid of " + profile.id;
    }
  }
  for (std::size_t i = 0; i < page.widgets.size(); ++i) {
    for (std::size_t j = i + 1; j < page.widgets.size(); ++j) {
      if (overlaps(page.widgets[i], page.widgets[j])) {
        return "widgets " + page.widgets[i].id + " and " + page.widgets[j].id + " overlap on page " + page.id;
      }
    }
  }
  return {};
}

std::string check_calendars(const PageSpec& page, const WidgetSpec& widget, const std::set<std::string>& registry) {
  const Value* value = widget.options.find("calendars");
  if (value == nullptr) return {};
  std::string prefix = "widget " + widget.id + " on page " + page.id;
  if (!value->is_array()) return prefix + " options.calendars must be an array of ids";
  for (const Value& item : value->items()) {
    if (!item.is_string()) return prefix + " options.calendars must be an array of ids";
    if (!registry.count(to_std(item.as_string()))) {
      return prefix + " references unknown calendar " + to_std(item.as_string());
    }
  }
  return {};
}

std::string validate_rail(const std::vector<RailItem>& rail, const FrameTemplate& t) {
  std::set<std::string> seen;
  int bottoms = 0;
  for (const RailItem& item : rail) {
    if (item.page.empty() || item.icon.empty() || item.label.empty()) return "rail item is incomplete";
    if (!seen.insert(item.page).second) return "duplicate rail entry " + item.page;
    if (item.position) {
      if (*item.position == "bottom") ++bottoms;
      else return "unknown rail position " + *item.position;
    }
    if (item.page == kOverviewPage) {
      if (item.position != std::string("bottom")) return "overview rail item must use position bottom";
      continue;
    }
    if (item.position == std::string("bottom")) return "only the overview rail item can use position bottom";
    const PageSpec* page = t.page(item.page);
    if (page == nullptr) return "rail entry " + item.page + " is not a page";
    if (page->hidden) return "hidden page " + item.page + " is listed on the rail";
  }
  if (bottoms > 1) return "only one rail item can use position bottom";
  return {};
}

}  // namespace

std::string FrameTemplate::validate(const Profile& profile_) const {
  if (version != 1) return "unsupported template version " + std::to_string(version);
  if (frame_id.empty()) return "frame_id is empty";
  if (pages.empty()) return "template has no pages";
  std::set<std::string> page_ids;
  for (const PageSpec& p : pages) {
    if (p.id.empty()) return "page.id is empty";
    if (p.title.empty()) return "page.title is empty";
    if (!page_ids.insert(p.id).second) return "duplicate page id " + p.id;
    std::string problem = validate_widgets(p, profile_);
    if (!problem.empty()) return problem;
  }
  std::set<std::string> calendar_ids;
  for (const CalendarSource& c : calendars) {
    if (c.id.empty() || c.label.empty() || c.entity_id.empty() || c.color.empty()) {
      return "calendar entry is incomplete";
    }
    if (c.title && c.title->empty()) return "calendar " + c.id + " has an empty title";
    if (!calendar_ids.insert(c.id).second) return "duplicate calendar id " + c.id;
  }
  for (const PageSpec& p : pages) {
    for (const WidgetSpec& w : p.widgets) {
      std::string problem = check_calendars(p, w, calendar_ids);
      if (!problem.empty()) return problem;
    }
  }
  if (profile_.rail.position == RailPosition::None && !rail.empty()) {
    return "profile " + profile_.id + " has no rail";
  }
  std::string problem = validate_rail(rail, *this);
  if (!problem.empty()) return problem;
  if (!page_ids.count(idle.home_page)) return "idle home_page " + idle.home_page + " is not a page";
  if (idle.timeout_s < 1) return "idle timeout_s must be at least 1";
  if (night.lux_on >= night.lux_off) return "night lux_on must be below lux_off";
  if (night.quiet && night.quiet->from_min == night.quiet->to_min) return "night quiet from and to must differ";
  if (night.brightness && (*night.brightness < 1 || *night.brightness > 100)) return "night brightness must be 1 to 100";
  if (night.wake_brightness && (*night.wake_brightness < 1 || *night.wake_brightness > 100)) {
    return "night wake_brightness must be 1 to 100";
  }
  if (idle.doze_s && *idle.doze_s < 0) return "idle doze_s must not be negative";
  if (idle.sleep_s && *idle.sleep_s < 0) return "idle sleep_s must not be negative";
  if (idle.sleep_brightness && (*idle.sleep_brightness < 1 || *idle.sleep_brightness > 100)) {
    return "idle sleep_brightness must be 1 to 100";
  }
  if (idle.doze_s && idle.sleep_s && *idle.doze_s > 0 && *idle.sleep_s > 0 && *idle.sleep_s <= *idle.doze_s) {
    return "idle sleep_s must be above doze_s";
  }
  return {};
}

// ---- dump (cache / export; Session does not retain the Config template DOM) ----

namespace {

std::string hhmm(int minutes) {
  int h = ((minutes % (24 * 60)) + 24 * 60) % (24 * 60) / 60;
  int m = ((minutes % (24 * 60)) + 24 * 60) % (24 * 60) % 60;
  char buf[8];
  std::snprintf(buf, sizeof buf, "%02d:%02d", h, m);
  return buf;
}

Value entity_ref_json(const EntityRef& ref) {
  if (ref.kind == EntityRef::Kind::None) return Value::null();
  if (ref.kind == EntityRef::Kind::One) return Value::string(ref.ids.empty() ? "" : ref.ids[0]);
  Value list = Value::array();
  for (const std::string& id : ref.ids) list.push(Value::string(id));
  return list;
}

Value widget_json(const WidgetSpec& w) {
  Value obj = Value::object();
  obj.set("id", Value::string(w.id));
  obj.set("kind", Value::string(w.kind));
  obj.set("entity_id", entity_ref_json(w.entity));
  obj.set("col", Value::integer(w.col));
  obj.set("row", Value::integer(w.row));
  obj.set("w", Value::integer(w.w));
  obj.set("h", Value::integer(w.h));
  if (w.options.is_object() && !w.options.members().empty()) obj.set("options", w.options);
  return obj;
}

}  // namespace

Value template_to_json(const FrameTemplate& t) {
  Value root = Value::object();
  root.set("version", Value::integer(t.version));
  root.set("frame_id", Value::string(t.frame_id));
  if (t.profile) root.set("profile", Value::string(*t.profile));
  if (!t.calendars.empty()) {
    Value list = Value::array();
    for (const CalendarSource& c : t.calendars) {
      Value item = Value::object();
      item.set("id", Value::string(c.id));
      item.set("label", Value::string(c.label));
      item.set("entity_id", Value::string(c.entity_id));
      item.set("color", Value::string(c.color));
      if (c.title) item.set("title", Value::string(*c.title));
      list.push(std::move(item));
    }
    root.set("calendars", std::move(list));
  }
  Value pages = Value::array();
  for (const PageSpec& p : t.pages) {
    Value page = Value::object();
    page.set("id", Value::string(p.id));
    page.set("title", Value::string(p.title));
    if (p.hidden) page.set("hidden", Value::boolean(true));
    page.set("type", Value::string(p.type == PageType::Fullscreen ? "fullscreen" : "grid"));
    Value widgets = Value::array();
    for (const WidgetSpec& w : p.widgets) widgets.push(widget_json(w));
    page.set("widgets", std::move(widgets));
    if (p.options.is_object() && !p.options.members().empty()) page.set("options", p.options);
    pages.push(std::move(page));
  }
  root.set("pages", std::move(pages));
  Value rail = Value::array();
  for (const RailItem& item : t.rail) {
    Value r = Value::object();
    r.set("page", Value::string(item.page));
    r.set("icon", Value::string(item.icon));
    r.set("label", Value::string(item.label));
    if (item.position) r.set("position", Value::string(*item.position));
    rail.push(std::move(r));
  }
  root.set("rail", std::move(rail));
  Value idle = Value::object();
  idle.set("home_page", Value::string(t.idle.home_page));
  if (t.idle.timeout_s != kDefaultIdleS) idle.set("timeout_s", Value::integer(t.idle.timeout_s));
  if (t.idle.doze_s) idle.set("doze_s", Value::integer(*t.idle.doze_s));
  if (t.idle.sleep_s) idle.set("sleep_s", Value::integer(*t.idle.sleep_s));
  if (t.idle.sleep_brightness) idle.set("sleep_brightness", Value::integer(*t.idle.sleep_brightness));
  root.set("idle", std::move(idle));
  Value night = Value::object();
  night.set("lux_on", Value::integer(t.night.lux_on));
  night.set("lux_off", Value::integer(t.night.lux_off));
  night.set("delay_s", Value::integer(t.night.delay_s));
  if (t.night.brightness) night.set("brightness", Value::integer(*t.night.brightness));
  if (t.night.wake_brightness) night.set("wake_brightness", Value::integer(*t.night.wake_brightness));
  if (t.night.quiet) {
    Value quiet = Value::object();
    quiet.set("from", Value::string(hhmm(t.night.quiet->from_min)));
    quiet.set("to", Value::string(hhmm(t.night.quiet->to_min)));
    night.set("quiet", std::move(quiet));
  }
  root.set("night", std::move(night));
  return root;
}

std::string dump_template(const FrameTemplate& t) { return json::dump(template_to_json(t)); }

}  // namespace fz::model
