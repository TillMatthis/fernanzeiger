package de.tillmaessen.fernanzeiger.proto

import org.json.JSONArray
import org.json.JSONObject

/** Read and write v1 envelopes. Accepts version 1 only. */
object ProtocolJson {
    fun parse(raw: String): Envelope {
        val root = try {
            JSONObject(raw)
        } catch (err: Exception) {
            throw ProtocolException(err.message ?: "malformed JSON")
        }
        root.requireFields(setOf("t", "v", "seq", "body"), setOf("t", "v", "seq", "body"))
        val version = root.requireInt("v")
        if (version != PROTOCOL_VERSION) {
            throw ProtocolException("unsupported protocol version $version")
        }
        val seq = root.requireLong("seq")
        if (seq < 1L) {
            throw ProtocolException("seq 0 is reserved")
        }
        val type = root.requireText("t")
        val body = root.getJSONObject("body")
        val message = parseBody(type, body)
        return Envelope(v = version, seq = seq, message = message)
    }

    /**
     * A message the hub sent. `hello` and `command` are `wrong_direction`
     * before the body is read. [parse] stays structural so fixtures round-trip.
     */
    fun parseFromHub(raw: String): Envelope {
        val root = try {
            JSONObject(raw)
        } catch (err: Exception) {
            throw ProtocolException(err.message ?: "malformed JSON")
        }
        val version = root.requireInt("v")
        if (version != PROTOCOL_VERSION) {
            throw ProtocolException("unsupported protocol version $version")
        }
        val type = root.requireText("t")
        if (type == "hello" || type == "command") {
            throw ProtocolException("wrong_direction")
        }
        return parse(raw)
    }

    fun toJson(envelope: Envelope): JSONObject {
        if (envelope.v != PROTOCOL_VERSION) {
            throw ProtocolException("unsupported protocol version ${envelope.v}")
        }
        if (envelope.seq < 1L) {
            throw ProtocolException("seq 0 is reserved")
        }
        return JSONObject()
            .put("t", envelope.t)
            .put("v", envelope.v)
            .put("seq", envelope.seq)
            .put("body", bodyOf(envelope.message))
    }

    private fun parseBody(type: String, body: JSONObject): Message {
        return when (type) {
            "hello" -> parseHello(body)
            "command" -> parseCommand(body)
            "snapshot" -> parseSnapshot(body)
            "entity_delta" -> parseEntityDelta(body)
            "ack" -> parseAck(body)
            "alert" -> parseAlert(body)
            "config" -> parseConfig(body)
            "theme" -> parseTheme(body)
            "error" -> parseError(body)
            else -> throw ProtocolException("unknown message type $type")
        }
    }

    private fun parseHello(body: JSONObject): Message.Hello {
        body.requireFields(
            setOf("frame_id", "app_version", "protocol_version", "screen"),
            setOf("frame_id", "app_version", "protocol_version", "screen"),
        )
        val screen = body.getJSONObject("screen")
        screen.requireFields(setOf("width", "height"), setOf("width", "height"))
        return Message.Hello(
            frameId = body.requireText("frame_id"),
            appVersion = body.requireText("app_version"),
            protocolVersion = body.requireInt("protocol_version"),
            screen = Screen(
                width = screen.requireInt("width").also { requirePositive("width", it) },
                height = screen.requireInt("height").also { requirePositive("height", it) },
            ),
        )
    }

    private fun parseCommand(body: JSONObject): Message.Command {
        body.requireFields(
            setOf("request_id", "name", "entity_id", "service", "data"),
            setOf("request_id", "name", "entity_id", "service", "data"),
        )
        val data = body.getJSONObject("data")
        return Message.Command(
            requestId = body.requireText("request_id"),
            name = body.requireText("name"),
            entityId = body.requireText("entity_id"),
            service = body.requireText("service"),
            data = data.toFieldMap(),
        )
    }

    private fun parseSnapshot(body: JSONObject): Message.Snapshot {
        body.requireFields(setOf("entities", "layout"), setOf("entities", "layout"))
        val layout = body.getJSONObject("layout")
        layout.requireFields(setOf("id"), setOf("id"))
        return Message.Snapshot(
            entities = body.getJSONArray("entities").entities(),
            layout = Layout(layout.requireText("id")),
        )
    }

