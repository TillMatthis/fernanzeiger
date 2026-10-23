package de.tillmaessen.fernanzeiger.proto

/**
 * Per-direction sequence counter. The first value is 1.
 * A gap or a replay leaves the counter where it was.
 */
class SeqGate {
    private var next: Long = 1

    fun peek(): Long = next

    fun issue(): Long {
        val seq = next
        next += 1
        return seq
    }

    fun observe(seq: Long): Boolean {
        if (seq != next) {
            return false
        }
        next += 1
        return true
    }
}
