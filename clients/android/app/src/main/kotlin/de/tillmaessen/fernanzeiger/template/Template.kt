package de.tillmaessen.fernanzeiger.template

import de.tillmaessen.fernanzeiger.proto.ProtocolException
import org.json.JSONArray
import org.json.JSONObject

const val OVERVIEW_PAGE = "__overview"
const val GRID_COLS = 6
const val GRID_ROWS = 4
const val DEFAULT_IDLE_S = 60

private val ALLOWED_SIZES = setOf(
    1 to 1,
    2 to 1,
    6 to 1,
    2 to 2,
    2 to 3,
    4 to 2,
    6 to 2,
    6 to 4,
)

sealed class EntityRef {
    data object None : EntityRef()
    data class One(val id: String) : EntityRef()
    data class Many(val ids: List<String>) : EntityRef()

    fun all(): List<String> = when (this) {
        None -> emptyList()
        is One -> listOf(id)
        is Many -> ids
    }

    fun single(): String? = (this as? One)?.id
}

enum class PageType { Grid, Fullscreen }

data class CalendarSource(
    val id: String,
    val label: String,
    val entityId: String,
    val color: String,
    val title: String? = null,
)

data class WidgetSpec(
    val id: String,
    val kind: String,
    val entity: EntityRef,
    val col: Int,
    val row: Int,
    val w: Int,
    val h: Int,
    val options: Map<String, JsonTree>,
) {
    fun optionText(key: String): String? = (options[key] as? JsonTree.Str)?.value

    fun optionBool(key: String, default: Boolean = false): Boolean {
        val node = options[key] ?: return default
        return (node as? JsonTree.Bool)?.value ?: default
    }

    /** A whole number option, or null when it is missing or not a number. */
    fun optionInt(key: String): Int? = (options[key] as? JsonTree.Num)?.value?.toInt()

    fun optionInts(key: String): List<Int>? {
        val array = options[key] as? JsonTree.Arr ?: return null
        return array.items.map { node ->
            when (node) {
                is JsonTree.Num -> node.value.toInt()
                else -> return null
            }
        }
    }

    fun optionStrings(key: String): List<String>? {
        when (val node = options[key]) {
            is JsonTree.Str -> return listOf(node.value)
            is JsonTree.Arr -> {
                return node.items.map { item ->
                    (item as? JsonTree.Str)?.value ?: return null
                }
            }
            else -> return null
        }
    }

    /** Cover entity ids on a `room` tile (`options.cover`). */
    fun coverIds(): List<String> = optionStrings("cover").orEmpty()

    val label: String
        get() = optionText("label") ?: optionText("text") ?: kind

    val placeholder: Boolean
        get() = optionBool("placeholder") ||
            entity.all().any { it.startsWith("TODO") } ||
            coverIds().any { it.startsWith("TODO") }

    /** A light or room the template marks as dimmable before Home Assistant reports brightness. */
    fun wantsDimmer(): Boolean =
        (kind == "light" || kind == "room") && (optionBool("dimmer") || options.containsKey("presets"))

    /** Kinds whose primary entity is a light or switch the tile board tracks. */
    fun isLightControl(): Boolean = kind == "light" || kind == "switch" || kind == "room"
}

data class PageSpec(
    val id: String,
    val title: String,
    val hidden: Boolean,
    val type: PageType,
    val widgets: List<WidgetSpec>,
    val options: Map<String, JsonTree>,
)

data class RailItem(
    val page: String,
    val icon: String,
    val label: String,
    val position: String?,
)

data class IdleSpec(
    val homePage: String,
    val timeoutS: Int,
    /** Seconds without a touch, cue or message after which the assistant idles (`doest`), by day; 0 never. Omitted: 120. */
    val dozeS: Int? = null,
    /** The same, after which the assistant falls asleep by day and the backlight dims; 0 never. Omitted: 300. */
    val sleepS: Int? = null,
    /** Backlight percent while it sleeps by day (1 to 100). Omitted: 30. */
    val sleepBrightness: Int? = null,
)

