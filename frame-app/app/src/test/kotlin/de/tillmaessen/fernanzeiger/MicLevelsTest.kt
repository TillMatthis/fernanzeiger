package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files

class MicLevelsTest {
    @Test
    fun silenceIsZero() {
        val levels = MicLevels.measure(ShortArray(4), 4)
        assertEquals(0.0, levels.mean, 1.0e-9)
        assertEquals(0.0, levels.acRms, 1.0e-9)
        assertEquals(0.0, levels.acPeak, 1.0e-9)
        assertEquals(4, levels.samples)
        assertEquals(listOf(0.0), levels.windowPeaks)
    }

    @Test
    fun fullScaleIsJustUnderOne() {
        val levels = MicLevels.measure(shortArrayOf(32767, -32767), 2)
        assertEquals(0.0, levels.mean, 1.0e-9)
        assertEquals(32767.0 / 32768.0, levels.acPeak, 1.0e-9)
        assertEquals(32767.0 / 32768.0, levels.acRms, 1.0e-9)
    }

    @Test
    fun removingTheMeanHalvesAStepFromZero() {
        val levels = MicLevels.measure(shortArrayOf(0, 16384), 2)
        assertEquals(8192.0 / 32768.0, levels.mean, 1.0e-9)
        assertEquals(8192.0 / 32768.0, levels.acPeak, 1.0e-9)
        assertEquals(8192.0 / 32768.0, levels.acRms, 1.0e-9)
        assertEquals(2, levels.samples)
    }

    @Test
    fun aConstantOffsetHasNoAcEnergy() {
        val pcm = ShortArray(8) { 500 }
        val levels = MicLevels.measure(pcm, pcm.size)
        assertEquals(500.0 / 32768.0, levels.mean, 1.0e-9)
        assertEquals(0.0, levels.acRms, 1.0e-9)
        assertEquals(0.0, levels.acPeak, 1.0e-9)
        assertEquals(listOf(0.0), levels.windowPeaks)
    }

    @Test
    fun aSmallToneSurvivesACodecOffset() {
        val pcm = ShortArray(4) { index ->
            (492 + if (index % 2 == 0) 1000 else -1000).toShort()
        }
        val levels = MicLevels.measure(pcm, pcm.size)
        assertEquals(492.0 / 32768.0, levels.mean, 1.0e-9)
        assertEquals(1000.0 / 32768.0, levels.acPeak, 1.0e-9)
        assertEquals(1000.0 / 32768.0, levels.acRms, 1.0e-9)
    }

    @Test
    fun eachHalfSecondReportsItsOwnAcPeak() {
        val window = MicLevels.windowSamples(1)
        assertEquals(8_000, window)
        val pcm = ShortArray(window * 2)
        pcm[window + 10] = 16384
        val levels = MicLevels.measure(pcm, pcm.size, channels = 1)
        assertEquals(2, levels.windowPeaks.size)
        assertTrue(levels.windowPeaks[1] > levels.windowPeaks[0])
        assertEquals(levels.acPeak, levels.windowPeaks[1], 1.0e-9)
    }

    @Test
    fun aPartialWindowIsStillReported() {
        val pcm = ShortArray(8_001)
        pcm[8_000] = 1000
        val levels = MicLevels.measure(pcm, pcm.size)
        assertEquals(2, levels.windowPeaks.size)
        assertTrue(levels.windowPeaks[1] > levels.windowPeaks[0])
    }

    @Test
    fun anEmptyBufferStaysSilent() {
        val levels = MicLevels.measure(ShortArray(4), 0)
        assertEquals(0, levels.samples)
        assertEquals(0.0, levels.acRms, 0.0)
        assertEquals(emptyList<Double>(), levels.windowPeaks)
    }