    private fun parseEntityDelta(body: JSONObject): Message.EntityDelta {
        body.requireFields(setOf("entities"), setOf("entities"))
        return Message.EntityDelta(entities = body.getJSONArray("entities").entities())
    }

    private fun parseAck(body: JSONObject): Message.Ack {
        body.requireFields(setOf("request_id", "ok", "error"), setOf("request_id", "ok"))
        body.denyNull("error")
        val ok = body.getBoolean("ok")
        val error = if (body.has("error")) body.requireText("error") else null
        if (ok && error != null) {
            throw ProtocolException("ack error must be omitted when ok is true")
        }
        if (!ok && error == null) {
            throw ProtocolException("ack error is required when ok is false")
        }
        return Message.Ack(requestId = body.requireText("request_id"), ok = ok, error = error)
    }

    private fun parseAlert(body: JSONObject): Message.Alert {
        body.requireFields(setOf("level", "title", "text", "ttl_ms"), setOf("level", "title", "text"))
        body.denyNull("ttl_ms")
        val ttl = if (body.has("ttl_ms")) body.requireLong("ttl_ms") else null
        return Message.Alert(
            level = AlertLevel.fromWire(body.requireText("level")),
            title = body.requireText("title"),
            text = body.requireText("text"),
            ttlMs = ttl,
        )
    }

    private fun parseConfig(body: JSONObject): Message.Config {
        body.requireFields(setOf("night_mode", "tiles"), setOf("night_mode"))
        body.denyNull("tiles")
        return Message.Config(
            nightMode = NightMode.fromWire(body.requireText("night_mode")),
            tiles = if (body.has("tiles")) body.getJSONArray("tiles").tiles() else emptyList(),
        )
    }

    private fun parseTheme(body: JSONObject): Message.Theme {
        body.requireFields(
            setOf("id", "background", "foreground", "accent"),
            setOf("id", "background", "foreground", "accent"),
        )
        return Message.Theme(
            id = body.requireText("id"),
            background = body.requireColor("background"),
            foreground = body.requireColor("foreground"),
            accent = body.requireColor("accent"),
        )
    }

    private fun parseError(body: JSONObject): Message.Error {
        body.requireFields(setOf("code", "text", "peer_v"), setOf("code", "text"))
        body.denyNull("peer_v")
        val peer = if (body.has("peer_v")) body.requireInt("peer_v") else null
        return Message.Error(
            code = ErrorCode.fromWire(body.requireText("code")),
            text = body.requireText("text"),
            peerV = peer,
        )
    }

    private fun bodyOf(message: Message): JSONObject {
        return when (message) {
            is Message.Hello -> JSONObject()
                .put("frame_id", message.frameId)
                .put("app_version", message.appVersion)
                .put("protocol_version", message.protocolVersion)
                .put(
                    "screen",
                    JSONObject()
                        .put("width", message.screen.width)
                        .put("height", message.screen.height),
                )
            is Message.Command -> JSONObject()
                .put("request_id", message.requestId)
                .put("name", message.name)
                .put("entity_id", message.entityId)
                .put("service", message.service)
                .put("data", JSONObject().also { data ->
                    message.data.forEach { (key, value) -> data.put(key, value.toOrgJson()) }
                })
            is Message.Snapshot -> JSONObject()
                .put("entities", message.entities.toJsonArray())
                .put("layout", JSONObject().put("id", message.layout.id))
            is Message.EntityDelta -> JSONObject()
                .put("entities", message.entities.toJsonArray())
            is Message.Ack -> JSONObject()
                .put("request_id", message.requestId)
                .put("ok", message.ok)
                .also { obj -> message.error?.let { obj.put("error", it) } }
            is Message.Alert -> JSONObject()
                .put("level", message.level.wire)
                .put("title", message.title)
                .put("text", message.text)
                .also { obj -> message.ttlMs?.let { obj.put("ttl_ms", it) } }
            is Message.Config -> JSONObject()
                .put("night_mode", message.nightMode.wire)
                .put("tiles", message.tiles.toTileArray())
            is Message.Theme -> JSONObject()
                .put("id", message.id)
                .put("background", message.background)
                .put("foreground", message.foreground)
                .put("accent", message.accent)
            is Message.Error -> JSONObject()
                .put("code", message.code.wire)
                .put("text", message.text)
                .also { obj -> message.peerV?.let { obj.put("peer_v", it) } }
        }
    }
}

