package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Type scale from tokens.json / TOKENS.md, and the static faces Android 6 can load. */
class PanelThemeTest {
    @Test
    fun typeScaleMatchesTheTokenSpec() {
        assertEquals(120f, PanelTheme.clock, 0f)
        assertEquals(200f, PanelTheme.clockNight, 0f)
        assertEquals(40f, PanelTheme.title, 0f)
        assertEquals(72f, PanelTheme.titleCritical, 0f)
        assertEquals(120f, PanelTheme.valueXl, 0f)
        assertEquals(72f, PanelTheme.valueL, 0f)
        assertEquals(40f, PanelTheme.value, 0f)
        assertEquals(20f, PanelTheme.unit, 0f)
        assertEquals(48f, PanelTheme.unitXl, 0f)
        assertEquals(24f, PanelTheme.name, 0f)
        assertEquals(16f, PanelTheme.body, 0f)
        assertEquals(14f, PanelTheme.label, 0f)
        assertEquals(13f, PanelTheme.labelCompact, 0f)
        assertEquals(16f, PanelTheme.button, 0f)
        assertEquals(18f, PanelTheme.buttonOverlay, 0f)
        assertEquals(24f, PanelTheme.buttonCritical, 0f)
        assertEquals(11f, PanelTheme.railLabel, 0f)
        assertEquals(0.10f, PanelTheme.trackLabel, 0f)
        assertEquals(0.06f, PanelTheme.trackLabelCompact, 0f)
        assertEquals(0.08f, PanelTheme.trackButton, 0f)
        assertEquals(0.08f, PanelTheme.trackRail, 0f)
        assertEquals(-0.02f, PanelTheme.trackValue, 0f)
    }

    @Test
    fun oneByOneTileLabelsStepDown() {
        assertEquals(13f, PanelTheme.labelSize(1, 1), 0f)
        assertEquals(0.06f, PanelTheme.labelTracking(1, 1), 0f)
        assertEquals(14f, PanelTheme.labelSize(1, 2), 0f)
        assertEquals(14f, PanelTheme.labelSize(2, 1), 0f)
        assertEquals(0.10f, PanelTheme.labelTracking(2, 2), 0f)
    }

    @Test
    fun libreFranklinIsStaticTrueTypeAtTheThreeUiWeights() {
        val root = File(requireNotNull(System.getProperty("fernanzeiger.fonts")) { "fernanzeiger.fonts" })
        val bundled = File(root, "libre-franklin")
        val license = File(bundled, "OFL.txt").readText()
        assertTrue(license.contains("SIL OPEN FONT LICENSE"))
        assertTrue(license.contains("Libre Franklin"))
        val attribution = File(root, "../../../../../third_party/libre-franklin/OFL.txt")
        assertEquals(license, attribution.readText())
        val expected = mapOf(
            PanelType.REGULAR to 400,
            PanelType.SEMI to 600,
            PanelType.BOLD to 700,
        )
        for ((path, weight) in expected) {
            val font = FontFile.read(File(root, path.removePrefix("fonts/")))
            assertEquals(path, weight, font.weight)
            assertTrue("$path needs a glyf outline so createFromAsset works on API 23", font.tables.contains("glyf"))
            assertFalse("$path is a variable font; Android 6 cannot set an fvar axis", font.tables.contains("fvar"))
            assertEquals("TrueType sfnt, not CFF", 0x00010000, font.sfnt)
            assertTrue("$path needs a BMP cmap; format 12 alone fails on Android 6", font.cmapFormat4)
            assertTrue(font.hasGlyph('Ä'.code))
            assertTrue(font.hasGlyph('ö'.code))
            assertTrue(font.hasGlyph('ß'.code))
        }
        val display = FontFile.read(File(root, PanelType.DISPLAY.removePrefix("fonts/")))
        val mono = FontFile.read(File(root, PanelType.MONO.removePrefix("fonts/")))
        assertEquals(400, display.weight)
        assertEquals("SourceCodePro-Bold.ttf", 700, mono.weight)
        assertFalse(display.tables.contains("fvar"))
        assertFalse(mono.tables.contains("fvar"))
    }
}

