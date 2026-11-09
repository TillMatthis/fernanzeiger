#include "fz/theme.h"

#include <cstdlib>

extern "C" const char* const fz_tokens_json;

namespace fz::theme {
namespace {

struct Reader {
  std::string error;

  const json::Value* object(const json::Value* parent, const char* key) {
    if (!error.empty()) return nullptr;
    const json::Value* v = parent != nullptr && parent->is_object() ? parent->find(key) : nullptr;
    if (v == nullptr || !v->is_object()) {
      error = std::string("missing object ") + key;
      return nullptr;
    }
    return v;
  }

  Color color(const json::Value* parent, const char* key) {
    if (!error.empty()) return 0;
    const json::Value* v = parent != nullptr ? parent->find(key) : nullptr;
    if (v == nullptr || !v->is_string() || v->as_string().size() != 7 || v->as_string()[0] != '#') {
      error = std::string("bad colour ") + key;
      return 0;
    }
    char* end = nullptr;
    unsigned long value = std::strtoul(v->as_string().c_str() + 1, &end, 16);
    if (end == nullptr || *end != '\0') {
      error = std::string("bad colour ") + key;
      return 0;
    }
    return static_cast<Color>(value);
  }

  float number(const json::Value* parent, const char* key) {
    if (!error.empty()) return 0;
    const json::Value* v = parent != nullptr ? parent->find(key) : nullptr;
    if (v == nullptr || !v->is_number()) {
      error = std::string("missing number ") + key;
      return 0;
    }
    return static_cast<float>(v->as_double());
  }

  int integer(const json::Value* parent, const char* key) {
    if (!error.empty()) return 0;
    const json::Value* v = parent != nullptr ? parent->find(key) : nullptr;
    if (v == nullptr || !v->is_int()) {
      error = std::string("missing integer ") + key;
      return 0;
    }
    return static_cast<int>(v->as_int());
  }