/** Quiet hours in minutes after local midnight; [fromMin] may be after [toMin] (across midnight). */
data class QuietSpec(
    val fromMin: Int,
    val toMin: Int,
)

data class NightSpec(
    val luxOn: Int,
    val luxOff: Int,
    val delayS: Int,
    /** Omitted: 22:00 to 07:00. */
    val quiet: QuietSpec? = null,
    /** Backlight percent while the panel sleeps (1 to 100); omitted: 10. */
    val brightness: Int? = null,
    /** Backlight percent while touched awake in quiet hours (1 to 100); omitted: 50. */
    val wakeBrightness: Int? = null,
)

data class FrameTemplate(
    val version: Int,
    val frameId: String,
    val calendars: List<CalendarSource>,
    val pages: List<PageSpec>,
    val rail: List<RailItem>,
    val idle: IdleSpec,
    val night: NightSpec,
) {
    fun page(id: String): PageSpec? = pages.find { it.id == id }

    fun widget(key: String): Pair<PageSpec, WidgetSpec>? {
        val slash = key.indexOf('/')
        if (slash <= 0) {
            return null
        }
        val page = page(key.substring(0, slash)) ?: return null
        val widget = page.widgets.find { it.id == key.substring(slash + 1) } ?: return null
        return page to widget
    }
}

fun widgetKey(pageId: String, widgetId: String): String = "$pageId/$widgetId"

sealed class JsonTree {
    data class Str(val value: String) : JsonTree()
    data class Num(val value: Long) : JsonTree()
    data class Real(val value: Double) : JsonTree()
    data class Bool(val value: Boolean) : JsonTree()
    data class Arr(val items: List<JsonTree>) : JsonTree()
    data class Obj(val fields: Map<String, JsonTree>) : JsonTree()
    data object Nil : JsonTree()
}

object TemplateJson {
    fun parse(raw: String): FrameTemplate {
        val root = try {
            JSONObject(raw)
        } catch (err: Exception) {
            throw ProtocolException(err.message ?: "malformed template")
        }
        return parseObject(root)
    }

    fun parseObject(root: JSONObject): FrameTemplate {
        root.require(setOf("version", "frame_id", "calendars", "pages", "rail", "idle", "night"), setOf("version", "frame_id", "pages", "rail", "idle", "night"))
        val template = FrameTemplate(
            version = root.requireInt("version"),
            frameId = root.requireText("frame_id"),
            calendars = if (root.has("calendars")) root.getJSONArray("calendars").calendars() else emptyList(),
            pages = root.getJSONArray("pages").pages(),
            rail = root.getJSONArray("rail").rail(),
            idle = idle(root.getJSONObject("idle")),
            night = night(root.getJSONObject("night")),
        )
        template.validate()
        return template
    }

    fun toJson(template: FrameTemplate): JSONObject {
        val root = JSONObject()
            .put("version", template.version)
            .put("frame_id", template.frameId)
        if (template.calendars.isNotEmpty()) {
            root.put("calendars", JSONArray().also { array ->
                template.calendars.forEach { calendar ->
                    array.put(
                        JSONObject()
                            .put("id", calendar.id)
                            .put("label", calendar.label)
                            .put("entity_id", calendar.entityId)
                            .put("color", calendar.color)
                            .also { obj -> calendar.title?.let { obj.put("title", it) } },
                    )
                }
            })
        }
        root.put("pages", JSONArray().also { array -> template.pages.forEach { array.put(pageJson(it)) } })
        root.put("rail", JSONArray().also { array ->
            template.rail.forEach { item ->
                val obj = JSONObject()
                    .put("page", item.page)
                    .put("icon", item.icon)
                    .put("label", item.label)
                if (item.position != null) {
                    obj.put("position", item.position)
                }
                array.put(obj)
            }
        })
        root.put(
            "idle",
            JSONObject()
                .put("home_page", template.idle.homePage)
                .put("timeout_s", template.idle.timeoutS)
                .also { obj ->
                    template.idle.dozeS?.let { obj.put("doze_s", it) }
                    template.idle.sleepS?.let { obj.put("sleep_s", it) }
                    template.idle.sleepBrightness?.let { obj.put("sleep_brightness", it) }
                },
        )
        root.put(
            "night",
            JSONObject()
                .put("lux_on", template.night.luxOn)
                .put("lux_off", template.night.luxOff)
                .put("delay_s", template.night.delayS)
                .also { obj ->
                    template.night.quiet?.let { quiet ->
                        obj.put("quiet", JSONObject().put("from", clockText(quiet.fromMin)).put("to", clockText(quiet.toMin)))
                    }
                    template.night.brightness?.let { obj.put("brightness", it) }
                    template.night.wakeBrightness?.let { obj.put("wake_brightness", it) }
                },
        )
        return root
    }

