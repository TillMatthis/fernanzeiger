package de.tillmaessen.fernanzeiger.assistant

/**
 * Idle-tile tap reactions. Thresholds are constants so a later pass can retune them
 * without hunting through the view.
 */
object AssistantTapConfig {
    const val WINDOW_MS = 10_000L
    const val ANNOY_AT = 5
    const val ANNOY_HOLD_MS = 4_000L
    val HAPPY_SEQUENCE = listOf("bounce_happy")
    val HAPPY_PRESET = listOf("freut_sich", "ueberrascht", "lacht")
    val ANNOY_PRESET = listOf("wuetend", "besorgt_warnung", "misstrauisch")
    val IDLE_PRESET = listOf("wach_neutral")
}

data class AssistantCue(
    /** A cue from the hub: its state ends by itself after the `returnMs` of its preset or sequence. */
    val fromHub: Boolean = false,
    val preset: String? = null,
    val sequence: String? = null,
    val lookX: Float? = null,
    val lookY: Float? = null,
    val clock: String? = null,
)

data class TapReaction(
    val preset: String? = null,
    val sequence: String? = null,
    val annoyed: Boolean = false,
)

/**
 * Counts taps in a sliding window. The fifth tap in [AssistantTapConfig.WINDOW_MS]
 * plays an annoyed preset, then [calmPreset] returns the idle preset.
 */
class AssistantTaps(
    private val windowMs: Long = AssistantTapConfig.WINDOW_MS,
    private val annoyAt: Int = AssistantTapConfig.ANNOY_AT,
    private val annoyHoldMs: Long = AssistantTapConfig.ANNOY_HOLD_MS,
) {
    private val taps = ArrayDeque<Long>()
    private var annoyedUntil = 0L

    fun holdUntil(): Long = annoyedUntil

    fun onTap(now: Long, presets: Set<String>, sequences: Set<String>): TapReaction {
        if (now < annoyedUntil) {
            return TapReaction()
        }
        while (taps.isNotEmpty() && now - taps.first() > windowMs) {
            taps.removeFirst()
        }
        taps.addLast(now)
        if (taps.size >= annoyAt) {
            taps.clear()
            annoyedUntil = now + annoyHoldMs
            return TapReaction(preset = firstKnown(AssistantTapConfig.ANNOY_PRESET, presets), annoyed = true)
        }
        val sequence = firstKnown(AssistantTapConfig.HAPPY_SEQUENCE, sequences)
        if (sequence != null) {
            return TapReaction(sequence = sequence)
        }
        return TapReaction(preset = firstKnown(AssistantTapConfig.HAPPY_PRESET, presets))
    }

    fun calmPreset(now: Long, presets: Set<String>): String? {
        if (annoyedUntil == 0L || now < annoyedUntil) {
            return null
        }
        annoyedUntil = 0L
        return firstKnown(AssistantTapConfig.IDLE_PRESET, presets)
    }

    private fun firstKnown(names: List<String>, known: Set<String>): String? {
        return names.firstOrNull { it in known }
    }
}