/** Enough of an sfnt to check weight, outlines, and the cmap Android 6 requires. */
private class FontFile(
    val sfnt: Int,
    val tables: Set<String>,
    val weight: Int,
    val cmapFormat4: Boolean,
    private val glyphFor: (Int) -> Int,
) {
    fun hasGlyph(codePoint: Int): Boolean = glyphFor(codePoint) != 0

    companion object {
        fun read(file: File): FontFile {
            val bytes = file.readBytes()
            val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.BIG_ENDIAN)
            val sfnt = buffer.int
            val numTables = buffer.short.toInt() and 0xFFFF
            buffer.position(12)
            val tables = HashMap<String, Int>()
            repeat(numTables) {
                val tag = ByteArray(4)
                buffer.get(tag)
                buffer.int
                val offset = buffer.int
                buffer.int
                tables[String(tag, Charsets.US_ASCII)] = offset
            }
            val os2 = tables.getValue("OS/2")
            val weight = ByteBuffer.wrap(bytes, os2 + 4, 2).order(ByteOrder.BIG_ENDIAN).short.toInt() and 0xFFFF
            val parsed = cmap(bytes, tables.getValue("cmap"))
            return FontFile(sfnt, tables.keys, weight, parsed.first, parsed.second)
        }

        private fun cmap(bytes: ByteArray, offset: Int): Pair<Boolean, (Int) -> Int> {
            val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.BIG_ENDIAN)
            buffer.position(offset)
            buffer.short
            val count = buffer.short.toInt() and 0xFFFF
            var format4 = -1
            repeat(count) {
                val platform = buffer.short.toInt() and 0xFFFF
                val encoding = buffer.short.toInt() and 0xFFFF
                val sub = buffer.int
                if (platform == 3 && encoding == 1) {
                    format4 = offset + sub
                }
            }
            if (format4 < 0) {
                return false to { _ -> 0 }
            }
            buffer.position(format4)
            val format = buffer.short.toInt() and 0xFFFF
            if (format != 4) {
                return false to { _ -> 0 }
            }
            buffer.short
            buffer.short
            val segCount = (buffer.short.toInt() and 0xFFFF) / 2
            val endStart = format4 + 14
            val startStart = endStart + segCount * 2 + 2
            val deltaStart = startStart + segCount * 2
            val rangeStart = deltaStart + segCount * 2
            val end = shorts(bytes, endStart, segCount, signed = false)
            val start = shorts(bytes, startStart, segCount, signed = false)
            val delta = shorts(bytes, deltaStart, segCount, signed = true)
            val range = shorts(bytes, rangeStart, segCount, signed = false)
            val glyphFor = { codePoint: Int ->
                val cp = codePoint and 0xFFFF
                var glyph = 0
                for (index in 0 until segCount) {
                    if (end[index] < cp || start[index] > cp) {
                        continue
                    }
                    glyph = if (range[index] == 0) {
                        (cp + delta[index]) and 0xFFFF
                    } else {
                        val glyphOffset = rangeStart + index * 2 + range[index] + (cp - start[index]) * 2
                        val id = ByteBuffer.wrap(bytes, glyphOffset, 2).order(ByteOrder.BIG_ENDIAN).short.toInt() and 0xFFFF
                        if (id == 0) 0 else (id + delta[index]) and 0xFFFF
                    }
                    break
                }
                glyph
            }
            return true to glyphFor
        }

        private fun shorts(bytes: ByteArray, offset: Int, count: Int, signed: Boolean): IntArray {
            val buffer = ByteBuffer.wrap(bytes, offset, count * 2).order(ByteOrder.BIG_ENDIAN)
            return IntArray(count) {
                val raw = buffer.short.toInt()
                if (signed) raw else raw and 0xFFFF
            }
        }
    }
}
