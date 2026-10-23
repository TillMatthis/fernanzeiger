package de.tillmaessen.fernanzeiger

/**
 * Delay before the next dial. Doubles until [capMs], then stays there.
 * A successful open calls [reset].
 */
class ReconnectBackoff(
    private val initialMs: Long = INITIAL_MS,
    private val factor: Int = FACTOR,
    private val capMs: Long = CAP_MS,
) {
    private var current: Long = initialMs

    fun nextDelayMs(): Long {
        val delay = current
        val grown = current * factor.toLong()
        current = if (grown > capMs) capMs else grown
        return delay
    }

    fun reset() {
        current = initialMs
    }

    companion object {
        const val INITIAL_MS: Long = 1_000
        const val FACTOR: Int = 2
        const val CAP_MS: Long = 30_000
    }
}
