package de.tillmaessen.fernanzeiger

/**
 * Hub address helpers that do not touch Android.
 *
 * mDNS service type is `_fernanzeiger._tcp`. A saved manual URL wins over discovery.
 */
object HubAddress {
    const val SERVICE_TYPE = "_fernanzeiger._tcp."
    const val PREF_NAME = "fernanzeiger"
    const val PREF_HUB_URL = "hub_url"

    fun websocketUrl(host: String, port: Int, path: String = "/frame"): String {
        val formatted = if (host.contains(':') && !host.startsWith("[")) "[$host]" else host
        val normalized = if (path.startsWith("/")) path else "/$path"
        return "ws://$formatted:$port$normalized"
    }

    /** A non-blank manual URL is used as written. Otherwise the discovered URL. */
    fun choose(manual: String?, discovered: String?): String? {
        val saved = manual?.trim().orEmpty()
        if (saved.isNotEmpty()) {
            return saved
        }
        val found = discovered?.trim().orEmpty()
        return found.ifEmpty { null }
    }

    /** Empty means "discover". Anything else must be `ws://` or `wss://`. */
    fun isManualUrl(value: String): Boolean {
        val trimmed = value.trim()
        return trimmed.isEmpty() || trimmed.startsWith("ws://") || trimmed.startsWith("wss://")
    }

    fun sameServiceType(actual: String): Boolean {
        return normalizeType(actual) == normalizeType(SERVICE_TYPE)
    }

    fun normalizeType(type: String): String {
        return type.trim().trimEnd('.').removeSuffix(".local")
    }
}
