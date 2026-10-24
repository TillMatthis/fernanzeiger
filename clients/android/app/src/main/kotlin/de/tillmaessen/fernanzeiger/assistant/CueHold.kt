package de.tillmaessen.fernanzeiger.assistant

/**
 * How long the state of a cue from the hub lasts before the assistant is neutral again: the `returnMs`
 * of the cue's preset or sequence, the longer of the two; 0 when there is none, and the state then lasts
 * until the next cue. `design/motion/conformance/holds.json` runs against this and `fz/assistant.h`.
 */
object CueHold {
    fun holdMs(doc: AssistantMotion, preset: String?, sequence: String?): Long {
        val fromPreset = preset?.let { doc.presets[it]?.returnMs } ?: 0L
        val fromSequence = sequence?.let { doc.sequences[it]?.returnMs } ?: 0L
        return maxOf(fromPreset, fromSequence)
    }
}
