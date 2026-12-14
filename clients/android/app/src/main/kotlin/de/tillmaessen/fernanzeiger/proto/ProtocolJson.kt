package de.tillmaessen.fernanzeiger.proto

import de.tillmaessen.fernanzeiger.template.TemplateJson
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
        if (type == "hello" || type == "command" || type == "pair" || type == "event" || type == "message_ack") {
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
            "forecast" -> parseForecast(body)
            "calendar" -> parseCalendar(body)
            "assistant" -> parseAssistant(body)
            "event" -> parseEvent(body)
            "message_show" -> parseMessageShow(body)
            "message_clear" -> parseMessageClear(body)
            "message_ack" -> parseMessageAck(body)
            "play_sound" -> parsePlaySound(body)
            "speak_start" -> parseSpeakStart(body)
            "speak_done" -> parseSpeakDone(body)
            "error" -> parseError(body)
            "pair" -> parsePair(body)
            "pairing_pending" -> parsePairingPending(body)
            "pairing_failed" -> parsePairingFailed(body)
            "paired" -> parsePaired(body)
            "pairing_expired" -> parsePairingExpired(body)
            else -> throw ProtocolException("unknown message type $type")
        }
    }

    private fun parseHello(body: JSONObject): Message.Hello {
        body.requireFields(
            setOf("frame_id", "app_version", "protocol_version", "screen", "features"),
            setOf("frame_id", "app_version", "protocol_version", "screen"),
        )
        body.denyNull("features")
        val features = if (body.has("features")) body.requireTexts("features") else emptyList()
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
            features = features,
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
        body.requireFields(setOf("night_mode", "template", "profile"), setOf("night_mode"))
        body.denyNull("template")
        body.denyNull("profile")
        val template = if (body.has("template")) TemplateJson.parseObject(body.getJSONObject("template")) else null
        return Message.Config(
            nightMode = NightMode.fromWire(body.requireText("night_mode")),
            template = template,
            profile = if (body.has("profile")) body.requireText("profile") else null,
        )
    }

    private fun parseForecast(body: JSONObject): Message.Forecast {
        body.requireFields(setOf("reports"), setOf("reports"))
        return Message.Forecast(body.getJSONArray("reports").reports())
    }

    private fun parseCalendar(body: JSONObject): Message.Calendar {
        body.requireFields(setOf("events"), setOf("events"))
        return Message.Calendar(body.getJSONArray("events").calendarEvents())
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

    private fun parseAssistant(body: JSONObject): Message.Assistant {
        body.requireFields(setOf("preset", "sequence", "look", "clock"), emptySet())
        body.denyNull("preset")
        body.denyNull("sequence")
        body.denyNull("look")
        body.denyNull("clock")
        val look = if (body.has("look")) {
            val point = body.getJSONObject("look")
            point.requireFields(setOf("x", "y"), setOf("x", "y"))
            Look(x = point.requireUnit("x"), y = point.requireUnit("y"))
        } else {
            null
        }
        val preset = if (body.has("preset")) body.requireText("preset") else null
        val sequence = if (body.has("sequence")) body.requireText("sequence") else null
        val clock = if (body.has("clock")) ClockMode.fromWire(body.requireText("clock")) else null
        if (preset == null && sequence == null && look == null && clock == null) {
            throw ProtocolException("assistant needs preset, sequence, look, or clock")
        }
        return Message.Assistant(preset = preset, sequence = sequence, look = look, clock = clock)
    }

    private fun parseMessageShow(body: JSONObject): Message.MessageShow {
        body.requireFields(
            setOf("id", "text", "title", "priority", "surface", "sender", "show_ms", "unread", "eyes", "coalesced"),
            setOf("id", "text", "priority", "surface", "sender", "unread"),
        )
        body.denyNull("title")
        body.denyNull("show_ms")
        body.denyNull("eyes")
        return Message.MessageShow(
            id = body.requireText("id"),
            text = body.requireText("text"),
            title = if (body.has("title")) body.requireText("title") else null,
            priority = MessagePriority.fromWire(body.requireText("priority")),
            surface = MessageSurface.fromWire(body.requireText("surface")),
            sender = body.requireText("sender"),
            showMs = if (body.has("show_ms")) body.requireLong("show_ms") else null,
            unread = body.requireInt("unread"),
            eyes = if (body.has("eyes")) body.requireText("eyes") else null,
            coalesced = if (body.has("coalesced")) body.getBoolean("coalesced") else false,
        )
    }

    private fun parseMessageClear(body: JSONObject): Message.MessageClear {
        body.requireFields(setOf("id", "reason"), setOf("id", "reason"))
        return Message.MessageClear(
            id = body.requireText("id"),
            reason = ClearReason.fromWire(body.requireText("reason")),
        )
    }

    private fun parseSpeakStart(body: JSONObject): Message.SpeakStart {
        body.requireFields(setOf("text"), emptySet())
        body.denyNull("text")
        val text = if (body.has("text")) body.requireText("text") else null
        if (text != null && text.length > 4096) throw ProtocolException("text is too long")
        return Message.SpeakStart(text = text)
    }

    private fun parseSpeakDone(body: JSONObject): Message.SpeakDone {
        body.requireFields(emptySet(), emptySet())
        return Message.SpeakDone
    }

    private fun parseMessageAck(body: JSONObject): Message.MessageAck {
        body.requireFields(setOf("id"), setOf("id"))
        return Message.MessageAck(id = body.requireText("id"))
    }

    private fun parsePlaySound(body: JSONObject): Message.PlaySound {
        body.requireFields(setOf("sound", "priority"), setOf("sound"))
        body.denyNull("priority")
        val sound = body.requireText("sound")
        if (sound.isEmpty()) throw ProtocolException("sound must not be empty")
        if (sound.length > 64) throw ProtocolException("sound id is too long")
        return Message.PlaySound(
            sound = sound,
            priority = if (body.has("priority")) MessagePriority.fromWire(body.requireText("priority")) else null,
        )
    }

    private fun parseEvent(body: JSONObject): Message.Event {
        body.requireFields(setOf("name", "widget_id"), setOf("name", "widget_id"))
        val name = body.requireText("name")
        if (name != "tap") {
            throw ProtocolException("unknown event name $name")
        }
        return Message.Event(name = name, widgetId = body.requireText("widget_id"))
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

    private fun parsePair(body: JSONObject): Message.Pair {
        body.requireFields(setOf("code"), setOf("code"))
        return Message.Pair(code = body.requireText("code"))
    }

    private fun parsePairingPending(body: JSONObject): Message.PairingPending {
        body.requireFields(setOf("expires_in_s"), setOf("expires_in_s"))
        return Message.PairingPending(expiresInS = body.requireLong("expires_in_s"))
    }

    private fun parsePairingFailed(body: JSONObject): Message.PairingFailed {
        body.requireFields(setOf("reason", "attempts_left"), setOf("reason", "attempts_left"))
        return Message.PairingFailed(
            reason = body.requireText("reason"),
            attemptsLeft = body.requireInt("attempts_left"),
        )
    }

    private fun parsePaired(body: JSONObject): Message.Paired {
        body.requireFields(setOf("token"), setOf("token"))
        return Message.Paired(token = body.requireText("token"))
    }

    private fun parsePairingExpired(body: JSONObject): Message.PairingExpired {
        body.requireFields(emptySet(), emptySet())
        return Message.PairingExpired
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
                .also { obj ->
                    if (message.features.isNotEmpty()) {
                        obj.put("features", org.json.JSONArray(message.features))
                    }
                }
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
                .also { obj ->
                    message.profile?.let { obj.put("profile", it) }
                    message.template?.let { obj.put("template", TemplateJson.toJson(it)) }
                }
            is Message.Forecast -> JSONObject()
                .put("reports", message.reports.toReportArray())
            is Message.Calendar -> JSONObject()
                .put("events", message.events.toEventArray())
            is Message.Theme -> JSONObject()
                .put("id", message.id)
                .put("background", message.background)
                .put("foreground", message.foreground)
                .put("accent", message.accent)
            is Message.Assistant -> JSONObject().also { obj ->
                message.preset?.let { obj.put("preset", it) }
                message.sequence?.let { obj.put("sequence", it) }
                message.look?.let { look ->
                    obj.put("look", JSONObject().put("x", look.x).put("y", look.y))
                }
                message.clock?.let { obj.put("clock", it.wire) }
            }
            is Message.Event -> JSONObject()
                .put("name", message.name)
                .put("widget_id", message.widgetId)
            is Message.MessageShow -> JSONObject()
                .put("id", message.id)
                .put("text", message.text)
                .put("priority", message.priority.wire)
                .put("surface", message.surface.wire)
                .put("sender", message.sender)
                .put("unread", message.unread)
                .also { obj ->
                    message.title?.let { obj.put("title", it) }
                    message.showMs?.let { obj.put("show_ms", it) }
                    message.eyes?.let { obj.put("eyes", it) }
                    if (message.coalesced) obj.put("coalesced", true)
                }
            is Message.MessageClear -> JSONObject()
                .put("id", message.id)
                .put("reason", message.reason.wire)
            is Message.MessageAck -> JSONObject()
                .put("id", message.id)
            is Message.PlaySound -> JSONObject()
                .put("sound", message.sound)
                .also { obj -> message.priority?.let { obj.put("priority", it.wire) } }
            is Message.SpeakStart -> JSONObject()
                .also { obj -> message.text?.let { obj.put("text", it) } }
            is Message.SpeakDone -> JSONObject()
            is Message.Error -> JSONObject()
                .put("code", message.code.wire)
                .put("text", message.text)
                .also { obj -> message.peerV?.let { obj.put("peer_v", it) } }
            is Message.Pair -> JSONObject()
                .put("code", message.code)
            is Message.PairingPending -> JSONObject()
                .put("expires_in_s", message.expiresInS)
            is Message.PairingFailed -> JSONObject()
                .put("reason", message.reason)
                .put("attempts_left", message.attemptsLeft)
            is Message.Paired -> JSONObject()
                .put("token", message.token)
            is Message.PairingExpired -> JSONObject()
        }
    }
}

