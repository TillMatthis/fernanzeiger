package de.tillmaessen.fernanzeiger.assistant

/**
 * Timing from `sequences.message` and `transitions.clock` `small->hidden`.
 * The clock is gone at 180 ms. The bubble starts at 300 ms and grows for 420 ms.
 */
object MessageLayout {
    const val CLOCK_HIDE_MS = 180L
    const val BUBBLE_START_MS = 300L
    const val BUBBLE_GROW_MS = 420L
    const val BUBBLE_FROM = 0.30f
    const val EXIT_MS = 220L
    const val NORMAL_SHOW_MS = 12_000L
    const val IMPORTANT_SHOW_MS = 30_000L
    const val IMPORTANT_WAIT_MS = 4_000L
    /** An important message stirs the sleeper this long. */
    const val NIGHT_EYES_MS = 3_000L

    /** The `wake` sequence; a waiting badge is revealed after it. */
    const val WAKE_MS = 1_000L

    /** 0 until the bubble starts, then 0.30..1. */
    fun bubbleFraction(elapsedMs: Long): Float {
        if (elapsedMs < BUBBLE_START_MS) {
            return 0f
        }
        val t = ((elapsedMs - BUBBLE_START_MS).toFloat() / BUBBLE_GROW_MS.toFloat()).coerceIn(0f, 1f)
        return BUBBLE_FROM + (1f - BUBBLE_FROM) * t
    }

    /** Ease-in from 1 to 0 across the hide. */
    fun clockScale(elapsedMs: Long): Float {
        if (elapsedMs <= 0L) {
            return 1f
        }
        if (elapsedMs >= CLOCK_HIDE_MS) {
            return 0f
        }
        val t = elapsedMs.toFloat() / CLOCK_HIDE_MS.toFloat()
        return 1f - t * t
    }

    fun showMs(priority: String, surface: String): Long? {
        if (surface != "bubble") {
            return null
        }
        return when (priority) {
            "important" -> IMPORTANT_SHOW_MS
            "critical" -> null
            else -> NORMAL_SHOW_MS
        }
    }
}