    private fun pageJson(page: PageSpec): JSONObject {
        val obj = JSONObject()
            .put("id", page.id)
            .put("title", page.title)
            .put("hidden", page.hidden)
            .put("type", if (page.type == PageType.Fullscreen) "fullscreen" else "grid")
            .put("widgets", JSONArray().also { array -> page.widgets.forEach { array.put(widgetJson(it)) } })
        if (page.options.isNotEmpty()) {
            obj.put("options", JsonTree.Obj(page.options).toOrg())
        }
        return obj
    }

    private fun widgetJson(widget: WidgetSpec): JSONObject {
        val obj = JSONObject()
            .put("id", widget.id)
            .put("kind", widget.kind)
            .put("entity_id", entityJson(widget.entity))
            .put("col", widget.col)
            .put("row", widget.row)
            .put("w", widget.w)
            .put("h", widget.h)
        if (widget.options.isNotEmpty()) {
            obj.put("options", JsonTree.Obj(widget.options).toOrg())
        }
        return obj
    }

    private fun entityJson(entity: EntityRef): Any {
        return when (entity) {
            EntityRef.None -> JSONObject.NULL
            is EntityRef.One -> entity.id
            is EntityRef.Many -> JSONArray().also { array -> entity.ids.forEach { array.put(it) } }
        }
    }
}

fun FrameTemplate.validate() {
    if (version != 1) {
        fail("unsupported template version $version")
    }
    if (frameId.isEmpty()) {
        fail("frame_id is empty")
    }
    if (pages.isEmpty()) {
        fail("template has no pages")
    }
    val pageIds = HashSet<String>()
    for (page in pages) {
        if (page.id.isEmpty()) {
            fail("page.id is empty")
        }
        if (page.title.isEmpty()) {
            fail("page.title is empty")
        }
        if (!pageIds.add(page.id)) {
            fail("duplicate page id ${page.id}")
        }
        validateWidgets(page)
    }
    val calendarIds = HashSet<String>()
    for (calendar in calendars) {
        if (calendar.id.isEmpty() || calendar.label.isEmpty() || calendar.entityId.isEmpty() || calendar.color.isEmpty()) {
            fail("calendar entry is incomplete")
        }
        if (!calendarIds.add(calendar.id)) {
            fail("duplicate calendar id ${calendar.id}")
        }
    }
    for (page in pages) {
        for (widget in page.widgets) {
            checkCalendars(page.id, widget, calendarIds)
        }
    }
    validateRail(rail, pages.associateBy { it.id })
    if (idle.homePage !in pageIds) {
        fail("idle home_page ${idle.homePage} is not a page")
    }
    if (idle.timeoutS < 1) {
        fail("idle timeout_s must be at least 1")
    }
    if (night.luxOn >= night.luxOff) {
        fail("night lux_on must be below lux_off")
    }
    night.quiet?.let { quiet ->
        if (quiet.fromMin == quiet.toMin) {
            fail("night quiet from and to must differ")
        }
    }
    for ((name, value) in listOf("brightness" to night.brightness, "wake_brightness" to night.wakeBrightness)) {
        if (value != null && value !in 1..100) {
            fail("night $name must be 1 to 100")
        }
    }
    if (idle.dozeS != null && idle.dozeS < 0) {
        fail("idle doze_s must not be negative")
    }
    if (idle.sleepS != null && idle.sleepS < 0) {
        fail("idle sleep_s must not be negative")
    }
    if (idle.sleepBrightness != null && idle.sleepBrightness !in 1..100) {
        fail("idle sleep_brightness must be 1 to 100")
    }
    if (idle.dozeS != null && idle.sleepS != null && idle.dozeS > 0 && idle.sleepS > 0 && idle.sleepS <= idle.dozeS) {
        fail("idle sleep_s must be above doze_s")
    }
}

