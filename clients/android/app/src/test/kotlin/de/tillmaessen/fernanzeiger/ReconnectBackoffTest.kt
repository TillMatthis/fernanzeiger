package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Test

class ReconnectBackoffTest {
    @Test
    fun doublesUntilTheCapThenResets() {
        val backoff = ReconnectBackoff()
        assertEquals(
            listOf(1_000L, 2_000L, 4_000L, 8_000L, 16_000L, 30_000L, 30_000L),
            List(7) { backoff.nextDelayMs() },
        )
        backoff.reset()
        assertEquals(1_000L, backoff.nextDelayMs())
    }

    @Test
    fun aCustomCapStopsTheGrowth() {
        val backoff = ReconnectBackoff(initialMs = 100, factor = 2, capMs = 250)
        assertEquals(listOf(100L, 200L, 250L, 250L), List(4) { backoff.nextDelayMs() })
    }
}
