package de.tillmaessen.fernanzeiger.proto

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SeqGateTest {
    @Test
    fun aGapOrReplayDoesNotAdvance() {
        val gate = SeqGate()
        assertEquals(1L, gate.peek())
        assertTrue(gate.observe(1))
        assertFalse(gate.observe(3))
        assertEquals(2L, gate.peek())
        assertFalse(gate.observe(1))
        assertEquals(2L, gate.issue())
        assertEquals(3L, gate.peek())
    }
}