private fun validateWidgets(page: PageSpec) {
    val ids = HashSet<String>()
    for (widget in page.widgets) {
        if (widget.id.isEmpty()) {
            fail("widget.id is empty")
        }
        if (widget.kind.isEmpty()) {
            fail("widget.kind is empty")
        }
        if (!ids.add(widget.id)) {
            fail("duplicate widget id ${widget.id} on page ${page.id}")
        }
        if (widget.entity is EntityRef.Many && widget.entity.ids.isEmpty()) {
            fail("widget ${widget.id} on page ${page.id} has an empty entity_id list")
        }
        if (widget.entity.all().any { it.isEmpty() }) {
            fail("widget ${widget.id} on page ${page.id} has an empty entity_id")
        }
        if ((widget.w to widget.h) !in ALLOWED_SIZES) {
            fail("widget ${widget.id} on page ${page.id} has size ${widget.w}x${widget.h}")
        }
        if (widget.col < 0 || widget.row < 0 || widget.col + widget.w > GRID_COLS || widget.row + widget.h > GRID_ROWS) {
            fail("widget ${widget.id} on page ${page.id} is outside the ${GRID_COLS}x${GRID_ROWS} grid")
        }
    }
    for (index in page.widgets.indices) {
        val widget = page.widgets[index]
        for (other in page.widgets.drop(index + 1)) {
            if (overlaps(widget, other)) {
                fail("widgets ${widget.id} and ${other.id} overlap on page ${page.id}")
            }
        }
    }
}

private fun overlaps(a: WidgetSpec, b: WidgetSpec): Boolean {
    return a.col < b.col + b.w && b.col < a.col + a.w && a.row < b.row + b.h && b.row < a.row + a.h
}

private fun checkCalendars(pageId: String, widget: WidgetSpec, registry: Set<String>) {
    val node = widget.options["calendars"] ?: return
    val items = (node as? JsonTree.Arr)?.items ?: fail("widget ${widget.id} on page $pageId options.calendars must be an array of ids")
    for (item in items) {
        val id = (item as? JsonTree.Str)?.value ?: fail("widget ${widget.id} on page $pageId options.calendars must be an array of ids")
        if (id !in registry) {
            fail("widget ${widget.id} on page $pageId references unknown calendar $id")
        }
    }
}

private fun validateRail(rail: List<RailItem>, pages: Map<String, PageSpec>) {
    val seen = HashSet<String>()
    var bottoms = 0
    for (item in rail) {
        if (item.page.isEmpty() || item.icon.isEmpty() || item.label.isEmpty()) {
            fail("rail item is incomplete")
        }
        if (!seen.add(item.page)) {
            fail("duplicate rail entry ${item.page}")
        }
        when (item.position) {
            null -> Unit
            "bottom" -> bottoms += 1
            else -> fail("unknown rail position ${item.position}")
        }
        if (item.page == OVERVIEW_PAGE) {
            if (item.position != "bottom") {
                fail("overview rail item must use position bottom")
            }
            continue
        }
        if (item.position == "bottom") {
            fail("only the overview rail item can use position bottom")
        }
        val page = pages[item.page] ?: fail("rail entry ${item.page} is not a page")
        if (page.hidden) {
            fail("hidden page ${item.page} is listed on the rail")
        }
    }
    if (bottoms > 1) {
        fail("only one rail item can use position bottom")
    }
}

private fun fail(text: String): Nothing = throw ProtocolException(text)

