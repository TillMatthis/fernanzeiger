package de.tillmaessen.fernanzeiger

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/** `PanelTheme` and `PanelType` against `design/tokens.json`, the source every client reads. */
class DesignTokensTest {
    private val tokens = JSONObject(
        File(requireNotNull(System.getProperty("fernanzeiger.tokens")) { "fernanzeiger.tokens" }).readText(),
    )

    private fun argb(hex: String): Int = 0xFF000000.toInt() or hex.removePrefix("#").toInt(16)

    @Test
    fun dayColoursMatch() {
        val day = tokens.getJSONObject("color").getJSONObject("day")
        val theme = mapOf(
            "bg" to PanelTheme.bg,
            "rail" to PanelTheme.rail,
            "surface" to PanelTheme.surface,
            "surface2" to PanelTheme.surface2,
            "text" to PanelTheme.text,
            "muted" to PanelTheme.muted,
            "accent" to PanelTheme.accent,
            "cream" to PanelTheme.cream,
            "ink" to PanelTheme.ink,
            "indigo" to PanelTheme.indigo,
            "khaki" to PanelTheme.khaki,
            "lime" to PanelTheme.lime,
            "magenta" to PanelTheme.magenta,
            "teal" to PanelTheme.teal,
            "critical" to PanelTheme.critical,
            "onAccent" to PanelTheme.onAccent,
            "onCream" to PanelTheme.onCream,
            "onLime" to PanelTheme.onLime,
            "onIndigo" to PanelTheme.onIndigo,
        )
        assertEquals("every day colour is checked", theme.keys, day.keys().asSequence().toSet())
        for ((name, value) in theme) {
            assertEquals(name, argb(day.getString(name)), value)
        }
    }

    @Test
    fun nightColoursAndBackdropMatch() {
        val color = tokens.getJSONObject("color")
        val night = color.getJSONObject("night")
        assertEquals(argb(night.getString("bg")), PanelTheme.nightBg)
        assertEquals(argb(night.getString("text")), PanelTheme.nightText)
        assertEquals(0xFFFFFFFF.toInt(), PanelTheme.nightText)
        assertEquals(argb(night.getString("muted")), PanelTheme.nightMuted)
        assertEquals(argb(night.getString("accent")), PanelTheme.nightAccent)
        assertEquals(argb(night.getString("critical")), PanelTheme.nightCritical)
        val backdrop = color.getJSONObject("backdrop")
        val alpha = backdrop.getInt("alpha")
        assertEquals((alpha shl 24) or (argb(backdrop.getString("color")) and 0xFFFFFF), PanelTheme.backdrop)
    }

    @Test
    fun calendarColoursMatch() {
        val calendar = tokens.getJSONObject("color").getJSONObject("calendar")
        for (name in listOf("indigo", "lime", "amber", "cream", "khaki", "magenta", "teal")) {
            assertEquals(name, argb(calendar.getString(name)), PanelTheme.calendarColor(name))
        }
        val aqua = calendar.getJSONObject("aqua")
        assertEquals(argb(aqua.getString("day")), PanelTheme.aqua)
        assertEquals(argb(aqua.getString("night")), PanelTheme.nightAqua)
        assertEquals(PanelTheme.calendarColor(calendar.getString("fallback")), PanelTheme.calendarColor("unknown"))
    }

    @Test
    fun tintsMatch() {
        val day = tokens.getJSONObject("color").getJSONObject("day")
        val tints = tokens.getJSONObject("color").getJSONObject("tint")
        for (name in listOf("cream", "amber", "indigo", "khaki", "lime", "magenta")) {
            val refs = tints.getJSONArray(name)
            val ink = PanelTheme.tint(name)
            assertEquals(name, argb(day.getString(refs.getString(0))), ink.bg)
            assertEquals(name, argb(day.getString(refs.getString(1))), ink.fg)
            assertEquals(name, argb(day.getString(refs.getString(2))), ink.sub)
        }
        val off = tints.getJSONArray("off")
        val ink = PanelTheme.tint(null)
        assertEquals(argb(day.getString(off.getString(0))), ink.bg)
        assertEquals(argb(day.getString(off.getString(1))), ink.fg)
        assertEquals(argb(day.getString(off.getString(2))), ink.sub)
    }

