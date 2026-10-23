package de.tillmaessen.fernanzeiger.proto

import org.json.JSONArray
import org.json.JSONObject

/** Free-form JSON, used for `command.data`. */
sealed class JsonValue {
    data object Null : JsonValue()

    data class Bool(val value: Boolean) : JsonValue()

    data class Num(val value: Long) : JsonValue()

    data class Decimal(val value: Double) : JsonValue()

    data class Text(val value: String) : JsonValue()

    data class Obj(val fields: Map<String, JsonValue>) : JsonValue()

    data class Arr(val items: List<JsonValue>) : JsonValue()
}

internal fun jsonValueOf(value: Any?): JsonValue {
    return when (value) {
        null, JSONObject.NULL -> JsonValue.Null
        is Boolean -> JsonValue.Bool(value)
        is Int -> JsonValue.Num(value.toLong())
        is Long -> JsonValue.Num(value)
        is Double -> {
            if (value.isFinite() && value % 1.0 == 0.0) {
                JsonValue.Num(value.toLong())
            } else {
                JsonValue.Decimal(value)
            }
        }
        is String -> JsonValue.Text(value)
        is JSONObject -> JsonValue.Obj(value.toFieldMap())
        is JSONArray -> JsonValue.Arr((0 until value.length()).map { jsonValueOf(value.get(it)) })
        else -> throw ProtocolException("unsupported JSON value ${value.javaClass.name}")
    }
}

internal fun JSONObject.toFieldMap(): Map<String, JsonValue> {
    val fields = linkedMapOf<String, JsonValue>()
    val names = keys()
    while (names.hasNext()) {
        val name = names.next()
        fields[name] = jsonValueOf(get(name))
    }
    return fields
}

internal fun JsonValue.toOrgJson(): Any {
    return when (this) {
        JsonValue.Null -> JSONObject.NULL
        is JsonValue.Bool -> value
        is JsonValue.Num -> value
        is JsonValue.Decimal -> value
        is JsonValue.Text -> value
        is JsonValue.Obj -> JSONObject().also { obj ->
            fields.forEach { (key, item) -> obj.put(key, item.toOrgJson()) }
        }
        is JsonValue.Arr -> JSONArray().also { array ->
            items.forEach { array.put(it.toOrgJson()) }
        }
    }
}
