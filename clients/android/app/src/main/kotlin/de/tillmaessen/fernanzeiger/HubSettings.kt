package de.tillmaessen.fernanzeiger

import okhttp3.OkHttpClient
import java.util.concurrent.TimeUnit

/**
 * Frame identity and the OkHttp client. The hub URL comes from mDNS
 * (`_fernanzeiger._tcp`) or from the manual address saved in [HubPrefs].
 */
object HubSettings {
    const val FRAME_ID = "kueche-flur"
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
