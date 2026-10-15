package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CalendarEvent
import de.tillmaessen.fernanzeiger.template.CalendarSource
import de.tillmaessen.fernanzeiger.template.JsonTree
import de.tillmaessen.fernanzeiger.template.PageSpec
import java.util.Calendar
import java.util.TimeZone

data class CalChip(
    val id: String,
    val label: String,
    val color: String,
    val title: String,
)

data class DayWindow(
    val ymd: String,
    val label: String,
    val startMs: Long,
    val endMs: Long,
    val today: Boolean,
)

data class PlacedEvent(
    val event: CalendarEvent,
    val column: Int,
    val columns: Int,
)

/** Filter pills, today's list, and the week grid. Pure enough to unit test. */
object CalendarPlan {
    const val ALL = "alle"

    fun chips(page: PageSpec, registry: List<CalendarSource>): List<CalChip> {
        val fromPage = pageOptionCalendars(page)
        if (fromPage.isNotEmpty()) {
            return fromPage
        }
        return registry.map { source ->
            CalChip(source.id, source.label, source.color, source.title?.takeIf { it.isNotEmpty() } ?: source.label)
        }
    }

    fun defaultFilter(page: PageSpec): String {
        val value = (page.options["default_filter"] as? JsonTree.Str)?.value
        return value?.takeIf { it.isNotEmpty() } ?: ALL
    }

    fun resetsOnLeave(page: PageSpec): Boolean = resetContains(page, "leave_page")

    fun resetsOnIdle(page: PageSpec): Boolean = resetContains(page, "idle")

    fun title(page: PageSpec, selected: String, chips: List<CalChip>): String {
        if (selected == ALL) {
            return page.title
        }
        return chips.find { it.id == selected }?.title ?: page.title
    }

    fun widgetIds(options: Map<String, JsonTree>): List<String>? {
        val array = options["calendars"] as? JsonTree.Arr ?: return null
        val ids = array.items.mapNotNull { (it as? JsonTree.Str)?.value }
        return ids.ifEmpty { null }
    }

    fun matches(selected: String, calendarId: String?, allowed: List<String>?): Boolean {
        if (allowed != null && (calendarId == null || calendarId !in allowed)) {
            return false
        }
        if (selected != ALL && calendarId != selected) {
            return false
        }
        return calendarId != null || allowed == null && selected == ALL
    }

    fun idFor(entityId: String, registry: List<CalendarSource>): String? {
        return registry.find { it.entityId == entityId }?.id
    }

    fun week(nowMs: Long, zone: TimeZone = TimeZone.getDefault()): List<DayWindow> {
        val calendar = Calendar.getInstance(zone)
        calendar.timeInMillis = nowMs
        calendar.firstDayOfWeek = Calendar.MONDAY
        val today = ymd(calendar)
        val delta = (calendar.get(Calendar.DAY_OF_WEEK) + 5) % 7
        calendar.add(Calendar.DAY_OF_MONTH, -delta)
        return List(7) {
            val label = "${DAYS[calendar.get(Calendar.DAY_OF_WEEK)]} ${calendar.get(Calendar.DAY_OF_MONTH)}."
            val date = ymd(calendar)
            val start = startOfDay(calendar)
            calendar.add(Calendar.DAY_OF_MONTH, 1)
            val end = startOfDay(calendar)
            DayWindow(date, label, start, end, date == today)
        }
    }

    fun onDay(event: CalendarEvent, day: DayWindow): Boolean {
        if (event.allDay) {
            val start = utcDate(event.startMs)
            val end = utcDate(event.endMs)
            return start <= day.ymd && day.ymd < end
        }
        return event.startMs < day.endMs && event.endMs > day.startMs
    }

    fun todayEvents(events: List<CalendarEvent>, day: DayWindow): List<CalendarEvent> {
        return events.filter { onDay(it, day) }.sortedWith(compareBy({ it.allDay }, { it.startMs }))
    }

    fun upcoming(events: List<CalendarEvent>, nowMs: Long): CalendarEvent? {
        return events.filter { it.endMs > nowMs }.minByOrNull { it.startMs }
            ?: events.maxByOrNull { it.startMs }
    }

    fun place(events: List<CalendarEvent>): List<PlacedEvent> {
        val sorted = events.sortedWith(compareBy({ it.startMs }, { it.endMs }))
        val ends = ArrayList<Long>()
        val assigned = sorted.map { event ->
            val free = ends.indexOfFirst { it <= event.startMs }
            val column = if (free >= 0) {
                ends[free] = event.endMs
                free
            } else {
                ends.add(event.endMs)
                ends.lastIndex
            }
            event to column
        }
        return assigned.map { (event, column) ->
            val overlap = assigned.count { (other, _) ->
                other.startMs < event.endMs && event.startMs < other.endMs
            }
            PlacedEvent(event, column, maxOf(column + 1, overlap))
        }
    }

    fun utcDate(ms: Long): String {
        val calendar = Calendar.getInstance(TimeZone.getTimeZone("UTC"))
        calendar.timeInMillis = ms
        return ymd(calendar)
    }

    private fun pageOptionCalendars(page: PageSpec): List<CalChip> {
        val array = page.options["calendars"] as? JsonTree.Arr ?: return emptyList()
        return array.items.mapNotNull { item ->
            val fields = (item as? JsonTree.Obj)?.fields ?: return@mapNotNull null
            val id = (fields["id"] as? JsonTree.Str)?.value ?: return@mapNotNull null
            val label = (fields["label"] as? JsonTree.Str)?.value ?: id
            val color = (fields["color"] as? JsonTree.Str)?.value ?: "khaki"
            val title = (fields["title"] as? JsonTree.Str)?.value?.takeIf { it.isNotEmpty() } ?: label
            CalChip(id, label, color, title)
        }
    }

    private fun resetContains(page: PageSpec, token: String): Boolean {
        val array = page.options["filter_reset"] as? JsonTree.Arr ?: return false
        return array.items.any { (it as? JsonTree.Str)?.value == token }
    }

    private fun ymd(calendar: Calendar): String {
        return "%04d-%02d-%02d".format(
            calendar.get(Calendar.YEAR),
            calendar.get(Calendar.MONTH) + 1,
            calendar.get(Calendar.DAY_OF_MONTH),
        )
    }

    private fun startOfDay(calendar: Calendar): Long {
        val copy = calendar.clone() as Calendar
        copy.set(Calendar.HOUR_OF_DAY, 0)
        copy.set(Calendar.MINUTE, 0)
        copy.set(Calendar.SECOND, 0)
        copy.set(Calendar.MILLISECOND, 0)
        return copy.timeInMillis
    }

    private val DAYS = arrayOf("", "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa")
}

/** Selected filter per calendar page. Idle and leaving the page can reset it. */
class CalendarFilters {
    private val selected = HashMap<String, String>()

    fun current(page: PageSpec): String {
        return selected[page.id] ?: CalendarPlan.defaultFilter(page)
    }

    fun select(pageId: String, id: String) {
        selected[pageId] = id
    }

    fun leave(page: PageSpec?) {
        if (page != null && CalendarPlan.resetsOnLeave(page)) {
            selected.remove(page.id)
        }
    }

    fun idle(pages: List<PageSpec>) {
        for (page in pages) {
            if (CalendarPlan.resetsOnIdle(page)) {
                selected.remove(page.id)
            }
        }
    }
}
