package de.tillmaessen.fernanzeiger.proto

import de.tillmaessen.fernanzeiger.template.FrameTemplate

class ProtocolException(message: String) : IllegalArgumentException(message)

const val PROTOCOL_VERSION = 1

/** hello.features: the frame reads `template.idle.doze_s` and `template.night.*` and rests the panel by them. */
const val FEATURE_REST = "rest"
const val FEATURE_ENTITY_UNITS = "entity_units"
const val CALL_SERVICE = "call_service"

enum class EntityKind(val wire: String) {
    Light("light"),
    Switch("switch"),
    Sensor("sensor"),
    BinarySensor("binary_sensor"),
    Climate("climate"),
    Scene("scene"),
    Cover("cover"),
    Fan("fan"),
    Todo("todo"),
    ;

    companion object {
        fun fromWire(value: String): EntityKind = entries.wire(value, "entity kind")

        /** A kind this build does not know. The entity is skipped, not the whole message. */
        fun fromWireOrNull(value: String): EntityKind? = entries.firstOrNull { it.wire == value }
    }
}

enum class AlertLevel(val wire: String) {
    Info("info"),
    Nudge("nudge"),
    Urgent("urgent"),
    ;

    companion object {
        fun fromWire(value: String): AlertLevel = entries.wire(value, "alert level")
    }
}

enum class MessagePriority(val wire: String) {
    Info("info"),
    Normal("normal"),
    Important("important"),
    Critical("critical"),
    ;

    companion object {
        fun fromWire(value: String): MessagePriority = entries.wire(value, "priority")
    }
}

enum class MessageSurface(val wire: String) {
    Badge("badge"),
    Bubble("bubble"),
    Takeover("takeover"),
    ;

    companion object {
        fun fromWire(value: String): MessageSurface = entries.wire(value, "surface")
    }
}

enum class ClearReason(val wire: String) {
    Ack("ack"),
    Expired("expired"),
    Deleted("deleted"),
    Replaced("replaced"),
    ;

    companion object {
        fun fromWire(value: String): ClearReason = entries.wire(value, "reason")
    }
}

enum class ClockMode(val wire: String) {
    Auto("auto"),
    Large("large"),
    Small("small"),
    Hidden("hidden"),
    ;

    companion object {
        fun fromWire(value: String): ClockMode = entries.wire(value, "clock")
    }
}

data class Look(val x: Double, val y: Double)

enum class NightMode(val wire: String) {
    Auto("auto"),
    On("on"),
    Off("off"),
    ;

    companion object {
        fun fromWire(value: String): NightMode = entries.wire(value, "night_mode")
    }
}

enum class ErrorCode(val wire: String) {
    VersionMismatch("version_mismatch"),
    InconsistentVersion("inconsistent_version"),
    ReservedSeq("reserved_seq"),
    Malformed("malformed"),
    UnknownType("unknown_type"),
    UnknownCommand("unknown_command"),
    WrongDirection("wrong_direction"),
    SeqGap("seq_gap"),
    ;

    companion object {
        fun fromWire(value: String): ErrorCode = entries.wire(value, "error code")
    }
}

data class Screen(val width: Int, val height: Int)

data class EntityState(
    val id: String,
    val kind: EntityKind,
    val name: String,
    val state: String,
    val brightness: Int? = null,
    /** Tenths of a degree. 206 is 20.6°. */
    val currentTemperature: Int? = null,
    val targetTemperature: Int? = null,
    val hvacAction: String? = null,
    /** Cover `current_position`, 0 (closed) to 100 (open). */
    val position: Int? = null,
    /** Sensor `unit_of_measurement`: `°C`, `%`, `W`. */
    val unit: String? = null,
    /** Sensor or binary sensor kind: `temperature`, `door`. */
    val deviceClass: String? = null,
)

data class ForecastSlot(
    val at: String,
    val temperature: Int?,
    val condition: String,
    val precipitation: Int? = null,
    /** Daily low, tenths of a degree. */
    val low: Int? = null,
)

data class ForecastReport(
    val entityId: String,
    val condition: String,
    val temperature: Int?,
    val unit: String?,
    val daily: List<ForecastSlot>,
    val hourly: List<ForecastSlot>,
)

data class CalendarEvent(
    val entityId: String,
    val summary: String,
    val startMs: Long,
    val endMs: Long,
    val allDay: Boolean,
)

data class Layout(val id: String)

sealed class Message {
    abstract val t: String

    data class Hello(
        val frameId: String,
        val appVersion: String,
        val protocolVersion: Int,
        val screen: Screen,
        /** What this client can do beyond the v1 baseline. The frame sends none today. */
        val features: List<String> = emptyList(),
    ) : Message() {
        override val t: String = "hello"
    }

