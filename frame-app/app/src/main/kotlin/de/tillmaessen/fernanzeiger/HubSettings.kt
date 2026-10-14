package de.tillmaessen.fernanzeiger

import okhttp3.OkHttpClient
import java.util.concurrent.TimeUnit

/**
 * Where this build dials. mDNS replaces [HUB_URL]. The address is a LAN
 * literal on purpose: discovery is not in this build.
 */
object HubSettings {
    const val HUB_URL = "ws://10.0.0.1:8787/frame"
    const val FRAME_ID = "frame-1"
    const val APP_VERSION = "0.1.0"
    const val PING_INTERVAL_SECONDS = 20L
    const val SCREEN_WIDTH = 1280
    const val SCREEN_HEIGHT = 800

    fun newClient(): OkHttpClient {
        return OkHttpClient.Builder()
            .pingInterval(PING_INTERVAL_SECONDS, TimeUnit.SECONDS)
            .build()
    }
}
