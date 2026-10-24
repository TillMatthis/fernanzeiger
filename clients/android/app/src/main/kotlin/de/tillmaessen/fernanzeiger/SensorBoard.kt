package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState

/** One sensor or binary sensor as the hub reported it. [state] is Home Assistant's own text. */
data class SensorFace(
    val entityId: String,
    val name: String,
    val state: String,
    val unit: String?,
    val deviceClass: String?,
    val binary: Boolean,
)

/** What a sensor tile shows. */
data class SensorReading(
    /** `21,5`, `1.523`, `Offen`, `—`. */
    val value: String,
    /** `°C`. Empty for a word, a text state without a unit, and `—`. */
    val unit: String,
    /** A binary sensor that is on: the tile lights up. */
    val active: Boolean,
    /** Not reported, `unavailable` or `unknown`: the tile fades. */
    val unavailable: Boolean,
)

/**
 * The sensors and binary sensors the hub reported. They have no commands and nothing optimistic.
 * Ported to ESP32 as `fz/sensor.h`; both run `design/widgets/conformance/sensor.json`.
 */
class SensorBoard {
    private val sensors = LinkedHashMap<String, SensorFace>()

    fun applySnapshot(entities: List<EntityState>) {
        sensors.clear()
        applyDelta(entities)
    }

    fun applyDelta(entities: List<EntityState>) {
        for (entity in entities) {
            val binary = entity.kind == EntityKind.BinarySensor
            if (entity.kind != EntityKind.Sensor && !binary) {
                continue
            }
            sensors[entity.id] = SensorFace(entity.id, entity.name, entity.state, entity.unit, entity.deviceClass, binary)
        }
    }

    fun faces(): Map<String, SensorFace> = sensors.toMap()
}

/** The rules of the sensor tile: `design/widgets/sensor.md`. */
object Sensors {
    /** A state with more digits than this is shown as the text it is. */
    private const val MAX_DIGITS = 15

    private class Decimal(val negative: Boolean, val scaled: Long, val scale: Int)

    private fun pow10(n: Int): Long {
        var out = 1L
        repeat(n) { out *= 10L }
        return out
    }

    /** `-?digits(.digits)?` and nothing else. */
    private fun parse(state: String): Decimal? {
        var at = 0
        var negative = false
        if (at < state.length && state[at] == '-') {
            negative = true
            at++
        }
        var digits = 0
        var point = false
        var scale = 0
        var scaled = 0L
        while (at < state.length) {
            val c = state[at]
            if (c == '.' && !point && digits > 0) {
                point = true
                if (at + 1 >= state.length) {
                    return null // "5."
                }
                at++
                continue
            }
            if (c < '0' || c > '9') {
                return null
            }
            if (++digits > MAX_DIGITS) {
                return null
            }
            scaled = scaled * 10 + (c - '0')
            if (point) {
                scale++
            }
            at++
        }
        if (digits == 0) {
            return null
        }
        return Decimal(negative && scaled != 0L, scaled, scale)
    }

    /** [value] at [decimals] places, half away from zero. */
    private fun roundTo(value: Decimal, decimals: Int): Decimal {
        var scaled = value.scaled
        if (value.scale > decimals) {
            val divisor = pow10(value.scale - decimals)
            var whole = scaled / divisor
            if ((scaled % divisor) * 2 >= divisor) {
                whole++
            }
            scaled = whole
        } else if (value.scale < decimals) {
            scaled *= pow10(decimals - value.scale)
        }
        return Decimal(value.negative && scaled != 0L, scaled, decimals)
    }

    private fun show(value: Decimal): String {
        val unit = pow10(value.scale)
        val whole = (value.scaled / unit).toString()
        val out = StringBuilder()
        if (value.negative) {
            out.append('-')
        }
        for (i in whole.indices) {
            if (i > 0 && (whole.length - i) % 3 == 0) {
                out.append('.')
            }
            out.append(whole[i])
        }
        if (value.scale > 0) {
            out.append(',')
            out.append((value.scaled % unit).toString().padStart(value.scale, '0'))
        }
        return out.toString()
    }

    /**
     * The state as a German number: `1523.4` is `1.523` and `21.5` is `21,5`. [decimals] is
     * `options.decimals` (0 to 3). Without it the state's own decimals count, at most one, and a
     * value of 1000 or more has none. Null when the state is not a plain decimal number.
     */
    fun number(state: String, decimals: Int?): String? {
        val parsed = parse(state) ?: return null
        if (decimals != null) {
            return show(roundTo(parsed, decimals.coerceIn(0, 3)))
        }
        var shown = roundTo(parsed, minOf(parsed.scale, 1))
        if (shown.scaled / pow10(shown.scale) >= 1000) {
            shown = roundTo(parsed, 0)
        }
        return show(shown)
    }

    private fun unusable(state: String): Boolean = state.isEmpty() || state == "unavailable" || state == "unknown"

    private fun binaryWords(deviceClass: String?): Pair<String, String> {
        return when (deviceClass) {
            "door", "window", "garage_door", "opening", "lock" -> "Offen" to "Zu"
            "motion", "moving" -> "Bewegung" to "Ruhe"
            "occupancy" -> "Belegt" to "Frei"
            "moisture" -> "Nass" to "Trocken"
            "smoke" -> "Rauch" to "OK"
            "battery" -> "Schwach" to "OK"
            "connectivity" -> "Online" to "Offline"
            "problem" -> "Problem" to "OK"
            else -> FrameLabels.ON to FrameLabels.OFF
        }
    }

    /** [unit] is `options.unit`: when present it replaces the entity's unit, and an empty one hides it. */
    fun reading(face: SensorFace?, unit: String?, decimals: Int?): SensorReading {
        if (face == null || unusable(face.state)) {
            return SensorReading(FrameLabels.UNAVAILABLE, "", active = false, unavailable = true)
        }
        if (face.binary) {
            val (on, off) = binaryWords(face.deviceClass)
            return when (face.state) {
                "on" -> SensorReading(on, "", active = true, unavailable = false)
                "off" -> SensorReading(off, "", active = false, unavailable = false)
                else -> SensorReading(FrameLabels.UNAVAILABLE, "", active = false, unavailable = true)
            }
        }
        return SensorReading(
            value = number(face.state, decimals) ?: face.state,
            unit = unit ?: face.unit.orEmpty(),
            active = false,
            unavailable = false,
        )
    }

    /** A Lucide name by device class. */
    fun icon(face: SensorFace?): String {
        return when (face?.deviceClass) {
            "temperature" -> "thermometer"
            "humidity", "moisture" -> "droplet"
            "power", "energy", "voltage", "current" -> "zap"
            "illuminance" -> "sun"
            "door", "window", "garage_door", "opening", "lock" -> "door-open"
            "motion", "moving", "occupancy", "presence" -> "activity"
            else -> "gauge"
        }
    }

    /** Pixels between the value and its unit: 2 for % and degrees, which hug the number, else 6. */
    fun unitGap(unit: String): Float = if (unit == "%" || unit.startsWith("°")) 2f else 6f

    /** The details sheet's lines: `Zustand: 21,5 °C` and, when Home Assistant names one, `Klasse: temperature`. */
    fun detailLines(face: SensorFace?, reading: SensorReading): List<String> {
        val state = if (reading.unit.isEmpty()) reading.value else "${reading.value} ${reading.unit}"
        val lines = arrayListOf("${FrameLabels.STATE}: $state")
        face?.deviceClass?.let { lines.add("${FrameLabels.CLASS}: $it") }
        return lines
    }
}
