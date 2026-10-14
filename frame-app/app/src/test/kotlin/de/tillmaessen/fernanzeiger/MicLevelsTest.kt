package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Test
import kotlin.math.sqrt

class MicLevelsTest {
    @Test
    fun silenceIsZero() {
        val levels = MicLevels.measure(ShortArray(4), 4)
        assertEquals(0.0, levels.rms, 1.0e-9)
        assertEquals(0.0, levels.peak, 1.0e-9)
        assertEquals(4, levels.samples)
    }

    @Test
    fun fullScaleIsJustUnderOne() {
        val levels = MicLevels.measure(shortArrayOf(32767, -32767), 2)
        assertEquals(32767.0 / 32768.0, levels.peak, 1.0e-9)
        assertEquals(32767.0 / 32768.0, levels.rms, 1.0e-9)
    }

    @Test
    fun peakUsesTheLoudestSample() {
        val levels = MicLevels.measure(shortArrayOf(0, 16384), 2)
        val expectedRms = sqrt((16384.0 * 16384.0) / 2.0) / 32768.0
        assertEquals(0.5, levels.peak, 1.0e-9)
        assertEquals(expectedRms, levels.rms, 1.0e-9)
        assertEquals(2, levels.samples)
    }

    @Test
    fun anEmptyBufferStaysSilent() {
        val levels = MicLevels.measure(ShortArray(4), 0)
        assertEquals(0, levels.samples)
        assertEquals(0.0, levels.rms, 0.0)
    }

    @Test
    fun theLogLineNamesInitializationRmsAndPeak() {
        val line = MicLevels.format(true, MicLevels.Levels(0.25, 0.5, 8))
        assertEquals("initialized=true rms=0.250000 peak=0.500000 samples=8", line)
        assertEquals("initialized=false", MicLevels.format(false, null))
    }

    @Test
    fun fourSecondsAtSixteenKilohertz() {
        assertEquals(64_000, MicLevels.sampleCount)
        assertEquals("mic_test", MicLevels.EXTRA)
        assertEquals("FernMic", MicLevels.TAG)
    }
}
