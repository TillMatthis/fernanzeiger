package de.tillmaessen.fernanzeiger

/**
 * Day palette and type scale from `tokens.json` and TOKENS.md.
 *
 * Night colours are here so a later change can switch [mode] without
 * hunting hex values. This build always draws [PaletteMode.Day].
 * Gravitas One is only for titles and the clock.
 * Libre Franklin is the UI grotesque: 400 for body and secondary text,
 * 600 for names and units, 700 for labels, buttons, and the rail.
 * Source Code Pro stays on the bundled face for climate figures and calendar times.
 * Tracking values are em, matching [android.graphics.Paint.setLetterSpacing].
 */
enum class PaletteMode {
    Day,
    Night,
}

object PanelTheme {
    val mode: PaletteMode = PaletteMode.Day

    const val bg = 0xFF12151C.toInt()
    const val rail = 0xFF0D1015.toInt()
    const val surface = 0xFF1C2029.toInt()
    const val surface2 = 0xFF2B2F38.toInt()
    const val text = 0xFFF6EFD3.toInt()
    const val muted = 0xFFA99E84.toInt()
    const val accent = 0xFFFFB249.toInt()
    const val cream = 0xFFF6EFD3.toInt()
    const val ink = 0xFF12151C.toInt()
    const val indigo = 0xFF3E3BA8.toInt()
    const val khaki = 0xFF4A4538.toInt()
    const val lime = 0xFFB5C23E.toInt()
    const val magenta = 0xFF8C4A80.toInt()
    const val teal = 0xFF2F8F86.toInt()

    /** Calendar palette. Schule uses a lighter lime than the tile tint. */
    const val calLime = 0xFFD9E84A.toInt()
    const val martina = 0xFF3F9C95.toInt()
    const val nightMartina = 0xFF2A6B66.toInt()
    const val DOT_RING = 2f

    /** Khaki text for the indoor line. The khaki surface token is a tile fill. */
    const val indoorLabel = muted
    const val critical = 0xFFB8322A.toInt()
    const val onAccent = 0xFF5A3D10.toInt()
    const val onCream = 0xFF6B6450.toInt()
    const val onLime = 0xFF4A5010.toInt()
    const val onIndigo = 0xFFC9C7F2.toInt()

    const val nightBg = 0xFF000000.toInt()
    const val nightText = 0xFF5C4A2A.toInt()
    const val nightMuted = 0xFF3A2F1C.toInt()
    const val nightAccent = 0xFF7A5520.toInt()
    const val nightCritical = 0xFFB8322A.toInt()

    /** `#12151c` at 82% opacity. Solid, no blur. */
    const val backdrop = 0xD212151C.toInt()

    const val clock = 120f
    const val clockNight = 200f
    const val clockM = 72f
    const val clockL = 96f
    const val title = 40f
    const val titleCritical = 72f
    const val valueXl = 120f
    const val valueL = 72f
    const val value = 40f
    const val unit = 20f
    const val unitXl = 48f
    const val name = 24f
    const val body = 16f
    const val label = 14f

    /** 1×1 tile labels. Libre Franklin runs wider than the old grotesque. */
    const val labelCompact = 13f
    const val button = 16f
    const val buttonOverlay = 18f
    const val buttonCritical = 24f
    const val railLabel = 11f
    const val overviewName = 18f

    const val trackLabel = 0.10f
    const val trackLabelCompact = 0.06f
    const val trackButton = 0.08f
    const val trackRail = 0.08f
    const val trackValue = -0.02f

    /**
     * Worst-case HH:MM advance / font px from `type.clockFit`.
     * Caps the clock face so digits stay inside tile pad on every profile cell size.
     */
    const val clockDisplayEm = 4.0f
    const val clockSemiEm = 3.1f

    /** Label size for a tile. Only a 1×1 tile uses [labelCompact]. */
    fun labelSize(columns: Int, rows: Int): Float {
        return if (columns == 1 && rows == 1) labelCompact else label
    }

    /** Label tracking for a tile, in em. */
    fun labelTracking(columns: Int, rows: Int): Float {
        return if (columns == 1 && rows == 1) trackLabelCompact else trackLabel
    }

    /** Nominal clock face for the span (Display when [columns] ≥ 2, else Semi [value]). */
    fun clockNominal(columns: Int, rows: Int): Float {
        return when {
            columns >= 4 && rows >= 2 -> clock
            rows >= 2 && columns >= 2 -> clockL
            columns >= 2 -> clockM
            else -> value
        }
    }

    /**
     * Span token, capped so `00:00` fits in [tileWidth] − 2·[tilePad].
     * Same rule on 168 px and 176 px cells.
     */
    fun clockSize(
        columns: Int,
        rows: Int,
        tileWidth: Float,
        tilePad: Float = PanelGrid.TILE_PAD.toFloat(),
    ): Float {
        val nominal = clockNominal(columns, rows)
        val em = if (columns >= 2) clockDisplayEm else clockSemiEm
        if (em <= 0f) return nominal
        val room = tileWidth - 2f * tilePad
        if (room <= 0f) return nominal
        return minOf(nominal, room / em)
    }

    fun tint(name: String?): Ink {
        return when (name) {
            "cream" -> Ink(cream, ink, onCream)
            "amber" -> Ink(accent, ink, onAccent)
            "indigo" -> Ink(indigo, text, onIndigo)
            "khaki" -> Ink(khaki, text, muted)
            "lime" -> Ink(lime, ink, onLime)
            "magenta" -> Ink(magenta, text, text)
            else -> Ink(surface, text, muted)
        }
    }

    fun onLight(): Ink = Ink(accent, ink, onAccent)

    fun offTile(): Ink = Ink(surface, text, muted)

    /**
     * Calendar token names. `lime` here is cal.schule, lighter than the tile tint.
     * Anything else falls back to khaki.
     */
    fun calendarColor(name: String): Int {
        val night = mode == PaletteMode.Night
        return when (name) {
            "indigo" -> indigo
            "lime" -> calLime
            "amber" -> accent
            "cream" -> cream
            "khaki" -> khaki
            "magenta" -> magenta
            "teal" -> teal
            "martina" -> if (night) nightMartina else martina
            else -> khaki
        }
    }

    fun calendarInk(name: String): Boolean {
        return name == "lime" || name == "amber" || name == "cream"
    }

    /** Active amber pills need an ink ring so a light calendar dot stays visible. */
    fun calendarDotNeedsRing(active: Boolean, color: String): Boolean {
        return active && color.isNotEmpty()
    }
}

data class Ink(
    val bg: Int,
    val fg: Int,
    val sub: Int,
)
