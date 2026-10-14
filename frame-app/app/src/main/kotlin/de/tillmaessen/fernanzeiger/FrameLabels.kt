package de.tillmaessen.fernanzeiger

/** Strings drawn on the panel. */
object FrameLabels {
    const val APP_NAME = "Fernanzeiger"
    const val CONNECTING = "connecting"
    const val CONNECTED = "connected"
    const val DISCONNECTED = "disconnected"

    const val NO_TILES = "No tiles in the hub layout"

    fun entities(count: Int): String {
        return if (count == 1) "1 entity" else "$count entities"
    }

    fun value(on: Boolean): String = if (on) "On" else "Off"
}