private fun JSONArray.pages(): List<PageSpec> {
    return (0 until length()).map { index ->
        val page = getJSONObject(index)
        page.require(
            setOf("id", "title", "hidden", "type", "widgets", "options"),
            setOf("id", "title", "type", "widgets"),
        )
        PageSpec(
            id = page.requireText("id"),
            title = page.requireText("title"),
            hidden = if (page.has("hidden")) page.getBoolean("hidden") else false,
            type = when (val type = page.requireText("type")) {
                "grid" -> PageType.Grid
                "fullscreen" -> PageType.Fullscreen
                else -> fail("unknown page type $type")
            },
            widgets = page.getJSONArray("widgets").widgets(),
            options = if (page.has("options")) page.getJSONObject("options").obj() else emptyMap(),
        )
    }
}

private fun JSONArray.widgets(): List<WidgetSpec> {
    return (0 until length()).map { index ->
        val widget = getJSONObject(index)
        widget.require(
            setOf("id", "kind", "entity_id", "col", "row", "w", "h", "options"),
            setOf("id", "kind", "entity_id", "col", "row", "w", "h"),
        )
        WidgetSpec(
            id = widget.requireText("id"),
            kind = widget.requireText("kind"),
            entity = parseEntity(widget.get("entity_id")),
            col = widget.requireInt("col"),
            row = widget.requireInt("row"),
            w = widget.requireInt("w"),
            h = widget.requireInt("h"),
            options = if (widget.has("options")) widget.getJSONObject("options").obj() else emptyMap(),
        )
    }
}

private fun JSONArray.calendars(): List<CalendarSource> {
    return (0 until length()).map { index ->
        val item = getJSONObject(index)
        item.require(
            setOf("id", "label", "entity_id", "color", "title"),
            setOf("id", "label", "entity_id", "color"),
        )
        CalendarSource(
            id = item.requireText("id"),
            label = item.requireText("label"),
            entityId = item.requireText("entity_id"),
            color = item.requireText("color"),
            title = if (item.has("title")) item.requireText("title") else null,
        )
    }
}

private fun JSONArray.rail(): List<RailItem> {
    return (0 until length()).map { index ->
        val item = getJSONObject(index)
        item.require(setOf("page", "icon", "label", "position"), setOf("page", "icon", "label"))
        if (item.has("position") && item.isNull("position")) {
            fail("position must be omitted, not null")
        }
        RailItem(
            page = item.requireText("page"),
            icon = item.requireText("icon"),
            label = item.requireText("label"),
            position = if (item.has("position")) item.requireText("position") else null,
        )
    }
}

private fun idle(obj: JSONObject): IdleSpec {
    obj.require(setOf("home_page", "timeout_s", "doze_s", "sleep_s", "sleep_brightness"), setOf("home_page"))
    return IdleSpec(
        homePage = obj.requireText("home_page"),
        timeoutS = if (obj.has("timeout_s")) obj.requireInt("timeout_s") else DEFAULT_IDLE_S,
        dozeS = if (obj.has("doze_s")) obj.requireInt("doze_s") else null,
        sleepS = if (obj.has("sleep_s")) obj.requireInt("sleep_s") else null,
        sleepBrightness = if (obj.has("sleep_brightness")) obj.requireInt("sleep_brightness") else null,
    )
}

private fun night(obj: JSONObject): NightSpec {
    obj.require(
        setOf("lux_on", "lux_off", "delay_s", "quiet", "brightness", "wake_brightness"),
        setOf("lux_on", "lux_off", "delay_s"),
    )
    val quiet = if (obj.has("quiet")) {
        val q = obj.get("quiet") as? JSONObject ?: fail("quiet must be an object")
        q.require(setOf("from", "to"), setOf("from", "to"))
        val from = clockMinutes(q.requireText("from")) ?: fail("night quiet from and to must be HH:MM")
        val to = clockMinutes(q.requireText("to")) ?: fail("night quiet from and to must be HH:MM")
        QuietSpec(from, to)
    } else {
        null
    }
    return NightSpec(
        luxOn = obj.requireInt("lux_on"),
        luxOff = obj.requireInt("lux_off"),
        delayS = obj.requireInt("delay_s"),
        quiet = quiet,
        brightness = if (obj.has("brightness")) obj.requireInt("brightness") else null,
        wakeBrightness = if (obj.has("wake_brightness")) obj.requireInt("wake_brightness") else null,
    )
}

