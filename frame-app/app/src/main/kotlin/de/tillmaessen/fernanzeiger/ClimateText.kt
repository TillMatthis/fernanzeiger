package de.tillmaessen.fernanzeiger

import kotlin.math.abs
import kotlin.math.roundToInt

/** Setpoint range and German labels for the heating line and overlay. */
object ClimateText {
    const val MIN_X10 = 150
    const val MAX_X10 = 250
    const val STEP_X10 = 5

    val presets: List<Pair<String, Int>> = listOf(
        "Eco" to 180,
        "Normal" to 205,
        "Komfort" to 220,
    )

    val modes: List<Pair<String, String>> = listOf(
        "Auto" to "auto",
        "Heizen" to "heat",
        "Aus" to "off",
    )

    fun heating(action: String?): Boolean = action == "heating"

    fun modeLabel(state: String): String {
        return when (state) {
            "auto", "heat_cool" -> "Auto"
            "heat" -> "Heizen"
            "off" -> "Aus"
            "cool" -> "Kühlen"
            "dry" -> "Trocknen"
            "fan_only" -> "Lüften"
            else -> state.replaceFirstChar { it.uppercase() }
        }
    }

    /** `206` → `20,6`, `180` → `18`. */
    fun degrees(tenths: Int): String {
        val sign = if (tenths < 0) "-" else ""
        val value = abs(tenths)
        val whole = value / 10
        val frac = value % 10
        return if (frac == 0) "$sign$whole" else "$sign$whole,$frac"
    }

    /** `210` → `21,0`. The setpoint line always keeps one decimal. */
    fun fixed(tenths: Int): String {
        val sign = if (tenths < 0) "-" else ""
        val value = abs(tenths)
        return "$sign${value / 10},${value % 10}"
    }

    fun soll(tenths: Int?): String {
        return if (tenths == null) "Soll —" else "Soll ${fixed(tenths)}°"
    }

    fun modePill(state: String): String = modeLabel(state).uppercase(java.util.Locale.GERMANY)

    fun presetLabel(name: String, tenths: Int): String = "$name ${degrees(tenths)}°"

    const val INDOOR = "Innen"

    /** `206` and `auto` → `20,6° · Auto`. */
    fun indoorValue(tenths: Int?, mode: String?): String {
        val current = tenths?.let { "${degrees(it)}°" } ?: "—"
        val word = mode?.let { modeLabel(it) } ?: "—"
        return "$current · $word"
    }

    /** Amber only while the circuit is heating. Otherwise the value stays cream. */
    fun indoorValueColor(action: String?): Int {
        return if (heating(action)) PanelTheme.accent else PanelTheme.text
    }

    fun snap(tenths: Int): Int {
        val clamped = tenths.coerceIn(MIN_X10, MAX_X10)
        val steps = ((clamped - MIN_X10).toFloat() / STEP_X10).roundToInt()
        return (MIN_X10 + steps * STEP_X10).coerceIn(MIN_X10, MAX_X10)
    }

    /** Top of the slider is 25°, bottom is 15°. */
    fun fromFraction(fraction: Float): Int {
        val span = MAX_X10 - MIN_X10
        return snap(MIN_X10 + (fraction.coerceIn(0f, 1f) * span).roundToInt())
    }

    fun fraction(tenths: Int): Float {
        val span = (MAX_X10 - MIN_X10).toFloat()
        return (snap(tenths) - MIN_X10) / span
    }
}
