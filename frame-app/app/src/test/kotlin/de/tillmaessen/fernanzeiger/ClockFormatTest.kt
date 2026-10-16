package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Test
import java.util.Calendar
import java.util.TimeZone

class ClockFormatTest {
    @Test
    fun octoberFifteenth2026IsIsoWeek42() {
        val zone = TimeZone.getTimeZone("Europe/Berlin")
        val calendar = Calendar.getInstance(zone)
        calendar.set(2026, Calendar.OCTOBER, 15, 11, 7, 0)
        calendar.set(Calendar.MILLISECOND, 0)
        val face = ClockFormat.face(calendar.timeInMillis, zone)
        assertEquals("11:07", face.time)
        assertEquals("Donnerstag, 15. Oktober", face.date)
        assertEquals("KW 42", face.week)
        assertEquals("Do 15. Okt", ClockFormat.compactDate(calendar.timeInMillis, zone))
    }
}
