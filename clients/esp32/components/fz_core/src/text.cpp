#include "fz/text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fz::text {

// ---- strings ----

namespace {

// The first UTF-8 character of `text`, as its byte length.
std::size_t first_char_size(std::string_view text) {
  if (text.empty()) return 0;
  unsigned char c = static_cast<unsigned char>(text[0]);
  std::size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
  return std::min(n, text.size());
}

// Upper case of one character; empty means "keep it".
std::string upper_char(std::string_view ch) {
  if (ch.size() == 1) {
    char c = ch[0];
    if (c >= 'a' && c <= 'z') return std::string(1, static_cast<char>(c - 'a' + 'A'));
    return std::string(ch);
  }
  if (ch == "\xC3\xA4") return "\xC3\x84";  // ä -> Ä
  if (ch == "\xC3\xB6") return "\xC3\x96";  // ö -> Ö
  if (ch == "\xC3\xBC") return "\xC3\x9C";  // ü -> Ü
  return std::string(ch);
}

std::string replace_all(std::string text, char from, char to) {
  std::replace(text.begin(), text.end(), from, to);
  return text;
}

}  // namespace

std::string upper_de(std::string_view text) {
  std::string out;
  for (std::size_t i = 0; i < text.size();) {
    std::size_t n = first_char_size(text.substr(i));
    std::string_view ch = text.substr(i, n);
    if (ch == "\xC3\x9F") {  // ß -> SS
      out += "SS";
    } else {
      out += upper_char(ch);
    }
    i += n;
  }
  return out;
}

std::string capitalize_first(std::string_view text) {
  std::size_t n = first_char_size(text);
  if (n == 0) return {};
  return upper_char(text.substr(0, n)) + std::string(text.substr(n));
}

// ---- climate ----

namespace climate {

const std::vector<std::pair<std::string, int>>& presets() {
  static const std::vector<std::pair<std::string, int>> kPresets = {{"Eco", 180}, {"Normal", 205}, {"Komfort", 220}};
  return kPresets;
}

const std::vector<std::pair<std::string, std::string>>& modes() {
  static const std::vector<std::pair<std::string, std::string>> kModes = {
      {"Auto", "auto"}, {"Heizen", "heat"}, {"Aus", "off"}};
  return kModes;
}

bool heating(const std::optional<std::string>& action) { return action && *action == "heating"; }

std::string mode_label(std::string_view state) {
  if (state == "auto" || state == "heat_cool") return "Auto";
  if (state == "heat") return "Heizen";
  if (state == "off") return "Aus";
  if (state == "cool") return "K\xC3\xBChlen";    // Kühlen
  if (state == "dry") return "Trocknen";
  if (state == "fan_only") return "L\xC3\xBC" "ften";  // Lüften
  return capitalize_first(state);
}

std::string degrees(int tenths) {
  std::string sign = tenths < 0 ? "-" : "";
  int value = std::abs(tenths);
  int whole = value / 10;
  int frac = value % 10;
  return frac == 0 ? sign + std::to_string(whole) : sign + std::to_string(whole) + "," + std::to_string(frac);
}

std::string fixed(int tenths) {
  std::string sign = tenths < 0 ? "-" : "";
  int value = std::abs(tenths);
  return sign + std::to_string(value / 10) + "," + std::to_string(value % 10);
}

std::string soll(std::optional<int> tenths) {
  if (!tenths) return "Soll \xE2\x80\x94";
  return "Soll " + fixed(*tenths) + "\xC2\xB0";
}

std::string mode_pill(std::string_view state) { return upper_de(mode_label(state)); }

std::string preset_label(std::string_view name, int tenths) {
  return std::string(name) + " " + degrees(tenths) + "\xC2\xB0";
}

std::string indoor_value(std::optional<int> tenths, const std::optional<std::string>& mode) {
  std::string current = tenths ? degrees(*tenths) + "\xC2\xB0" : "\xE2\x80\x94";
  std::string word = mode ? mode_label(*mode) : "\xE2\x80\x94";
  return current + " \xC2\xB7 " + word;
}

namespace {
int round_half_up(float v) { return static_cast<int>(std::floor(v + 0.5f)); }
int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
}  // namespace

int snap(int tenths) {
  int clamped = clamp_int(tenths, kMinX10, kMaxX10);
  int steps = round_half_up(static_cast<float>(clamped - kMinX10) / static_cast<float>(kStepX10));
  return clamp_int(kMinX10 + steps * kStepX10, kMinX10, kMaxX10);
}

int from_fraction(float fraction) {
  int span = kMaxX10 - kMinX10;
  float f = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
  return snap(kMinX10 + round_half_up(f * static_cast<float>(span)));
}

float fraction(int tenths) {
  return static_cast<float>(snap(tenths) - kMinX10) / static_cast<float>(kMaxX10 - kMinX10);
}

}  // namespace climate

