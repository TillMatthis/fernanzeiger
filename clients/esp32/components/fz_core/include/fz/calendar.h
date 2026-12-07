// Filter pills, today's list and the week grid of the calendar widget. Ported from CalendarPlan.kt.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "fz/model.h"
#include "fz/proto.h"
#include "fz/time.h"

namespace fz::calendar {

constexpr const char* kAll = "alle";

struct CalChip {
  std::string id, label, color, title;
};

struct DayWindow {
  std::string ymd;
  std::string label;  // "Do 15."
  std::int64_t start_ms = 0;
  std::int64_t end_ms = 0;
  bool today = false;
};

struct PlacedEvent {
  proto::CalendarEvent event;
  int column = 0;
  int columns = 1;
};

// Filter pills: the page's own `options.calendars`, else the template's registry.
std::vector<CalChip> chips(const model::PageSpec& page, const std::vector<model::CalendarSource>& registry);
std::string default_filter(const model::PageSpec& page);
bool resets_on_leave(const model::PageSpec& page);
bool resets_on_idle(const model::PageSpec& page);
std::string title(const model::PageSpec& page, const std::string& selected, const std::vector<CalChip>& chips);
// The calendar ids a widget limits itself to, or nullopt.
std::optional<std::vector<std::string>> widget_ids(const json::Value& options);
bool matches(const std::string& selected, const std::optional<std::string>& calendar_id,
             const std::optional<std::vector<std::string>>& allowed);
std::optional<std::string> id_for(const std::string& entity_id, const std::vector<model::CalendarSource>& registry);

// Monday to Sunday of the week that contains `now_ms`.
std::vector<DayWindow> week(std::int64_t now_ms, const time::Zone& zone);
bool on_day(const proto::CalendarEvent& event, const DayWindow& day);
// The events of a day: timed ones first by start, then the all-day ones.
std::vector<proto::CalendarEvent> today_events(const std::vector<proto::CalendarEvent>& events, const DayWindow& day);
// The next event that has not ended, else the latest one.
std::optional<proto::CalendarEvent> upcoming(const std::vector<proto::CalendarEvent>& events, std::int64_t now_ms);
// Columns for overlapping events.
std::vector<PlacedEvent> place(const std::vector<proto::CalendarEvent>& events);
// The date of an instant in UTC. All-day events are stored as UTC midnight of their date.
std::string utc_date(std::int64_t ms);

// Selected filter per calendar page. Idle and leaving the page can reset it.
class CalendarFilters {
 public:
  std::string current(const model::PageSpec& page) const;
  void select(const std::string& page_id, const std::string& id) { selected_[page_id] = id; }
  void leave(const model::PageSpec* page);
  void idle(const std::vector<model::PageSpec>& pages);

 private:
  std::map<std::string, std::string> selected_;
};

}  // namespace fz::calendar
