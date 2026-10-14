package de.tillmaessen.fernanzeiger

import java.util.Locale
import kotlin.math.abs
import kotlin.math.sqrt

/**
 * PCM16 level math for the debug microphone check.
 *
 * The sun8i codec sits about 1–2% of full scale away from zero. RMS and peak
 * are computed after subtracting that DC mean, so a flat offset does not look
 * like a signal. Levels are fractions of full scale (`32768`). This file does
 * not open a microphone.
 */
object MicLevels {
    const val TAG = "FernMic"
    const val EXTRA = "mic_test"
    const val EXTRA_SOURCE = "mic_source"
    const val EXTRA_CHANNELS = "mic_channels"
    const val SAMPLE_RATE_HZ = 16_000
    const val DURATION_MS = 4_000
    const val WINDOW_MS = 500
    const val FULL_SCALE = 32_768.0

    /** Capture frames in one recording. Stereo stores two samples per frame. */
    val sampleCount: Int = SAMPLE_RATE_HZ * DURATION_MS / 1_000

    private val sources = setOf(
        "MIC",
        "VOICE_RECOGNITION",
        "CAMCORDER",
        "VOICE_COMMUNICATION",
        "DEFAULT",
    )

    data class Levels(
        val mean: Double,
        val acRms: Double,
        val acPeak: Double,
        val samples: Int,
        val windowPeaks: List<Double>,
    )

    fun recordedSamples(channels: Int): Int = sampleCount * normalizeChannels(channels)

    /** Samples in one 500 ms window, including every channel of a frame. */
    fun windowSamples(channels: Int): Int {
        return (SAMPLE_RATE_HZ * WINDOW_MS / 1_000) * normalizeChannels(channels)
    }

    /**
     * Blank or unknown names become `MIC`. Known names are the `AudioRecord`
     * sources the debug intent accepts.
     */
    fun normalizeSource(name: String?): String {
        val upper = name?.trim()?.uppercase(Locale.US).orEmpty()
        return if (upper in sources) upper else "MIC"
    }

    /** An omitted extra is the default mic, not an unknown name. */
    fun isKnownSource(name: String?): Boolean {
        val trimmed = name?.trim().orEmpty()
        if (trimmed.isEmpty()) {
            return true
        }
        return trimmed.uppercase(Locale.US) in sources
    }

    fun normalizeChannels(channels: Int): Int = if (channels == 2) 2 else 1

    fun measure(pcm: ShortArray, length: Int, channels: Int = 1): Levels {
        val count = length.coerceIn(0, pcm.size)
        if (count == 0) {
            return Levels(0.0, 0.0, 0.0, 0, emptyList())
        }
        var sum = 0.0
        for (index in 0 until count) {
            sum += pcm[index].toDouble()
        }
        val meanRaw = sum / count
        var sumSquares = 0.0
        var peak = 0.0
        for (index in 0 until count) {
            val delta = pcm[index].toDouble() - meanRaw
            val magnitude = abs(delta)
            if (magnitude > peak) {
                peak = magnitude
            }
            sumSquares += delta * delta
        }
        val window = windowSamples(channels)
        val windows = ArrayList<Double>()
        var start = 0
        while (start < count) {
            val end = minOf(start + window, count)
            var windowPeak = 0.0
            for (index in start until end) {
                val magnitude = abs(pcm[index].toDouble() - meanRaw)
                if (magnitude > windowPeak) {
                    windowPeak = magnitude
                }
            }
            windows.add(windowPeak / FULL_SCALE)
            start = end
        }
        return Levels(
            mean = meanRaw / FULL_SCALE,
            acRms = sqrt(sumSquares / count) / FULL_SCALE,
            acPeak = peak / FULL_SCALE,
            samples = count,
            windowPeaks = windows,
        )
    }

    /** Logcat line. The 500 ms peaks stay here so the canvas line stays short. */
    fun format(
        initialized: Boolean,
        levels: Levels?,
        source: String = "MIC",
        channels: Int = 1,
    ): String {
        val src = normalizeSource(source)
        val channelCount = normalizeChannels(channels)
        if (!initialized || levels == null) {
            return "initialized=false source=$src channels=$channelCount"
        }
        val windows = levels.windowPeaks.joinToString(",") { value ->
            String.format(Locale.US, "%.6f", value)
        }
        return String.format(
            Locale.US,
            "initialized=true source=%s channels=%d mean=%.6f ac_rms=%.6f ac_peak=%.6f samples=%d ac_peak_500ms=%s",
            src,
            channelCount,
            levels.mean,
            levels.acRms,
            levels.acPeak,
            levels.samples,
            windows,
        )
    }

    /** One canvas line: source, channels, mean, and the AC levels. */
    fun display(
        initialized: Boolean,
        levels: Levels?,
        source: String = "MIC",
        channels: Int = 1,
    ): String {
        val src = normalizeSource(source)
        val channelCount = normalizeChannels(channels)
        if (!initialized || levels == null) {
            return "initialized=false $src ch=$channelCount"
        }
        return String.format(
            Locale.US,
            "%s ch=%d mean=%.4f ac_rms=%.4f ac_peak=%.4f",
            src,
            channelCount,
            levels.mean,
            levels.acRms,
            levels.acPeak,
        )
    }

    fun denied(source: String = "MIC", channels: Int = 1): String {
        val src = normalizeSource(source)
        val channelCount = normalizeChannels(channels)
        return "initialized=false permission=denied source=$src channels=$channelCount"
    }
}
