package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.ForecastSlot
import java.util.Calendar
import java.util.TimeZone

/** German labels and Lucide names for Home Assistant weather conditions. */
object WeatherText {
    fun label(condition: String): String {
        return when (condition) {
            "sunny", "clear" -> "Sonnig"
            "clear-night" -> "Klar"
            "partlycloudy", "partlycloudy-night" -> "Teils bewölkt"
            "cloudy" -> "Bewölkt"
            "fog" -> "Nebel"
            "rainy" -> "Regen"
            "pouring" -> "Starker Regen"
            "lightning", "lightning-rainy" -> "Gewitter"
            "snowy", "snowy-rainy", "hail" -> "Schnee"
            "windy", "windy-variant" -> "Windig"
            "exceptional" -> "Warnung"
            "" -> "—"
            else -> condition.replace('-', ' ').replaceFirstChar { it.uppercase() }
        }
    }

    /** Icon name from the handoff set: sun, cloud, droplet, zap, triangle-alert. */
    fun icon(condition: String): String {
        return when (condition) {
            "sunny", "clear", "clear-night" -> "sun"
            "lightning", "lightning-rainy" -> "zap"
            "rainy", "pouring", "snowy", "snowy-rainy", "hail" -> "droplet"
            "exceptional" -> "triangle-alert"
            else -> "cloud"
        }
    }

    fun hourOf(at: String): Int? {
        val marker = at.indexOf('T')
        if (marker < 0 || at.length < marker + 3) {
            return null
        }
        return at.substring(marker + 1, marker + 3).toIntOrNull()?.takeIf { it in 0..23 }
    }

    fun dateOf(at: String): String? {
        if (at.length < 10 || at[4] != '-' || at[7] != '-') {
            return null
        }
        return at.substring(0, 10)
    }

    /**
     * Condition line. If rain starts later today, say so (`Regen ab 15 Uhr`).
     * `nowHour` is the local hour, 0–23.
     */
    fun line(condition: String, hourly: List<ForecastSlot>, nowHour: Int): String {
        val later = hourly.firstOrNull { slot ->
            val hour = hourOf(slot.at) ?: return@firstOrNull false
            hour in (nowHour + 1)..23 && wet(slot.condition) && !wet(condition)
        }
        if (later != null) {
            val hour = hourOf(later.at) ?: return label(condition)
            return "${label(later.condition)} ab $hour Uhr"
        }
        return label(condition)
    }

    /** A 1-row weather tile shows icon, temperature, and hi/lo. Taller tiles keep the forecast. */
    fun showsHourlyStrip(h: Int): Boolean = h >= 2

    fun today(nowMs: Long): String {
        val calendar = Calendar.getInstance()
        calendar.timeInMillis = nowMs
        return "%04d-%02d-%02d".format(
            calendar.get(Calendar.YEAR),
            calendar.get(Calendar.MONTH) + 1,
            calendar.get(Calendar.DAY_OF_MONTH),
        )
    }

    /** `15,2° / 8°`. High is the daily temperature, low is `templow` or the coolest hour. */
    fun hiLo(daily: List<ForecastSlot>, hourly: List<ForecastSlot>, today: String): String {
        val day = daily.firstOrNull { dateOf(it.at) == today } ?: daily.firstOrNull()
        var high = day?.temperature
        var low = day?.low
        if (low == null) {
            val hours = hourly.mapNotNull { slot ->
                if (dateOf(slot.at) == today) slot.temperature else null
            }
            if (hours.isNotEmpty()) {
                if (high == null) {
                    high = hours.maxOrNull()
                }
                low = hours.minOrNull()
            }
        }
        if (high == null && low == null) {
            return "—"
        }
        return "${deg(high)} / ${deg(low)}"
    }

    private fun deg(tenths: Int?): String {
        return tenths?.let { "${ClimateText.degrees(it)}°" } ?: "—"
    }

    fun weekday(date: String): String {
        val parts = date.split('-')
        if (parts.size != 3) {
            return ""
        }
        val calendar = Calendar.getInstance(TimeZone.getTimeZone("UTC"))
        calendar.set(parts[0].toInt(), parts[1].toInt() - 1, parts[2].toInt(), 12, 0, 0)
        return DAYS[calendar.get(Calendar.DAY_OF_WEEK)]
    }

    private fun wet(condition: String): Boolean {
        return condition in setOf("rainy", "pouring", "lightning", "lightning-rainy", "hail", "snowy-rainy")
    }

    private val DAYS = arrayOf("", "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa")
}
