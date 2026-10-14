package de.tillmaessen.fernanzeiger

import java.util.Locale
import kotlin.math.abs
import kotlin.math.sqrt

/**
 * PCM16 level math for the debug microphone check.
 *
 * Levels are fractions of full scale (`32768`). This file does not open a microphone.
 */
object MicLevels {
    const val TAG = "FernMic"
    const val EXTRA = "mic_test"
    const val SAMPLE_RATE_HZ = 16_000
    const val DURATION_MS = 4_000
    const val FULL_SCALE = 32_768.0

    val sampleCount: Int = SAMPLE_RATE_HZ * DURATION_MS / 1_000

    data class Levels(val rms: Double, val peak: Double, val samples: Int)

    fun measure(pcm: ShortArray, length: Int): Levels {
        val count = length.coerceIn(0, pcm.size)
        if (count == 0) {
            return Levels(0.0, 0.0, 0)
        }
        var sumSquares = 0.0
        var peak = 0
        for (index in 0 until count) {
            val sample = pcm[index].toInt()
            val magnitude = if (sample == Short.MIN_VALUE.toInt()) {
                FULL_SCALE.toInt()
            } else {
                abs(sample)
            }
            if (magnitude > peak) {
                peak = magnitude
            }
            val value = sample.toDouble()
            sumSquares += value * value
        }
        return Levels(
            rms = sqrt(sumSquares / count) / FULL_SCALE,
            peak = peak / FULL_SCALE,
            samples = count,
        )
    }

    fun format(initialized: Boolean, levels: Levels?): String {
        if (!initialized || levels == null) {
            return "initialized=false"
        }
        return String.format(
            Locale.US,
            "initialized=true rms=%.6f peak=%.6f samples=%d",
            levels.rms,
            levels.peak,
            levels.samples,
        )
    }
}
