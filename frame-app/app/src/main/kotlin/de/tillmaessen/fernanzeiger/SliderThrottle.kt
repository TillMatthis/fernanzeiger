package de.tillmaessen.fernanzeiger

/**
 * Sends a dimmer level at most every [intervalMs] while the finger moves,
 * and always once more when the finger lifts.
 */
class SliderThrottle(private val intervalMs: Long = INTERVAL_MS) {
    private var lastSentAt = Long.MIN_VALUE

    /** The value to send, or null when this sample is inside the interval. */
    fun onMove(nowMs: Long, value: Int): Int? {
        if (lastSentAt != Long.MIN_VALUE && nowMs - lastSentAt < intervalMs) {
            return null
        }
        lastSentAt = nowMs
        return value
    }

    /** The settled value. This is sent even when the last move was recent. */
    fun onRelease(nowMs: Long, value: Int): Int {
        lastSentAt = nowMs
        return value
    }

    fun reset() {
        lastSentAt = Long.MIN_VALUE
    }

    companion object {
        const val INTERVAL_MS = 150L
    }
}