/** "HH:MM" as minutes after midnight, nothing else (two digits each). */
internal fun clockMinutes(text: String): Int? {
    if (text.length != 5 || text[2] != ':') {
        return null
    }
    for (i in intArrayOf(0, 1, 3, 4)) {
        if (text[i] !in '0'..'9') {
            return null
        }
    }
    val hours = (text[0] - '0') * 10 + (text[1] - '0')
    val minutes = (text[3] - '0') * 10 + (text[4] - '0')
    if (hours > 23 || minutes > 59) {
        return null
    }
    return hours * 60 + minutes
}

private fun clockText(minutes: Int): String = "%02d:%02d".format(minutes / 60, minutes % 60)

private fun parseEntity(value: Any?): EntityRef {
    return when (value) {
        null, JSONObject.NULL -> EntityRef.None
        is String -> EntityRef.One(value)
        is JSONArray -> EntityRef.Many((0 until value.length()).map { value.getString(it) })
        else -> fail("entity_id must be a string, an array, or null")
    }
}

private fun JSONObject.obj(): Map<String, JsonTree> {
    val fields = linkedMapOf<String, JsonTree>()
    val keys = keys()
    while (keys.hasNext()) {
        val key = keys.next()
        fields[key] = parseTree(get(key))
    }
    return fields
}

private fun parseTree(value: Any?): JsonTree {
    return when (value) {
        null, JSONObject.NULL -> JsonTree.Nil
        is String -> JsonTree.Str(value)
        is Boolean -> JsonTree.Bool(value)
        is Int -> JsonTree.Num(value.toLong())
        is Long -> JsonTree.Num(value)
        is Double -> {
            if (value.isFinite() && value % 1.0 == 0.0 && value in Long.MIN_VALUE.toDouble()..Long.MAX_VALUE.toDouble()) {
                JsonTree.Num(value.toLong())
            } else {
                JsonTree.Real(value)
            }
        }
        is JSONArray -> JsonTree.Arr((0 until value.length()).map { parseTree(value.get(it)) })
        is JSONObject -> JsonTree.Obj(value.obj())
        else -> fail("unsupported template value")
    }
}

private fun JsonTree.toOrg(): Any? {
    return when (this) {
        is JsonTree.Str -> value
        is JsonTree.Num -> value
        is JsonTree.Real -> value
        is JsonTree.Bool -> value
        JsonTree.Nil -> JSONObject.NULL
        is JsonTree.Arr -> JSONArray().also { array -> items.forEach { array.put(it.toOrg()) } }
        is JsonTree.Obj -> JSONObject().also { obj -> fields.forEach { (key, node) -> obj.put(key, node.toOrg()) } }
    }
}

private fun JSONObject.require(allowed: Set<String>, required: Set<String>) {
    val present = keys().asSequence().toSet()
    val unknown = present - allowed
    if (unknown.isNotEmpty()) {
        fail("unknown fields ${unknown.sorted().joinToString(",")}")
    }
    val missing = required - present
    if (missing.isNotEmpty()) {
        fail("missing fields ${missing.sorted().joinToString(",")}")
    }
}

private fun JSONObject.requireText(name: String): String {
    val value = get(name)
    if (value !is String || value.isEmpty()) {
        fail("$name must be a non-empty string")
    }
    return value
}

private fun JSONObject.requireInt(name: String): Int {
    val value = get(name)
    val number = when (value) {
        is Int -> value
        is Long -> {
            if (value < Int.MIN_VALUE || value > Int.MAX_VALUE) {
                fail("$name is out of range")
            }
            value.toInt()
        }
        is Double -> {
            if (!value.isFinite() || value % 1.0 != 0.0) {
                fail("$name must be an integer")
            }
            value.toInt()
        }
        else -> fail("$name must be an integer")
    }
    return number
}
