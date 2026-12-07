// The words and numbers the panel shows: climate and weather labels, the clock face, the fixed UI
// strings. The design is German; the strings are UTF-8. Ported from ClimateText.kt, WeatherText.kt,
// ClockFormat.kt and FrameLabels.kt.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fz/proto.h"
#include "fz/time.h"

namespace fz::text {

// Upper case for German UTF-8 text: a-z, ä ö ü, and ß becomes SS.
std::string upper_de(std::string_view text);
// The first character in upper case (ß stays as it is).
std::string capitalize_first(std::string_view text);

// ---- heating ----

namespace climate {

constexpr int kMinX10 = 150;
constexpr int kMaxX10 = 250;
constexpr int kStepX10 = 5;

// Eco 18, Normal 20.5, Komfort 22.
const std::vector<std::pair<std::string, int>>& presets();
// Auto, Heizen, Aus with the Home Assistant mode they set.
const std::vector<std::pair<std::string, std::string>>& modes();

bool heating(const std::optional<std::string>& action);
std::string mode_label(std::string_view state);
// 206 -> "20,6", 180 -> "18"
std::string degrees(int tenths);
// 210 -> "21,0": the setpoint line always keeps one decimal.
std::string fixed(int tenths);
std::string soll(std::optional<int> tenths);
std::string mode_pill(std::string_view state);
std::string preset_label(std::string_view name, int tenths);
constexpr const char* kIndoor = "Innen";
// 206 and auto -> "20,6° · Auto"
std::string indoor_value(std::optional<int> tenths, const std::optional<std::string>& mode);
// Round to a half degree inside 15..25.
int snap(int tenths);
// Top of the slider is 25 degrees, the bottom is 15.
int from_fraction(float fraction);
float fraction(int tenths);

}  // namespace climate

// ---- weather ----

namespace weather {

std::string label(std::string_view condition);
// A Lucide name: sun, cloud, droplet, zap, triangle-alert.
std::string icon(std::string_view condition);
// The hour in "2026-10-15T15:00:00+02:00", or nullopt.
std::optional<int> hour_of(std::string_view at);
// The date part of an ISO timestamp, or nullopt.
std::optional<std::string> date_of(std::string_view at);
// The condition line. If rain starts later today it says so ("Regen ab 15 Uhr").
std::string line(std::string_view condition, const std::vector<proto::ForecastSlot>& hourly, int now_hour);
bool shows_hourly_strip(int h);
std::string today(std::int64_t now_ms, const time::Zone& zone);
// "15,2° / 8°": the high is the daily temperature, the low is templow or the coolest hour.
std::string hi_lo(const std::vector<proto::ForecastSlot>& daily, const std::vector<proto::ForecastSlot>& hourly,
                  std::string_view today);
// "Do" for a date "2026-10-15", or "".
std::string weekday(std::string_view date);

}  // namespace weather

// ---- clock ----

struct ClockFace {
  std::string time;  // "11:07"
  std::string date;  // "Donnerstag, 15. Oktober"
  std::string week;  // "KW 42"
};
ClockFace clock_face(std::int64_t time_ms, const time::Zone& zone);

// ---- fixed strings ----

namespace labels {

constexpr const char* kAppName = "Fernanzeiger";
constexpr const char* kEmpty = "Kein Template geladen";
constexpr const char* kOn = "An";
constexpr const char* kOff = "Aus";
constexpr const char* kUnavailable = "\xE2\x80\x94";  // —
constexpr const char* kScene = "Szene";
constexpr const char* kCoverOpen = "Offen";
constexpr const char* kCoverClosed = "Zu";
constexpr const char* kCoverOpening = "\xC3\x96" "ffnet";  // Öffnet
constexpr const char* kCoverClosing = "Schlie\xC3\x9F" "t";  // Schließt
constexpr const char* kCoverUp = "Auf";
constexpr const char* kCoverStop = "Stopp";
constexpr const char* kCoverDown = "Zu";
constexpr const char* kBrightness = "Helligkeit";
constexpr const char* kPresets = "Voreinstellungen";
constexpr const char* kOverview = "Alles";
constexpr const char* kDimmerHint = "Dimmbar \xC2\xB7 Tippen auf Wert \xC3\xB6" "ffnet Regler";
constexpr const char* kHidden = "Versteckt";
constexpr const char* kTodo = "TODO";
constexpr const char* kLight = "Licht";
constexpr const char* kSwitch = "Schalter";
constexpr const char* kEntity = "Entit\xC3\xA4t";
constexpr const char* kKind = "Art";
constexpr const char* kState = "Zustand";
constexpr const char* kClass = "Klasse";
constexpr const char* kMode = "Modus";
constexpr const char* kTarget = "Soll";
constexpr const char* kCurrent = "Ist";
constexpr const char* kTapToClose = "Tippen zum Schlie\xC3\x9F" "en";
constexpr const char* kConnecting = "connecting";
constexpr const char* kConnected = "connected";
constexpr const char* kDisconnected = "disconnected";

// One line when `text` fits, otherwise the last words drop to a second line.
std::vector<std::string> wrap_two(const std::string& text, const std::function<bool(const std::string&)>& fits);
std::string entities(int count);
std::string kind_title(std::string_view kind);
std::string overview_caption(int total, int hidden);

}  // namespace labels

}  // namespace fz::text