// ---- weather ----

namespace weather {

namespace {

bool wet(std::string_view c) {
  return c == "rainy" || c == "pouring" || c == "lightning" || c == "lightning-rainy" || c == "hail" ||
         c == "snowy-rainy";
}

std::string deg(const std::optional<int>& tenths) {
  return tenths ? climate::degrees(*tenths) + "\xC2\xB0" : "\xE2\x80\x94";
}

std::optional<int> parse_digits(std::string_view s) {
  if (s.empty()) return std::nullopt;
  int v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return std::nullopt;
    v = v * 10 + (c - '0');
  }
  return v;
}

}  // namespace

std::string label(std::string_view c) {
  if (c == "sunny" || c == "clear") return "Sonnig";
  if (c == "clear-night") return "Klar";
  if (c == "partlycloudy" || c == "partlycloudy-night") return "Teils bew\xC3\xB6lkt";
  if (c == "cloudy") return "Bew\xC3\xB6lkt";
  if (c == "fog") return "Nebel";
  if (c == "rainy") return "Regen";
  if (c == "pouring") return "Starker Regen";
  if (c == "lightning" || c == "lightning-rainy") return "Gewitter";
  if (c == "snowy" || c == "snowy-rainy" || c == "hail") return "Schnee";
  if (c == "windy" || c == "windy-variant") return "Windig";
  if (c == "exceptional") return "Warnung";
  if (c.empty()) return "\xE2\x80\x94";
  return capitalize_first(replace_all(std::string(c), '-', ' '));
}

std::string icon(std::string_view c) {
  if (c == "sunny" || c == "clear" || c == "clear-night") return "sun";
  if (c == "lightning" || c == "lightning-rainy") return "zap";
  if (c == "rainy" || c == "pouring" || c == "snowy" || c == "snowy-rainy" || c == "hail") return "droplet";
  if (c == "exceptional") return "triangle-alert";
  return "cloud";
}

std::optional<int> hour_of(std::string_view at) {
  auto marker = at.find('T');
  if (marker == std::string_view::npos || at.size() < marker + 3) return std::nullopt;
  auto hour = parse_digits(at.substr(marker + 1, 2));
  if (!hour || *hour < 0 || *hour > 23) return std::nullopt;
  return hour;
}

std::optional<std::string> date_of(std::string_view at) {
  if (at.size() < 10 || at[4] != '-' || at[7] != '-') return std::nullopt;
  return std::string(at.substr(0, 10));
}

std::string line(std::string_view condition, const std::vector<proto::ForecastSlot>& hourly, int now_hour) {
  for (const proto::ForecastSlot& slot : hourly) {
    auto hour = hour_of(slot.at);
    if (!hour) continue;
    if (*hour >= now_hour + 1 && *hour <= 23 && wet(slot.condition) && !wet(condition)) {
      return label(slot.condition) + " ab " + std::to_string(*hour) + " Uhr";
    }
  }
  return label(condition);
}

bool shows_hourly_strip(int h) { return h >= 2; }

std::string today(std::int64_t now_ms, const time::Zone& zone) {
  return time::ymd(time::civil_from_ms(now_ms, zone));
}