  std::string text(const json::Value* parent, const char* key) {
    if (!error.empty()) return {};
    const json::Value* v = parent != nullptr ? parent->find(key) : nullptr;
    if (v == nullptr || !v->is_string()) {
      error = std::string("missing string ") + key;
      return {};
    }
    return fz::to_std(v->as_string());
  }
};

}  // namespace

Ink Theme::tint(const std::optional<std::string>& name) const {
  if (!name) return off_tile();
  const std::string& n = *name;
  if (n == "cream") return {day.cream, day.ink, day.on_cream};
  if (n == "amber") return {day.accent, day.ink, day.on_accent};
  if (n == "indigo") return {day.indigo, day.text, day.on_indigo};
  if (n == "khaki") return {day.khaki, day.text, day.muted};
  if (n == "lime") return {day.lime, day.ink, day.on_lime};
  if (n == "magenta") return {day.magenta, day.text, day.text};
  return off_tile();
}

Color Theme::calendar_color(const std::string& name, bool night_mode) const {
  if (name == "indigo") return day.indigo;
  if (name == "lime") return calendar_lime;
  if (name == "amber") return day.accent;
  if (name == "cream") return day.cream;
  if (name == "khaki") return day.khaki;
  if (name == "magenta") return day.magenta;
  if (name == "teal") return day.teal;
  if (name == "martina") return night_mode ? martina_night : martina_day;
  return day.khaki;
}

const TypeScale& Theme::type(const std::string&) const {
  // Only `regular` exists (tokens.json, type.scales).
  return regular;
}

ThemeResult parse(const json::Value& tokens) {
  Reader r;
  Theme t;
  const json::Value* color = r.object(&tokens, "color");
  const json::Value* day = r.object(color, "day");
  Palette& p = t.day;
  p.bg = r.color(day, "bg");
  p.rail = r.color(day, "rail");
  p.surface = r.color(day, "surface");
  p.surface2 = r.color(day, "surface2");
  p.text = r.color(day, "text");
  p.muted = r.color(day, "muted");
  p.accent = r.color(day, "accent");
  p.cream = r.color(day, "cream");
  p.ink = r.color(day, "ink");
  p.indigo = r.color(day, "indigo");
  p.khaki = r.color(day, "khaki");
  p.lime = r.color(day, "lime");
  p.magenta = r.color(day, "magenta");
  p.teal = r.color(day, "teal");
  p.critical = r.color(day, "critical");
  p.on_accent = r.color(day, "onAccent");
  p.on_cream = r.color(day, "onCream");
  p.on_lime = r.color(day, "onLime");
  p.on_indigo = r.color(day, "onIndigo");
  const json::Value* night = r.object(color, "night");
  t.night.bg = r.color(night, "bg");
  t.night.text = r.color(night, "text");
  t.night.muted = r.color(night, "muted");
  t.night.accent = r.color(night, "accent");
  t.night.critical = r.color(night, "critical");
  const json::Value* backdrop = r.object(color, "backdrop");
  t.backdrop = r.color(backdrop, "color");
  t.backdrop_alpha = r.integer(backdrop, "alpha");
  const json::Value* calendar = r.object(color, "calendar");
  t.calendar_lime = r.color(calendar, "lime");
  const json::Value* martina = r.object(calendar, "martina");
  t.martina_day = r.color(martina, "day");
  t.martina_night = r.color(martina, "night");

  const json::Value* font = r.object(&tokens, "font");
  const char* faces[] = {"display", "regular", "semi", "bold", "mono"};
  for (int i = 0; i < 5; ++i) t.font_file[i] = r.text(r.object(font, faces[i]), "file");

  const json::Value* type = r.object(&tokens, "type");
  const json::Value* scale = r.object(r.object(type, "scales"), "regular");
  const json::Value* size = r.object(scale, "size");
  const json::Value* tracking = r.object(scale, "tracking");
  TypeScale& s = t.regular;
  s.clock = r.number(size, "clock");
  s.clock_night = r.number(size, "clockNight");
  s.clock_m = r.number(size, "clockM");
  s.clock_l = r.number(size, "clockL");
  s.title = r.number(size, "title");
  s.title_critical = r.number(size, "titleCritical");
  s.value_xl = r.number(size, "valueXl");
  s.value_l = r.number(size, "valueL");
  s.value = r.number(size, "value");
  s.unit = r.number(size, "unit");
  s.unit_xl = r.number(size, "unitXl");
  s.name = r.number(size, "name");
  s.body = r.number(size, "body");
  s.label = r.number(size, "label");
  s.label_compact = r.number(size, "labelCompact");
  s.button = r.number(size, "button");
  s.button_overlay = r.number(size, "buttonOverlay");
  s.button_critical = r.number(size, "buttonCritical");
  s.rail_label = r.number(size, "railLabel");
  s.overview_name = r.number(size, "overviewName");
  s.track_label = r.number(tracking, "label");
  s.track_label_compact = r.number(tracking, "labelCompact");
  s.track_button = r.number(tracking, "button");
  s.track_rail = r.number(tracking, "rail");
  s.track_value = r.number(tracking, "value");
  const json::Value* clock_fit = r.object(type, "clockFit");
  s.clock_display_em = r.number(clock_fit, "displayEm");
  s.clock_semi_em = r.number(clock_fit, "semiEm");

  const json::Value* shape = r.object(&tokens, "shape");
  t.shape.unit = r.integer(shape, "unit");
  t.shape.tile_pad = r.integer(shape, "tilePad");
  t.shape.overlay_pad = r.integer(shape, "overlayPad");
  t.shape.radius = r.integer(shape, "radius");
  t.shape.radius_sm = r.integer(shape, "radiusSm");

  if (!r.error.empty()) return {std::nullopt, r.error};
  return {t, {}};
}

const Theme& builtin() {
  static const Theme theme = [] {
    auto doc = json::parse(fz_tokens_json);
    ThemeResult result = doc.ok ? parse(doc.value) : ThemeResult{};
    // The build embeds tokens.json and the host tests parse it; a broken file never ships.
    return result.theme ? *result.theme : Theme{};
  }();
  return theme;
}

}  // namespace fz::theme
