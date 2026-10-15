package de.tillmaessen.fernanzeiger

import java.util.Locale

/** Strings drawn on the panel. The approved design is German. */
object FrameLabels {
    const val APP_NAME = "Fernanzeiger"
    const val EMPTY = "Kein Template geladen"
    const val ON = "An"
    const val OFF = "Aus"
    const val UNAVAILABLE = "—"
    const val DIMMER_HINT = "Dimmbar · Tippen auf Wert öffnet Regler"
    const val SCENE = "Szene"
    const val BRIGHTNESS = "Helligkeit"
    const val PRESETS = "Voreinstellungen"
    const val OVERVIEW = "Alles"
    const val HIDDEN = "Versteckt"
    const val TODO = "TODO"
    const val LIGHT = "Licht"
    const val SWITCH = "Schalter"
    const val ENTITY = "Entität"
    const val KIND = "Art"
    const val STATE = "Zustand"

    const val CONNECTING = "connecting"
    const val CONNECTED = "connected"
    const val DISCONNECTED = "disconnected"

    fun entities(count: Int): String {
        return if (count == 1) "1 entity" else "$count entities"
    }

    fun kindTitle(kind: String): String {
        return when (kind) {
            "weather" -> "Wetter"
            "calendar" -> "Termine"
            "scene", "scene_bar" -> SCENE
            "cover", "cover_group" -> "Rollo"
            "todo" -> "Liste"
            "climate" -> "Klima"
            "sensor" -> "Sensor"
            "clock" -> "Uhr"
            "light" -> LIGHT
            "switch" -> SWITCH
            else -> kind
        }
    }

    fun overviewCaption(total: Int, hidden: Int): String {
        val pages = if (total == 1) "1 Seite" else "$total Seiten"
        val hiddenPart = if (hidden == 0) "" else " · $hidden versteckt"
        return "$pages$hiddenPart · Tippen zum Öffnen"
    }

    fun upper(text: String): String = text.uppercase(Locale.GERMANY)
}