    data class Command(
        val requestId: String,
        val name: String,
        val entityId: String,
        val service: String,
        val data: Map<String, JsonValue>,
    ) : Message() {
        override val t: String = "command"
    }

    data class Snapshot(
        val entities: List<EntityState>,
        val layout: Layout,
    ) : Message() {
        override val t: String = "snapshot"
    }

    data class EntityDelta(
        val entities: List<EntityState>,
    ) : Message() {
        override val t: String = "entity_delta"
    }

    data class Ack(
        val requestId: String,
        val ok: Boolean,
        val error: String? = null,
    ) : Message() {
        override val t: String = "ack"
    }

    data class Alert(
        val level: AlertLevel,
        val title: String,
        val text: String,
        val ttlMs: Long? = null,
    ) : Message() {
        override val t: String = "alert"
    }

    data class Config(
        val nightMode: NightMode,
        val template: FrameTemplate? = null,
        /** The screen profile the hub chose. Sent only to a frame that listed `layout_profile`. */
        val profile: String? = null,
    ) : Message() {
        override val t: String = "config"
    }

    data class Forecast(
        val reports: List<ForecastReport>,
    ) : Message() {
        override val t: String = "forecast"
    }

    data class Calendar(
        val events: List<CalendarEvent>,
    ) : Message() {
        override val t: String = "calendar"
    }

    data class Theme(
        val id: String,
        val background: String,
        val foreground: String,
        val accent: String,
    ) : Message() {
        override val t: String = "theme"
    }

    data class Assistant(
        val preset: String? = null,
        val sequence: String? = null,
        val look: Look? = null,
        val clock: ClockMode? = null,
    ) : Message() {
        override val t: String = "assistant"
    }

    data class MessageShow(
        val id: String,
        val text: String,
        val title: String? = null,
        val priority: MessagePriority,
        val surface: MessageSurface,
        val sender: String,
        val showMs: Long? = null,
        val unread: Int,
        val eyes: String? = null,
        val coalesced: Boolean = false,
    ) : Message() {
        override val t: String = "message_show"
    }

    data class MessageClear(
        val id: String,
        val reason: ClearReason,
    ) : Message() {
        override val t: String = "message_clear"
    }

    data class MessageAck(
        val id: String,
    ) : Message() {
        override val t: String = "message_ack"
    }

    // Hub → frame, only to frames that listed "audio_out". This client is display-only and ignores it.
    data class PlaySound(
        val sound: String,
        val priority: MessagePriority? = null,
    ) : Message() {
        override val t: String = "play_sound"
    }

    // Hub → frame, only to audio_out frames: binary PCM frames follow until SpeakDone.
    // This client is display-only and ignores them.
    data class SpeakStart(
        val text: String? = null,
    ) : Message() {
        override val t: String = "speak_start"
    }

    object SpeakDone : Message() {
        override val t: String = "speak_done"
    }

    data class Event(
        val name: String,
        val widgetId: String,
    ) : Message() {
        override val t: String = "event"
    }

    data class Error(
        val code: ErrorCode,
        val text: String,
        val peerV: Int? = null,
    ) : Message() {
        override val t: String = "error"
    }

    data class Pair(
        val code: String,
    ) : Message() {
        override val t: String = "pair"
    }

    data class PairingPending(
        val expiresInS: Long,
    ) : Message() {
        override val t: String = "pairing_pending"
    }

    data class PairingFailed(
        val reason: String,
        val attemptsLeft: Int,
    ) : Message() {
        override val t: String = "pairing_failed"
    }

    data class Paired(
        val token: String,
    ) : Message() {
        override val t: String = "paired"
    }

    object PairingExpired : Message() {
        override val t: String = "pairing_expired"
    }
}

data class Envelope(
    val v: Int,
    val seq: Long,
    val message: Message,
) {
    val t: String get() = message.t
}

private fun <E> List<E>.wire(value: String, label: String): E where E : Enum<E> {
    val match = firstOrNull { entry ->
        val wire = when (entry) {
            is EntityKind -> entry.wire
            is AlertLevel -> entry.wire
            is NightMode -> entry.wire
            is ClockMode -> entry.wire
            is MessagePriority -> entry.wire
            is MessageSurface -> entry.wire
            is ClearReason -> entry.wire
            is ErrorCode -> entry.wire
            else -> throw ProtocolException("not a wire enum")
        }
        wire == value
    }
    return match ?: throw ProtocolException("unknown $label $value")
}
