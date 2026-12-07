package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SliderThrottleTest {
    @Test
    fun movesInsideTheWindowAreDropped() {
        val throttle = SliderThrottle(intervalMs = 150)
        assertEquals(10, throttle.onMove(0, 10))
        assertNull(throttle.onMove(100, 40))
        assertEquals(80, throttle.onMove(150, 80))
        assertNull(throttle.onMove(200, 90))
    }

    @Test
    fun releaseSendsEvenInsideTheWindow() {
        val throttle = SliderThrottle(intervalMs = 150)
        assertEquals(10, throttle.onMove(1_000, 10))
        assertEquals(64, throttle.onRelease(1_010, 64))
    }

    @Test
    fun resetAllowsTheNextMoveImmediately() {
        val throttle = SliderThrottle(intervalMs = 150)
        assertEquals(10, throttle.onMove(0, 10))
        throttle.reset()
        assertEquals(12, throttle.onMove(1, 12))
    }
}
