package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CalendarEvent
import de.tillmaessen.fernanzeiger.proto.ForecastSlot
import de.tillmaessen.fernanzeiger.template.TemplateJson
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.util.Calendar
import java.util.TimeZone

class FeedLogicTest {
    @Test
    fun rainLaterTodayReplacesTheConditionLine() {
        val hourly = listOf(
            ForecastSlot("2026-10-15T12:00:00+02:00", 140, "cloudy", 10),
            ForecastSlot("2026-10-15T15:00:00+02:00", 130, "rainy", 80),
        )
        assertEquals("Regen ab 15 Uhr", WeatherText.line("cloudy", hourly, nowHour = 11))
        assertEquals("Regen", WeatherText.line("rainy", hourly, nowHour = 11))
        assertEquals("Fr", WeatherText.weekday("2026-10-16"))
        assertEquals("sun", WeatherText.icon("clear-night"))
        assertEquals("droplet", WeatherText.icon("pouring"))
        assertEquals("cloud", WeatherText.icon("unknown-condition"))
    }

    @Test
    fun degreesUseACommaAndTheSliderStepsByHalfADegree() {
        assertEquals("20,6", ClimateText.degrees(206))
        assertEquals("18", ClimateText.degrees(180))
        assertEquals(205, ClimateText.snap(203))
        assertEquals(250, ClimateText.snap(999))
        assertEquals(150, ClimateText.fromFraction(0f))
        assertEquals(250, ClimateText.fromFraction(1f))
        assertTrue(ClimateText.heating("heating"))
        assertFalse(ClimateText.heating("idle"))
        assertEquals("Auto", ClimateText.modeLabel("auto"))
        assertEquals("Heizen", ClimateText.modeLabel("heat"))
        assertEquals("Soll 21,0°", ClimateText.soll(210))
        assertEquals("Soll 20,5°", ClimateText.soll(205))
        assertEquals("AUTO", ClimateText.modePill("auto"))
        assertEquals("HEIZEN", ClimateText.modePill("heat"))
        assertEquals("AUS", ClimateText.modePill("off"))
        assertEquals("Eco 18°", ClimateText.presetLabel("Eco", 180))
        assertEquals("Normal 20,5°", ClimateText.presetLabel("Normal", 205))
        assertEquals("Komfort 22°", ClimateText.presetLabel("Komfort", 220))
        assertEquals(150, ClimateText.MIN_X10)
        assertEquals(250, ClimateText.MAX_X10)
        assertEquals(5, ClimateText.STEP_X10)
        assertEquals(150L, SliderThrottle.INTERVAL_MS)
    }

    @Test
    fun aShortWeatherTileShowsHighAndLowWithoutTheHourlyStrip() {
        assertFalse(WeatherText.showsHourlyStrip(1))
        assertTrue(WeatherText.showsHourlyStrip(2))
        val daily = listOf(ForecastSlot("2026-10-16", 152, "cloudy", low = 80))
        assertEquals("15,2° / 8°", WeatherText.hiLo(daily, emptyList(), "2026-10-16"))
        val hours = listOf(
            ForecastSlot("2026-10-15T08:00:00+02:00", 90, "cloudy"),
            ForecastSlot("2026-10-15T15:00:00+02:00", 140, "rainy"),
        )
        assertEquals("14° / 9°", WeatherText.hiLo(emptyList(), hours, "2026-10-15"))
    }

    @Test
    fun sceneNamesWrapToTwoLinesAndCalendarDotsRingOnTheActivePill() {
        assertEquals(listOf("Guten Morgen"), FrameLabels.wrapTwo("Guten Morgen") { true })
        assertEquals(listOf("Guten", "Morgen"), FrameLabels.wrapTwo("Guten Morgen") { false })
        assertEquals(listOf("Essen"), FrameLabels.wrapTwo("Essen") { false })
        assertEquals(0xFF3E3BA8.toInt(), PanelTheme.calendarColor("indigo"))
        assertEquals(0xFFD9E84A.toInt(), PanelTheme.calendarColor("lime"))
        assertEquals(0xFF3F9C95.toInt(), PanelTheme.calendarColor("martina"))
        assertEquals(0xFF2A6B66.toInt(), PanelTheme.nightMartina)
        assertEquals(0xFFB5C23E.toInt(), PanelTheme.lime)
        assertEquals(PanelTheme.khaki, PanelTheme.calendarColor("not-a-token"))
        assertTrue(PanelTheme.calendarDotNeedsRing(active = true, color = "lime"))
        assertFalse(PanelTheme.calendarDotNeedsRing(active = false, color = "schule"))
        assertFalse(PanelTheme.calendarDotNeedsRing(active = true, color = ""))
        assertEquals(2f, PanelTheme.DOT_RING)
    }