std::string hi_lo(const std::vector<proto::ForecastSlot>& daily, const std::vector<proto::ForecastSlot>& hourly,
                  std::string_view today_ymd) {
  const proto::ForecastSlot* day = nullptr;
  for (const proto::ForecastSlot& s : daily) {
    if (date_of(s.at) == std::string(today_ymd)) {
      day = &s;
      break;
    }
  }
  if (day == nullptr && !daily.empty()) day = &daily.front();
  std::optional<int> high;
  std::optional<int> low;
  if (day != nullptr) {
    high = day->temperature;
    low = day->low;
  }
  if (!low) {
    std::vector<int> hours;
    for (const proto::ForecastSlot& s : hourly) {
      if (date_of(s.at) == std::string(today_ymd) && s.temperature) hours.push_back(*s.temperature);
    }
    if (!hours.empty()) {
      if (!high) high = *std::max_element(hours.begin(), hours.end());
      low = *std::min_element(hours.begin(), hours.end());
    }
  }
  if (!high && !low) return "\xE2\x80\x94";
  return deg(high) + " / " + deg(low);
}

std::string weekday(std::string_view date) {
  static const char* const kDays[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  auto first = date.find('-');
  auto second = first == std::string_view::npos ? first : date.find('-', first + 1);
  if (first == std::string_view::npos || second == std::string_view::npos) return "";
  auto y = parse_digits(date.substr(0, first));
  auto m = parse_digits(date.substr(first + 1, second - first - 1));
  auto d = parse_digits(date.substr(second + 1));
  if (!y || !m || !d || *m < 1 || *m > 12 || *d < 1 || *d > 31) return "";
  return kDays[time::weekday_of(*y, *m, *d)];
}

}  // namespace weather

// ---- clock ----

ClockFace clock_face(std::int64_t time_ms, const time::Zone& zone) {
  static const char* const kWeekdays[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch",
                                          "Donnerstag", "Freitag", "Samstag"};
  static const char* const kMonths[] = {"Januar", "Februar", "M\xC3\xA4rz", "April", "Mai", "Juni", "Juli",
                                        "August", "September", "Oktober", "November", "Dezember"};
  time::Civil c = time::civil_from_ms(time_ms, zone);
  char hhmm[16];
  std::snprintf(hhmm, sizeof hhmm, "%02d:%02d", c.hour, c.minute);
  ClockFace face;
  face.time = hhmm;
  face.date = std::string(kWeekdays[c.weekday]) + ", " + std::to_string(c.day) + ". " + kMonths[c.month - 1];
  face.week = "KW " + std::to_string(c.iso_week);
  return face;
}

// ---- labels ----

namespace labels {

std::vector<std::string> wrap_two(const std::string& text, const std::function<bool(const std::string&)>& fits) {
  if (text.empty() || fits(text)) return {text};
  std::vector<std::string> words;
  std::size_t i = 0;
  while (i < text.size()) {
    std::size_t j = text.find(' ', i);
    if (j == std::string::npos) j = text.size();
    if (j > i) words.push_back(text.substr(i, j - i));
    i = j + 1;
  }
  if (words.size() <= 1) return {text};
  auto join = [&](std::size_t from, std::size_t to) {
    std::string out;
    for (std::size_t k = from; k < to; ++k) out += (out.empty() ? "" : " ") + words[k];
    return out;
  };
  std::size_t count = words.size() - 1;
  while (count > 1 && !fits(join(0, count))) --count;
  return {join(0, count), join(count, words.size())};
}

std::string entities(int count) { return count == 1 ? "1 entity" : std::to_string(count) + " entities"; }

std::string kind_title(std::string_view kind) {
  if (kind == "weather") return "Wetter";
  if (kind == "calendar") return "Termine";
  if (kind == "scene" || kind == "scene_bar") return kScene;
  if (kind == "cover" || kind == "cover_group") return "Rollo";
  if (kind == "todo") return "Liste";
  if (kind == "climate") return "Klima";
  if (kind == "sensor" || kind == "binary_sensor") return "Sensor";
  if (kind == "clock") return "Uhr";
  if (kind == "light") return "Licht";
  if (kind == "room") return "Raum";
  if (kind == "switch") return "Schalter";
  return std::string(kind);
}

std::string overview_caption(int total, int hidden) {
  std::string pages = total == 1 ? "1 Seite" : std::to_string(total) + " Seiten";
  std::string hidden_part = hidden == 0 ? "" : " \xC2\xB7 " + std::to_string(hidden) + " versteckt";
  return pages + hidden_part + " \xC2\xB7 Tippen zum \xC3\x96" "ffnen";
}

}  // namespace labels

}  // namespace fz::text