private fun JSONArray.entities(): List<EntityState> {
    return (0 until length()).map { index ->
        val entity = getJSONObject(index)
        entity.requireFields(
            setOf("id", "kind", "name", "state", "brightness"),
            setOf("id", "kind", "name", "state"),
        )
        entity.denyNull("brightness")
        EntityState(
            id = entity.requireText("id"),
            kind = EntityKind.fromWire(entity.requireText("kind")),
            name = entity.requireText("name"),
            state = entity.getString("state"),
            brightness = entity.optionalBrightness(),
        )
    }
}

private fun JSONArray.tiles(): List<Tile> {
    return (0 until length()).map { index ->
        val tile = getJSONObject(index)
        tile.requireFields(
            setOf("entity_id", "label", "kind"),
            setOf("entity_id", "label", "kind"),
        )
        Tile(
            entityId = tile.requireText("entity_id"),
            label = tile.requireText("label"),
            kind = TileKind.fromWire(tile.requireText("kind")),
        )
    }
}

private fun List<Tile>.toTileArray(): JSONArray {
    val array = JSONArray()
    for (tile in this) {
        array.put(
            JSONObject()
                .put("entity_id", tile.entityId)
                .put("label", tile.label)
                .put("kind", tile.kind.wire),
        )
    }
    return array
}

private fun JSONObject.optionalBrightness(): Int? {
    if (!has("brightness")) {
        return null
    }
    val value = requireInt("brightness")
    if (value !in 0..255) {
        throw ProtocolException("brightness is out of range")
    }
    return value
}

private fun List<EntityState>.toJsonArray(): JSONArray {
    val array = JSONArray()
    for (entity in this) {
        array.put(
            JSONObject()
                .put("id", entity.id)
                .put("kind", entity.kind.wire)
                .put("name", entity.name)
                .put("state", entity.state)
                .also { obj -> entity.brightness?.let { obj.put("brightness", it) } },
        )
    }
    return array
}

private fun JSONObject.requireFields(allowed: Set<String>, required: Set<String>) {
    val present = keys().asSequence().toSet()
    val unknown = present - allowed
    if (unknown.isNotEmpty()) {
        throw ProtocolException("unknown fields ${unknown.sorted().joinToString(",")}")
    }
    val missing = required - present
    if (missing.isNotEmpty()) {
        throw ProtocolException("missing fields ${missing.sorted().joinToString(",")}")
    }
}

private fun JSONObject.denyNull(name: String) {
    if (has(name) && isNull(name)) {
        throw ProtocolException("$name must be omitted, not null")
    }
}

private fun JSONObject.requireText(name: String): String {
    val value = get(name)
    if (value !is String || value.isEmpty()) {
        throw ProtocolException("$name must be a non-empty string")
    }
    return value
}

private fun JSONObject.requireInt(name: String): Int {
    val number = requireIntegral(name)
    if (number < Int.MIN_VALUE || number > Int.MAX_VALUE) {
        throw ProtocolException("$name is out of range")
    }
    return number.toInt()
}

private fun JSONObject.requireLong(name: String): Long = requireIntegral(name)

private fun JSONObject.requireIntegral(name: String): Long {
    return when (val value = get(name)) {
        is Int -> value.toLong()
        is Long -> value
        is Double -> {
            if (!value.isFinite() || value % 1.0 != 0.0) {
                throw ProtocolException("$name must be an integer")
            }
            value.toLong()
        }
        else -> throw ProtocolException("$name must be an integer")
    }
}

private fun JSONObject.requireColor(name: String): String {
    val value = requireText(name)
    val hex = value.removePrefix("#")
    if (!value.startsWith("#") || hex.length != 6 || hex.any { it !in '0'..'9' && it !in 'a'..'f' && it !in 'A'..'F' }) {
        throw ProtocolException("$name must be a #rrggbb color")
    }
    return value
}

private fun requirePositive(name: String, value: Int) {
    if (value < 1) {
        throw ProtocolException("$name must be positive")
    }
}
