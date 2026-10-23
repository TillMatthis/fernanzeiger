// Calendar time without a time-zone database: civil dates from epoch milliseconds, the ISO week,
// and the start of a day. A Zone says how far local time is from UTC at a given instant; the
// platform supplies the real one (on the chip, from the C library's TZ), the tests use fixed and
// Central European zones. Ported from the java.util.Calendar uses in ClockFormat.kt,
// CalendarPlan.kt and WeatherText.kt.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace fz::time {

constexpr std::int64_t kMsPerMinute = 60 * 1000;
constexpr std::int64_t kMsPerHour = 60 * kMsPerMinute;
constexpr std::int64_t kMsPerDay = 24 * kMsPerHour;

// How far local time is ahead of UTC at an instant.
class Zone {
 public:
  using OffsetFn = std::function<int(std::int64_t utc_ms)>;  // minutes

  static Zone utc();
  static Zone fixed(int minutes);
  // Central European time with the EU daylight saving rule (last Sunday of March to last Sunday
  // of October, switching at 01:00 UTC). The German zone.
  static Zone central_europe();
  static Zone custom(OffsetFn fn);

  int offset_minutes(std::int64_t utc_ms) const { return fn_(utc_ms); }

 private:
  explicit Zone(OffsetFn fn) : fn_(std::move(fn)) {}
  OffsetFn fn_;
};

struct Civil {
  int year = 1970;
  int month = 1;  // 1..12
  int day = 1;    // 1..31
  int hour = 0;
  int minute = 0;
  int second = 0;
  int millisecond = 0;
  int weekday = 4;   // 0 = Sunday .. 6 = Saturday
  int iso_week = 1;  // ISO 8601: weeks start on Monday, week 1 has the first Thursday
};

Civil civil_from_ms(std::int64_t utc_ms, const Zone& zone);
// The instant at which the zone's clock shows this local time.
std::int64_t ms_from_civil(int year, int month, int day, int hour, int minute, int second, int millisecond,
                           const Zone& zone);
// Local midnight of the day that contains the instant.
std::int64_t start_of_day_ms(std::int64_t utc_ms, const Zone& zone);
// Local midnight of the day after the one that contains the instant (a day can be 23 or 25 hours).
std::int64_t start_of_next_day_ms(std::int64_t utc_ms, const Zone& zone);

// 0 = Sunday .. 6 = Saturday for a calendar date.
int weekday_of(int year, int month, int day);
// "2026-10-15"
std::string ymd(int year, int month, int day);
std::string ymd(const Civil& civil);
// Days since 1970-01-01 for a calendar date, and the inverse.
std::int64_t days_from_civil(int year, int month, int day);
void civil_from_days(std::int64_t days, int& year, int& month, int& day);

}  // namespace fz::time