private fun JSONArray.entities(): List<EntityState> {
    return (0 until length()).mapNotNull { index ->
        val entity = getJSONObject(index)
        val kind = EntityKind.fromWireOrNull(entity.requireText("kind")) ?: return@mapNotNull null
        entity.requireFields(
            setOf(
                "id",
                "kind",
                "name",
                "state",
                "brightness",
                "position",
                "current_temperature",
                "target_temperature",
                "hvac_action",
                "unit",
                "device_class",
            ),
            setOf("id", "kind", "name", "state"),
        )
        entity.denyNull("brightness")
        entity.denyNull("position")
        entity.denyNull("current_temperature")
        entity.denyNull("target_temperature")
        entity.denyNull("hvac_action")
        entity.denyNull("unit")
        entity.denyNull("device_class")
        EntityState(
            id = entity.requireText("id"),
            kind = kind,
            name = entity.requireText("name"),
            state = entity.getString("state"),
            brightness = entity.optionalBrightness(),
            currentTemperature = entity.optionalDeci("current_temperature"),
            targetTemperature = entity.optionalDeci("target_temperature"),
            hvacAction = if (entity.has("hvac_action")) entity.requireText("hvac_action") else null,
            position = entity.optionalPosition(),
            unit = if (entity.has("unit")) entity.requireText("unit") else null,
            deviceClass = if (entity.has("device_class")) entity.requireText("device_class") else null,
        )
    }
}

