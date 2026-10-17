package de.tillmaessen.fernanzeiger

import java.util.Calendar
import java.util.Locale
import java.util.TimeZone

data class ClockFace(
    val time: String,
    val date: String,
    val week: String,
)

/** German date line and ISO week for the home clock. */
object ClockFormat {
    private val weekdays = arrayOf(
        "",
        "Sonntag",
        "Montag",
        "Dienstag",
        "Mittwoch",
        "Donnerstag",
        "Freitag",
        "Samstag",
    )
    private val months = arrayOf(
        "",
        "Januar",
        "Februar",
        "März",
        "April",
        "Mai",
        "Juni",
        "Juli",
        "August",
        "September",
        "Oktober",
        "November",
        "Dezember",
    )

    fun face(timeMs: Long, zone: TimeZone = TimeZone.getDefault()): ClockFace {
        val calendar = Calendar.getInstance(zone, Locale.GERMANY)
        calendar.timeInMillis = timeMs
        calendar.firstDayOfWeek = Calendar.MONDAY
        calendar.minimalDaysInFirstWeek = 4
        val hour = calendar.get(Calendar.HOUR_OF_DAY)
        val minute = calendar.get(Calendar.MINUTE)
        val day = calendar.get(Calendar.DAY_OF_MONTH)
        val date = "${weekdays[calendar.get(Calendar.DAY_OF_WEEK)]}, $day. ${months[calendar.get(Calendar.MONTH) + 1]}"
        val week = "KW ${calendar.get(Calendar.WEEK_OF_YEAR)}"
        return ClockFace("%02d:%02d".format(Locale.US, hour, minute), date, week)
    }

    /** Short habitat date, for example `Fr 16. Okt`. */
    fun compactDate(timeMs: Long, zone: TimeZone = TimeZone.getDefault()): String {
        val calendar = Calendar.getInstance(zone, Locale.GERMANY)
        calendar.timeInMillis = timeMs
        val day = calendar.get(Calendar.DAY_OF_MONTH)
        val weekday = shortWeekdays[calendar.get(Calendar.DAY_OF_WEEK)]
        val month = shortMonths[calendar.get(Calendar.MONTH) + 1]
        return "$weekday $day. $month"
    }

    private val shortWeekdays = arrayOf("", "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa")
    private val shortMonths = arrayOf(
        "",
        "Jan",
        "Feb",
        "Mär",
        "Apr",
        "Mai",
        "Jun",
        "Jul",
        "Aug",
        "Sep",
        "Okt",
        "Nov",
        "Dez",
    )
}
