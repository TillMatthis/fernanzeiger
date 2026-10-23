package de.tillmaessen.fernanzeiger.assistant

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class MessageLayoutTest {
    @Test
    fun clockHidesBeforeTheBubbleGrows() {
        assertEquals(1f, MessageLayout.clockScale(0L), 0.001f)
        assertEquals(0f, MessageLayout.clockScale(MessageLayout.CLOCK_HIDE_MS), 0.001f)
        assertEquals(0f, MessageLayout.bubbleFraction(MessageLayout.CLOCK_HIDE_MS), 0.001f)
        assertEquals(0f, MessageLayout.bubbleFraction(299L), 0.001f)
        assertEquals(MessageLayout.BUBBLE_FROM, MessageLayout.bubbleFraction(MessageLayout.BUBBLE_START_MS), 0.001f)
        val done = MessageLayout.BUBBLE_START_MS + MessageLayout.BUBBLE_GROW_MS
        assertEquals(1f, MessageLayout.bubbleFraction(done), 0.001f)
        assertTrue(MessageLayout.CLOCK_HIDE_MS < MessageLayout.BUBBLE_START_MS)
    }

    @Test
    fun bubbleShowTimesFollowThePriorities() {
        assertEquals(12_000L, MessageLayout.showMs("normal", "bubble"))
        assertEquals(30_000L, MessageLayout.showMs("important", "bubble"))
        assertEquals(null, MessageLayout.showMs("critical", "takeover"))
        assertEquals(null, MessageLayout.showMs("info", "badge"))
    }
}