private fun JSONArray.reports(): List<ForecastReport> {
    return (0 until length()).map { index ->
        val report = getJSONObject(index)
        report.requireFields(
            setOf("entity_id", "condition", "temperature", "unit", "daily", "hourly"),
            setOf("entity_id"),
        )
        report.denyNull("temperature")
        report.denyNull("unit")
        report.denyNull("condition")
        ForecastReport(
            entityId = report.requireText("entity_id"),
            condition = if (report.has("condition")) report.getString("condition") else "",
            temperature = report.optionalDeci("temperature"),
            unit = if (report.has("unit")) report.requireText("unit") else null,
            daily = if (report.has("daily")) report.getJSONArray("daily").slots() else emptyList(),
            hourly = if (report.has("hourly")) report.getJSONArray("hourly").slots() else emptyList(),
        )
    }
}

private fun JSONArray.slots(): List<ForecastSlot> {
    return (0 until length()).map { index ->
        val slot = getJSONObject(index)
        slot.requireFields(
            setOf("at", "temperature", "low", "condition", "precipitation"),
            setOf("at"),
        )
        slot.denyNull("temperature")
        slot.denyNull("low")
        slot.denyNull("precipitation")
        ForecastSlot(
            at = slot.requireText("at"),
            temperature = slot.optionalDeci("temperature"),
            condition = if (slot.has("condition")) slot.getString("condition") else "",
            precipitation = if (slot.has("precipitation")) slot.requireInt("precipitation") else null,
            low = slot.optionalDeci("low"),
        )
    }
}

