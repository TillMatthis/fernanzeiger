package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class HubSocketTest {
    @Test
    fun placeholderIsNamedAndDisconnected() {
        val hub = HubSocket()
        assertEquals("Fernanzeiger", FrameLabels.APP_NAME)
        assertEquals("not connected", FrameLabels.NOT_CONNECTED)
        assertEquals(FrameLabels.NOT_CONNECTED, LinkStatus.NotConnected.label)
        assertEquals(LinkStatus.NotConnected, hub.status())
        assertTrue(hub.isIdle())
    }
}
