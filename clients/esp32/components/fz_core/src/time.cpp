#include "fz/time.h"

#include <cstdio>

namespace fz::time {

namespace {

std::int64_t floor_div(std::int64_t a, std::int64_t b) {
  std::int64_t q = a / b;
  return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

// Last Sunday of a month, as days since the epoch.
std::int64_t last_sunday(int year, int month) {
  int next_year = month == 12 ? year + 1 : year;
  int next_month = month == 12 ? 1 : month + 1;
  std::int64_t last_day = days_from_civil(next_year, next_month, 1) - 1;
  int weekday = static_cast<int>(((last_day % 7) + 11) % 7);  // 1970-01-01 was a Thursday (4)
  return last_day - weekday;
}

int central_europe_offset(std::int64_t utc_ms) {
  std::int64_t days = floor_div(utc_ms, kMsPerDay);
  int year, month, day;
  civil_from_days(days, year, month, day);
  std::int64_t start = last_sunday(year, 3) * kMsPerDay + kMsPerHour;
  std::int64_t end = last_sunday(year, 10) * kMsPerDay + kMsPerHour;
  return (utc_ms >= start && utc_ms < end) ? 120 : 60;
}

}  // namespace

Zone Zone::utc() { return Zone([](std::int64_t) { return 0; }); }
Zone Zone::fixed(int minutes) { return Zone([minutes](std::int64_t) { return minutes; }); }
Zone Zone::central_europe() { return Zone(central_europe_offset); }
Zone Zone::custom(OffsetFn fn) { return Zone(std::move(fn)); }

// Howard Hinnant's civil-date algorithms.
std::int64_t days_from_civil(int y, int m, int d) {
  y -= m <= 2;
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = static_cast<unsigned>((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

void civil_from_days(std::int64_t z, int& year, int& month, int& day) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  year = static_cast<int>(y + (month <= 2));
}

int weekday_of(int year, int month, int day) {
  std::int64_t days = days_from_civil(year, month, day);
  return static_cast<int>(((days % 7) + 11) % 7);
}

namespace {

int iso_week_of(int year, int month, int day) {
  // ISO weekday 1 (Monday) .. 7 (Sunday)
  int weekday = weekday_of(year, month, day);
  int iso_weekday = weekday == 0 ? 7 : weekday;
  std::int64_t days = days_from_civil(year, month, day);
  std::int64_t thursday = days + (4 - iso_weekday);
  int ty, tm, td;
  civil_from_days(thursday, ty, tm, td);
  std::int64_t jan1 = days_from_civil(ty, 1, 1);
  return static_cast<int>((thursday - jan1) / 7 + 1);
}

}  // namespace

Civil civil_from_ms(std::int64_t utc_ms, const Zone& zone) {
  std::int64_t local = utc_ms + static_cast<std::int64_t>(zone.offset_minutes(utc_ms)) * kMsPerMinute;
  std::int64_t days = floor_div(local, kMsPerDay);
  std::int64_t in_day = local - days * kMsPerDay;
  Civil c;
  civil_from_days(days, c.year, c.month, c.day);
  c.hour = static_cast<int>(in_day / kMsPerHour);
  c.minute = static_cast<int>((in_day % kMsPerHour) / kMsPerMinute);
  c.second = static_cast<int>((in_day % kMsPerMinute) / 1000);
  c.millisecond = static_cast<int>(in_day % 1000);
  c.weekday = weekday_of(c.year, c.month, c.day);
  c.iso_week = iso_week_of(c.year, c.month, c.day);
  return c;
}

std::int64_t ms_from_civil(int year, int month, int day, int hour, int minute, int second,
                           int millisecond, const Zone& zone) {
  std::int64_t local = days_from_civil(year, month, day) * kMsPerDay + hour * kMsPerHour +
                       minute * kMsPerMinute + second * 1000LL + millisecond;
  // Two passes settle the offset around a switch.
  std::int64_t guess = local - static_cast<std::int64_t>(zone.offset_minutes(local)) * kMsPerMinute;
  return local - static_cast<std::int64_t>(zone.offset_minutes(guess)) * kMsPerMinute;
}

std::int64_t start_of_day_ms(std::int64_t utc_ms, const Zone& zone) {
  Civil c = civil_from_ms(utc_ms, zone);
  return ms_from_civil(c.year, c.month, c.day, 0, 0, 0, 0, zone);
}

std::int64_t start_of_next_day_ms(std::int64_t utc_ms, const Zone& zone) {
  Civil c = civil_from_ms(utc_ms, zone);
  int y, m, d;
  civil_from_days(days_from_civil(c.year, c.month, c.day) + 1, y, m, d);
  return ms_from_civil(y, m, d, 0, 0, 0, 0, zone);
}

std::string ymd(int year, int month, int day) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", year, month, day);
  return buf;
}

std::string ymd(const Civil& c) { return ymd(c.year, c.month, c.day); }

}  // namespace fz::time