    @Test
    fun theLogLineNamesAcLevelsAndTheCanvasLineStaysShort() {
        val levels = MicLevels.Levels(0.012, 0.001, 0.004, 8, listOf(0.001, 0.004))
        val line = MicLevels.format(true, levels, "MIC", 1)
        assertEquals(
            "initialized=true source=MIC channels=1 mean=0.012000 ac_rms=0.001000 ac_peak=0.004000 samples=8 ac_peak_500ms=0.001000,0.004000",
            line,
        )
        assertEquals(
            "initialized=false source=VOICE_RECOGNITION channels=2",
            MicLevels.format(false, null, "voice_recognition", 2),
        )
        assertEquals(
            "MIC ch=1 mean=0.0120 ac_rms=0.0010 ac_peak=0.0040",
            MicLevels.display(true, levels, "MIC", 1),
        )
        assertEquals(
            "initialized=false permission=denied source=CAMCORDER channels=1",
            MicLevels.denied("camcorder", 1),
        )
    }

    @Test
    fun fourSecondsAtSixteenKilohertz() {
        assertEquals(64_000, MicLevels.sampleCount)
        assertEquals(64_000, MicLevels.recordedSamples(1))
        assertEquals(128_000, MicLevels.recordedSamples(2))
        assertEquals(64_000, MicLevels.recordedSamples(7))
        assertEquals(16_000, MicLevels.windowSamples(2))
        assertEquals("mic_test", MicLevels.EXTRA)
        assertEquals("mic_source", MicLevels.EXTRA_SOURCE)
        assertEquals("mic_channels", MicLevels.EXTRA_CHANNELS)
        assertEquals("FernMic", MicLevels.TAG)
    }

    @Test
    fun sourceAndChannelExtrasNormalize() {
        assertEquals("CAMCORDER", MicLevels.normalizeSource("camcorder"))
        assertEquals("VOICE_COMMUNICATION", MicLevels.normalizeSource("VOICE_COMMUNICATION"))
        assertEquals("DEFAULT", MicLevels.normalizeSource("default"))
        assertEquals("MIC", MicLevels.normalizeSource("nope"))
        assertEquals("MIC", MicLevels.normalizeSource(null))
        assertEquals("MIC", MicLevels.normalizeSource("  "))
        assertFalse(MicLevels.isKnownSource("nope"))
        assertTrue(MicLevels.isKnownSource(null))
        assertTrue(MicLevels.isKnownSource(" mic "))
        assertEquals(2, MicLevels.normalizeChannels(2))
        assertEquals(1, MicLevels.normalizeChannels(1))
        assertEquals(1, MicLevels.normalizeChannels(0))
    }

    @Test
    fun wavRoundTripKeepsTheRawSamples() {
        val dir = Files.createTempDirectory("micwav")
        val file = dir.resolve("mic_test.wav").toFile()
        val pcm = shortArrayOf(1, -2, 300, -400, 7)
        MicWav.write(file, pcm, 4, channels = 2, sampleRate = 16_000)
        val bytes = file.readBytes()
        assertEquals(44 + 8, bytes.size)
        assertEquals("RIFF", ascii(bytes, 0))
        assertEquals("WAVE", ascii(bytes, 8))
        assertEquals("fmt ", ascii(bytes, 12))
        assertEquals("data", ascii(bytes, 36))
        val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(36 + 8, buf.getInt(4))
        assertEquals(16, buf.getInt(16))
        assertEquals(1, buf.getShort(20).toInt())
        assertEquals(2, buf.getShort(22).toInt())
        assertEquals(16_000, buf.getInt(24))
        assertEquals(16_000 * 2 * 2, buf.getInt(28))
        assertEquals(4, buf.getShort(32).toInt())
        assertEquals(16, buf.getShort(34).toInt())
        assertEquals(8, buf.getInt(40))
        assertEquals(1, buf.getShort(44).toInt())
        assertEquals(-2, buf.getShort(46).toInt())
        assertEquals(300, buf.getShort(48).toInt())
        assertEquals(-400, buf.getShort(50).toInt())
        file.delete()
        File(dir.toString()).delete()
    }

    private fun ascii(bytes: ByteArray, offset: Int): String {
        return String(bytes, offset, 4, Charsets.US_ASCII)
    }
}
