package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class HubAddressTest {
    @Test
    fun manualUrlBeatsDiscovery() {
        assertEquals(
            "ws://192.0.2.20:8787/frame",
            HubAddress.choose(
                " ws://192.0.2.20:8787/frame ",
                "ws://192.0.2.5:8787/frame",
            ),
        )
        assertEquals(
            "ws://192.0.2.12:8787/frame",
            HubAddress.choose("  ", "ws://192.0.2.12:8787/frame"),
        )
        assertEquals(
            "ws://192.0.2.12:8787/frame",
            HubAddress.choose(null, "ws://192.0.2.12:8787/frame"),
        )
        assertNull(HubAddress.choose(null, " "))
    }

    @Test
    fun websocketUrlBracketsIpv6AndKeepsTheFramePath() {
        assertEquals(
            "ws://192.0.2.20:8787/frame",
            HubAddress.websocketUrl("192.0.2.20", 8787),
        )
        assertEquals(
            "ws://[fe80::1]:8787/frame",
            HubAddress.websocketUrl("fe80::1", 8787),
        )
        assertEquals(
            "ws://192.0.2.20:8787/frame",
            HubAddress.websocketUrl("192.0.2.20", 8787, "frame"),
        )
    }

    @Test
    fun manualUrlMustBeWebSocketOrEmpty() {
        assertTrue(HubAddress.isManualUrl(""))
        assertTrue(HubAddress.isManualUrl("ws://192.0.2.20:8787/frame"))
        assertTrue(HubAddress.isManualUrl("wss://hub.example/frame"))
        assertFalse(HubAddress.isManualUrl("http://192.0.2.20:8787/frame"))
    }

    @Test
    fun serviceTypeIgnoresATrailingDotAndLocalSuffix() {
        assertTrue(HubAddress.sameServiceType("_fernanzeiger._tcp"))
        assertTrue(HubAddress.sameServiceType("_fernanzeiger._tcp.local."))
        assertFalse(HubAddress.sameServiceType("_other._tcp."))
    }
}
