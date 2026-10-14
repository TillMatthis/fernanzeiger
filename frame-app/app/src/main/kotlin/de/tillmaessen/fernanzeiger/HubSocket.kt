package de.tillmaessen.fernanzeiger

import okhttp3.OkHttpClient

/**
 * Outbound connection to the hub.
 *
 * OkHttp is the only network stack this app uses. The socket is not opened yet.
 */
class HubSocket(
    private val client: OkHttpClient = OkHttpClient(),
) {
    fun status(): LinkStatus = LinkStatus.NotConnected

    fun isIdle(): Boolean = client.connectionPool.connectionCount() == 0
}