private fun JSONArray.calendarEvents(): List<CalendarEvent> {
    return (0 until length()).map { index ->
        val event = getJSONObject(index)
        event.requireFields(
            setOf("entity_id", "summary", "start_ms", "end_ms", "all_day"),
            setOf("entity_id", "summary", "start_ms", "end_ms", "all_day"),
        )
        CalendarEvent(
            entityId = event.requireText("entity_id"),
            summary = event.requireText("summary"),
            startMs = event.requireLong("start_ms"),
            endMs = event.requireLong("end_ms"),
            allDay = event.getBoolean("all_day"),
        )
    }
}

private fun List<ForecastReport>.toReportArray(): JSONArray {
    val array = JSONArray()
    for (report in this) {
        val obj = JSONObject().put("entity_id", report.entityId)
        if (report.condition.isNotEmpty()) {
            obj.put("condition", report.condition)
        }
        report.temperature?.let { obj.put("temperature", deciJson(it)) }
        report.unit?.let { obj.put("unit", it) }
        obj.put("daily", report.daily.toSlotArray())
        obj.put("hourly", report.hourly.toSlotArray())
        array.put(obj)
    }
    return array
}

private fun List<ForecastSlot>.toSlotArray(): JSONArray {
    val array = JSONArray()
    for (slot in this) {
        val obj = JSONObject().put("at", slot.at)
        slot.temperature?.let { obj.put("temperature", deciJson(it)) }
        slot.low?.let { obj.put("low", deciJson(it)) }
        if (slot.condition.isNotEmpty()) {
            obj.put("condition", slot.condition)
        }
        slot.precipitation?.let { obj.put("precipitation", it) }
        array.put(obj)
    }
    return array
}

private fun List<CalendarEvent>.toEventArray(): JSONArray {
    val array = JSONArray()
    for (event in this) {
        array.put(
            JSONObject()
                .put("entity_id", event.entityId)
                .put("summary", event.summary)
                .put("start_ms", event.startMs)
                .put("end_ms", event.endMs)
                .put("all_day", event.allDay),
        )
    }
    return array
}

private fun deciJson(tenths: Int): Number {
    return if (tenths % 10 == 0) {
        tenths / 10
    } else {
        tenths / 10.0
    }
}

private fun JSONObject.optionalDeci(name: String): Int? {
    if (!has(name)) {
        return null
    }
    val number = when (val value = get(name)) {
        is Number -> value.toDouble()
        else -> throw ProtocolException("$name must be a number")
    }
    if (!number.isFinite()) {
        throw ProtocolException("$name must be a number")
    }
    return (number * 10.0).let { kotlin.math.round(it).toInt() }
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

private fun JSONObject.optionalPosition(): Int? {
    if (!has("position")) {
        return null
    }
    val value = requireInt("position")
    if (value !in 0..100) {
        throw ProtocolException("position is out of range")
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
                .also { obj ->
                    entity.brightness?.let { obj.put("brightness", it) }
                    entity.position?.let { obj.put("position", it) }
                    entity.currentTemperature?.let { obj.put("current_temperature", deciJson(it)) }
                    entity.targetTemperature?.let { obj.put("target_temperature", deciJson(it)) }
                    entity.hvacAction?.let { obj.put("hvac_action", it) }
                    entity.unit?.let { obj.put("unit", it) }
                    entity.deviceClass?.let { obj.put("device_class", it) }
                },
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

/** A non-empty array of unique, non-empty strings, at most 32. */
private fun JSONObject.requireTexts(name: String): List<String> {
    val array = get(name) as? org.json.JSONArray ?: throw ProtocolException("$name must be an array")
    if (array.length() > MAX_FEATURES) {
        throw ProtocolException("too many $name")
    }
    val texts = ArrayList<String>(array.length())
    for (i in 0 until array.length()) {
        val value = array.get(i)
        if (value !is String || value.isEmpty()) {
            throw ProtocolException("$name must hold non-empty strings")
        }
        if (value in texts) {
            throw ProtocolException("$name lists $value twice")
        }
        texts += value
    }
    return texts
}

private const val MAX_FEATURES = 32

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

private fun JSONObject.requireUnit(name: String): Double {
    val value = get(name)
    val number = when (value) {
        is Number -> value.toDouble()
        else -> throw ProtocolException("$name must be a number")
    }
    if (!number.isFinite() || number < 0.0 || number > 1.0) {
        throw ProtocolException("$name must be between 0 and 1")
    }
    return number
}

private fun requirePositive(name: String, value: Int) {
    if (value < 1) {
        throw ProtocolException("$name must be positive")
    }
}