    @Test
    fun typeScaleMatches() {
        val scale = tokens.getJSONObject("type").getJSONObject("scales").getJSONObject("regular")
        val size = scale.getJSONObject("size")
        val sizes = mapOf(
            "clock" to PanelTheme.clock,
            "clockNight" to PanelTheme.clockNight,
            "clockM" to PanelTheme.clockM,
            "clockL" to PanelTheme.clockL,
            "title" to PanelTheme.title,
            "titleCritical" to PanelTheme.titleCritical,
            "valueXl" to PanelTheme.valueXl,
            "valueL" to PanelTheme.valueL,
            "value" to PanelTheme.value,
            "unit" to PanelTheme.unit,
            "unitXl" to PanelTheme.unitXl,
            "name" to PanelTheme.name,
            "body" to PanelTheme.body,
            "label" to PanelTheme.label,
            "labelCompact" to PanelTheme.labelCompact,
            "button" to PanelTheme.button,
            "buttonOverlay" to PanelTheme.buttonOverlay,
            "buttonCritical" to PanelTheme.buttonCritical,
            "railLabel" to PanelTheme.railLabel,
            "overviewName" to PanelTheme.overviewName,
        )
        assertEquals("every size is checked", sizes.keys, size.keys().asSequence().toSet())
        for ((name, value) in sizes) {
            assertEquals(name, size.getDouble(name).toFloat(), value, 0f)
        }
        val tracking = scale.getJSONObject("tracking")
        assertEquals(tracking.getDouble("label").toFloat(), PanelTheme.trackLabel, 0f)
        assertEquals(tracking.getDouble("labelCompact").toFloat(), PanelTheme.trackLabelCompact, 0f)
        assertEquals(tracking.getDouble("button").toFloat(), PanelTheme.trackButton, 0f)
        assertEquals(tracking.getDouble("rail").toFloat(), PanelTheme.trackRail, 0f)
        assertEquals(tracking.getDouble("value").toFloat(), PanelTheme.trackValue, 0f)
        val clockFit = tokens.getJSONObject("type").getJSONObject("clockFit")
        assertEquals(clockFit.getDouble("displayEm").toFloat(), PanelTheme.clockDisplayEm, 0f)
        assertEquals(clockFit.getDouble("semiEm").toFloat(), PanelTheme.clockSemiEm, 0f)
        val pad = PanelGrid.TILE_PAD.toFloat()
        assertEquals(40f, PanelTheme.clockSize(1, 1, 168f, pad), 0f)
        assertEquals(72f, PanelTheme.clockSize(2, 1, 352f, pad), 0f)
        assertEquals(80f, PanelTheme.clockSize(2, 2, 352f, pad), 0f) // 168-cell 2-wide
        assertEquals(84f, PanelTheme.clockSize(2, 2, 368f, pad), 0f) // 176-cell 2-wide
        assertEquals(120f, PanelTheme.clockSize(4, 2, 720f, pad), 0f)
    }

    @Test
    fun shapeMatchesAndStaysOnTheLattice() {
        val shape = tokens.getJSONObject("shape")
        val unit = shape.getInt("unit")
        assertEquals(shape.getInt("tilePad"), PanelGrid.TILE_PAD)
        assertEquals(shape.getInt("overlayPad"), PanelGrid.OVERLAY_PAD)
        assertEquals(shape.getDouble("radius").toFloat(), PanelGrid.RADIUS, 0f)
        assertEquals(shape.getDouble("radiusSm").toFloat(), PanelGrid.RADIUS_SM, 0f)
        for (key in listOf("tilePad", "overlayPad", "radius", "radiusSm")) {
            assertEquals(key, 0, shape.getInt(key) % unit)
        }
    }

    @Test
    fun fontFilesAreTheOnesThePanelLoads() {
        val fonts = tokens.getJSONObject("font")
        val root = File(requireNotNull(System.getProperty("fernanzeiger.fonts")) { "fernanzeiger.fonts" })
        val loaded = mapOf(
            "display" to PanelType.DISPLAY,
            "regular" to PanelType.REGULAR,
            "semi" to PanelType.SEMI,
            "bold" to PanelType.BOLD,
            "mono" to PanelType.MONO,
        )
        assertEquals(loaded.keys, fonts.keys().asSequence().toSet())
        for ((role, asset) in loaded) {
            val file = fonts.getJSONObject(role).getString("file")
            assertEquals(role, "fonts/$file", asset)
            assertTrue("$file exists", File(root, file).isFile)
        }
    }
}