    @Test
    fun schoolFilterRenamesThePageAndResetsOnLeaveAndIdle() {
        val template = family()
        val page = template.page("kalender")!!
        val chips = CalendarPlan.chips(page, template.calendars)
        assertEquals(listOf("familie", "schule", "martina"), chips.map { it.id })
        assertEquals("Schulplan", chips.first { it.id == "schule" }.title)
        assertEquals("martina", chips.first { it.id == "martina" }.color)
        assertEquals("Martina", chips.first { it.id == "martina" }.label)
        assertEquals("Martina Arbeit", chips.first { it.id == "martina" }.title)
        assertEquals(listOf("Familie", "Schule", "Martina"), chips.map { it.label })
        assertEquals("Familienkalender", CalendarPlan.title(page, CalendarPlan.ALL, chips))
        assertEquals("Schulplan", CalendarPlan.title(page, "schule", chips))
        assertTrue(CalendarPlan.resetsOnLeave(page))
        assertTrue(CalendarPlan.resetsOnIdle(page))

        val filters = CalendarFilters()
        filters.select(page.id, "schule")
        assertEquals("schule", filters.current(page))
        filters.leave(page)
        assertEquals("alle", filters.current(page))
        filters.select(page.id, "martina")
        filters.idle(template.pages)
        assertEquals("alle", filters.current(page))
    }

    @Test
    fun todayUsesTheWidgetSubsetAndTheWeekPlacesOverlaps() {
        val template = family()
        val home = template.page("home")!!
        val widget = home.widgets.first { it.kind == "calendar" }
        val allowed = CalendarPlan.widgetIds(widget.options)
        assertEquals(listOf("familie", "schule", "martina"), allowed)
        assertTrue(CalendarPlan.matches("alle", "schule", allowed))
        assertFalse(CalendarPlan.matches("familie", "schule", allowed))
        assertFalse(CalendarPlan.matches("alle", "other", allowed))

        val zone = TimeZone.getTimeZone("Europe/Berlin")
        val now = berlin(2026, 10, 15, 11, 7)
        val days = CalendarPlan.week(now, zone)
        assertEquals("2026-10-12", days.first().ymd)
        assertEquals("2026-10-18", days.last().ymd)
        assertTrue(days.first { it.ymd == "2026-10-15" }.today)

        val school = CalendarEvent("calendar.stundenplan", "Schule", berlin(2026, 10, 15, 7, 45), berlin(2026, 10, 15, 13, 15), false)
        val swim = CalendarEvent("calendar.familie", "Schwimmen", berlin(2026, 10, 15, 16, 30), berlin(2026, 10, 15, 17, 30), false)
        val thursday = days.first { it.ymd == "2026-10-15" }
        assertEquals(2, CalendarPlan.todayEvents(listOf(swim, school), thursday).size)
        val placed = CalendarPlan.place(listOf(school, swim))
        assertTrue(placed.all { it.columns == 1 })
        val clash = CalendarEvent("calendar.familie", "Parallel", school.startMs, school.endMs, false)
        val overlap = CalendarPlan.place(listOf(school, clash))
        assertEquals(setOf(0, 1), overlap.map { it.column }.toSet())
        assertTrue(overlap.all { it.columns == 2 })
    }

    @Test
    fun anUnknownCalendarColourFallsBackToKhaki() {
        assertEquals(PanelTheme.khaki, PanelTheme.calendarColor("not-a-token"))
        assertEquals(PanelTheme.teal, PanelTheme.calendarColor("teal"))
    }

    private fun family() = TemplateJson.parse(
        File(System.getProperty("fernanzeiger.templates"), "kueche-flur.json").readText(),
    )

    private fun berlin(year: Int, month: Int, day: Int, hour: Int, minute: Int): Long {
        val calendar = Calendar.getInstance(TimeZone.getTimeZone("Europe/Berlin"))
        calendar.set(year, month - 1, day, hour, minute, 0)
        calendar.set(Calendar.MILLISECOND, 0)
        return calendar.timeInMillis
    }

}
