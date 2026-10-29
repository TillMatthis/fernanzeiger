#include "fz/calendar.h"

#include <algorithm>

namespace fz::calendar {

namespace {

const json::Value* option(const model::PageSpec& page, const char* key) { return page.options.find(key); }

bool reset_contains(const model::PageSpec& page, const char* token) {
  const json::Value* array = option(page, "filter_reset");
  if (array == nullptr || !array->is_array()) return false;
  for (const json::Value& item : array->items()) {
    if (item.is_string() && item.as_string() == token) return true;
  }
  return false;
}

std::optional<std::string> text_member(const json::Value& object, const char* key) {
  const json::Value* v = object.find(key);
  if (v == nullptr || !v->is_string()) return std::nullopt;
  return fz::to_std(v->as_string());
}

}  // namespace

std::vector<CalChip> chips(const model::PageSpec& page, const std::vector<model::CalendarSource>& registry) {
  std::vector<CalChip> from_page;
  const json::Value* array = option(page, "calendars");
  if (array != nullptr && array->is_array()) {
    for (const json::Value& item : array->items()) {
      if (!item.is_object()) continue;
      auto id = text_member(item, "id");
      if (!id) continue;
      CalChip chip;
      chip.id = *id;
      chip.label = text_member(item, "label").value_or(*id);
      chip.color = text_member(item, "color").value_or("khaki");
      auto title = text_member(item, "title");
      chip.title = (title && !title->empty()) ? *title : chip.label;
      from_page.push_back(std::move(chip));
    }
  }
  if (!from_page.empty()) return from_page;
  std::vector<CalChip> out;
  for (const model::CalendarSource& source : registry) {
    out.push_back({source.id, source.label, source.color,
                   (source.title && !source.title->empty()) ? *source.title : source.label});
  }
  return out;
}

std::string default_filter(const model::PageSpec& page) {
  const json::Value* value = option(page, "default_filter");
  if (value != nullptr && value->is_string() && !value->as_string().empty()) return fz::to_std(value->as_string());
  return kAll;
}

bool resets_on_leave(const model::PageSpec& page) { return reset_contains(page, "leave_page"); }
bool resets_on_idle(const model::PageSpec& page) { return reset_contains(page, "idle"); }

std::string title(const model::PageSpec& page, const std::string& selected, const std::vector<CalChip>& chips_) {
  if (selected == kAll) return page.title;
  for (const CalChip& chip : chips_) {
    if (chip.id == selected) return chip.title;
  }
  return page.title;
}

std::optional<std::vector<std::string>> widget_ids(const json::Value& options) {
  const json::Value* array = options.find("calendars");
  if (array == nullptr || !array->is_array()) return std::nullopt;
  std::vector<std::string> ids;
  for (const json::Value& item : array->items()) {
    if (item.is_string()) ids.push_back(fz::to_std(item.as_string()));
  }
  if (ids.empty()) return std::nullopt;
  return ids;
}

bool matches(const std::string& selected, const std::optional<std::string>& calendar_id,
             const std::optional<std::vector<std::string>>& allowed) {
  if (allowed && (!calendar_id || std::find(allowed->begin(), allowed->end(), *calendar_id) == allowed->end())) {
    return false;
  }
  if (selected != kAll && calendar_id != selected) return false;
  return calendar_id.has_value() || (!allowed && selected == kAll);
}

std::optional<std::string> id_for(const std::string& entity_id, const std::vector<model::CalendarSource>& registry) {
  for (const model::CalendarSource& source : registry) {
    if (source.entity_id == entity_id) return source.id;
  }
  return std::nullopt;
}

std::vector<DayWindow> week(std::int64_t now_ms, const time::Zone& zone) {
  static const char* const kDays[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  time::Civil today = time::civil_from_ms(now_ms, zone);
  std::string today_ymd = time::ymd(today);
  int delta = (today.weekday + 6) % 7;  // days since Monday
  std::int64_t monday = time::days_from_civil(today.year, today.month, today.day) - delta;
  std::vector<DayWindow> out;
  for (int i = 0; i < 7; ++i) {
    int y, m, d;
    time::civil_from_days(monday + i, y, m, d);
    int ny, nm, nd;
    time::civil_from_days(monday + i + 1, ny, nm, nd);
    DayWindow day;
    day.label = std::string(kDays[time::weekday_of(y, m, d)]) + " " + std::to_string(d) + ".";
    day.ymd = time::ymd(y, m, d);
    day.start_ms = time::ms_from_civil(y, m, d, 0, 0, 0, 0, zone);
    day.end_ms = time::ms_from_civil(ny, nm, nd, 0, 0, 0, 0, zone);
    day.today = day.ymd == today_ymd;
    out.push_back(std::move(day));
  }
  return out;
}

std::string utc_date(std::int64_t ms) { return time::ymd(time::civil_from_ms(ms, time::Zone::utc())); }

bool on_day(const proto::CalendarEvent& event, const DayWindow& day) {
  if (event.all_day) {
    std::string start = utc_date(event.start_ms);
    std::string end = utc_date(event.end_ms);
    return start <= day.ymd && day.ymd < end;
  }
  return event.start_ms < day.end_ms && event.end_ms > day.start_ms;
}

std::vector<proto::CalendarEvent> today_events(const std::vector<proto::CalendarEvent>& events, const DayWindow& day) {
  std::vector<proto::CalendarEvent> out;
  for (const proto::CalendarEvent& e : events) {
    if (on_day(e, day)) out.push_back(e);
  }
  std::stable_sort(out.begin(), out.end(), [](const proto::CalendarEvent& a, const proto::CalendarEvent& b) {
    if (a.all_day != b.all_day) return !a.all_day && b.all_day;
    return a.start_ms < b.start_ms;
  });
  return out;
}

std::optional<proto::CalendarEvent> upcoming(const std::vector<proto::CalendarEvent>& events, std::int64_t now_ms) {
  const proto::CalendarEvent* best = nullptr;
  for (const proto::CalendarEvent& e : events) {
    if (e.end_ms > now_ms && (best == nullptr || e.start_ms < best->start_ms)) best = &e;
  }
  if (best != nullptr) return *best;
  for (const proto::CalendarEvent& e : events) {
    if (best == nullptr || e.start_ms > best->start_ms) best = &e;
  }
  if (best == nullptr) return std::nullopt;
  return *best;
}

std::vector<PlacedEvent> place(const std::vector<proto::CalendarEvent>& events) {
  std::vector<proto::CalendarEvent> sorted = events;
  std::stable_sort(sorted.begin(), sorted.end(), [](const proto::CalendarEvent& a, const proto::CalendarEvent& b) {
    if (a.start_ms != b.start_ms) return a.start_ms < b.start_ms;
    return a.end_ms < b.end_ms;
  });
  std::vector<std::int64_t> ends;
  std::vector<int> columns;
  for (const proto::CalendarEvent& event : sorted) {
    int free_column = -1;
    for (std::size_t i = 0; i < ends.size(); ++i) {
      if (ends[i] <= event.start_ms) {
        free_column = static_cast<int>(i);
        break;
      }
    }
    if (free_column >= 0) {
      ends[static_cast<std::size_t>(free_column)] = event.end_ms;
      columns.push_back(free_column);
    } else {
      ends.push_back(event.end_ms);
      columns.push_back(static_cast<int>(ends.size()) - 1);
    }
  }
  std::vector<PlacedEvent> out;
  for (std::size_t i = 0; i < sorted.size(); ++i) {
    int overlap = 0;
    for (const proto::CalendarEvent& other : sorted) {
      if (other.start_ms < sorted[i].end_ms && sorted[i].start_ms < other.end_ms) ++overlap;
    }
    out.push_back({sorted[i], columns[i], std::max(columns[i] + 1, overlap)});
  }
  return out;
}

std::string CalendarFilters::current(const model::PageSpec& page) const {
  auto it = selected_.find(page.id);
  return it != selected_.end() ? it->second : default_filter(page);
}

void CalendarFilters::leave(const model::PageSpec* page) {
  if (page != nullptr && resets_on_leave(*page)) selected_.erase(page->id);
}

void CalendarFilters::idle(const std::vector<model::PageSpec>& pages) {
  for (const model::PageSpec& page : pages) {
    if (resets_on_idle(page)) selected_.erase(page.id);
  }
}

}  // namespace fz::calendar
