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
    const val COVER_OPEN = "Offen"
    const val COVER_CLOSED = "Zu"
    const val COVER_OPENING = "Öffnet"
    const val COVER_CLOSING = "Schließt"
    const val COVER_UP = "Auf"
    const val COVER_STOP = "Stopp"
    const val COVER_DOWN = "Zu"
    const val BRIGHTNESS = "Helligkeit"
    const val PRESETS = "Voreinstellungen"
    const val COLOR = "Farbe"
    const val BLINDS = "Rollo"
    const val ROOM = "Raum"
    const val COVER_LINE_OPEN = "Rollo offen"
    const val COVER_LINE_CLOSED = "Rollo zu"
    const val COVER_LINE_OPENING = "Rollo öffnet"
    const val COVER_LINE_CLOSING = "Rollo schließt"
    const val OVERVIEW = "Alles"
    const val HIDDEN = "Versteckt"
    const val TODO = "TODO"
    const val LIGHT = "Licht"
    const val SWITCH = "Schalter"
    const val ENTITY = "Entität"
    const val KIND = "Art"
    const val STATE = "Zustand"
    const val CLASS = "Klasse"
    const val MODE = "Modus"
    const val TARGET = "Soll"
    const val CURRENT = "Ist"

    /**
     * One line when [text] fits, otherwise the last words drop to a second line.
     * Scene names such as "Guten Morgen" use this on a 1×1 tile.
     */
    fun wrapTwo(text: String, fits: (String) -> Boolean): List<String> {
        if (text.isEmpty() || fits(text)) {
            return listOf(text)
        }
        val words = text.split(' ').filter { it.isNotEmpty() }
        if (words.size <= 1) {
            return listOf(text)
        }
        var count = words.size - 1
        while (count > 1 && !fits(words.take(count).joinToString(" "))) {
            count--
        }
        return listOf(
            words.take(count).joinToString(" "),
            words.drop(count).joinToString(" "),
        )
    }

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
            "sensor", "binary_sensor" -> "Sensor"
            "clock" -> "Uhr"
            "light" -> LIGHT
            "switch" -> SWITCH
            "room" -> ROOM
            else -> kind
        }
    }

    fun coverLine(motion: CoverMotion?): String {
        return when (motion) {
            CoverMotion.Open -> COVER_LINE_OPEN
            CoverMotion.Closed -> COVER_LINE_CLOSED
            CoverMotion.Opening -> COVER_LINE_OPENING
            CoverMotion.Closing -> COVER_LINE_CLOSING
            CoverMotion.Unavailable, null -> UNAVAILABLE
        }
    }

    fun overviewCaption(total: Int, hidden: Int): String {
        val pages = if (total == 1) "1 Seite" else "$total Seiten"
        val hiddenPart = if (hidden == 0) "" else " · $hidden versteckt"
        return "$pages$hiddenPart · Tippen zum Öffnen"
    }

    fun upper(text: String): String = text.uppercase(Locale.GERMANY)
}
