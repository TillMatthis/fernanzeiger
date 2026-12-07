package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CALL_SERVICE
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.JsonValue
import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.template.EntityRef
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import de.tillmaessen.fernanzeiger.template.widgetKey

/** What one light or switch widget shows. Brightness is 0–255. */
data class ControlFace(
    val entityId: String,
    val on: Boolean,
    val brightness: Int,
    val dimmer: Boolean,
    val unavailable: Boolean,
)

/**
 * Optimistic light and switch state, keyed by entity id.
 *
 * A gesture updates the local value immediately and returns the command to
 * send. A later `entity_delta` or `snapshot` replaces that value. An error
 * `ack` with the same `request_id` drops it. A success `ack` does not: the
 * delta is the confirmation. While a dimmer is dragged, the finger wins.
 *
 * `switch` widgets call `switch.turn_on` / `switch.turn_off`. Lights call
 * `light.*`. The entity id's domain is not consulted.
 */
class TileBoard {
    private val slots = linkedMapOf<String, Slot>()
    private val dragging = mutableSetOf<String>()
    private var nextId = 0

    fun applyTemplate(template: FrameTemplate) {
        val wanted = linkedSetOf<String>()
        for (page in template.pages) {
            for (widget in page.widgets) {
                if (!widget.isLightControl()) {
                    continue
                }
                val id = widget.entity.single() ?: continue
                wanted.add(id)
                val slot = slots.getOrPut(id) { Slot() }
                if (widget.wantsDimmer()) {
                    slot.markedDimmer = true
                }
            }
        }
        val drop = slots.keys.filter { it !in wanted }
        drop.forEach { id ->
            slots.remove(id)
            dragging.remove(id)
        }
    }

    fun applySnapshot(entities: List<EntityState>) {
        val byId = entities.associateBy { it.id }
        for ((id, slot) in slots) {
            val entity = byId[id]
            slot.confirmedOn = entity?.state == "on"
            slot.confirmedBrightness = entity?.brightness
            slot.unavailable = entity?.state == "unavailable" || entity?.state == "unknown"
            if (entity?.brightness != null) {
                slot.sawBrightness = true
            }
            slot.pending = null
            slot.drag = null
        }
        dragging.clear()
    }

    fun applyDelta(entities: List<EntityState>) {
        for (entity in entities) {
            val slot = slots[entity.id] ?: continue
            slot.confirmedOn = entity.state == "on"
            slot.confirmedBrightness = entity.brightness
            slot.unavailable = entity.state == "unavailable" || entity.state == "unknown"
            if (entity.brightness != null) {
                slot.sawBrightness = true
            }
            if (entity.id !in dragging) {
                slot.pending = null
            }
        }
    }

    /** Success keeps the optimistic value. Failure restores the last confirmed one. */
    fun onAck(requestId: String, ok: Boolean) {
        if (ok) {
            return
        }
        val slot = slots.values.firstOrNull { it.pending?.requestId == requestId } ?: return
        slot.pending = null
        if (dragging.remove(slot.entityId)) {
            slot.drag = null
        }
    }

    fun dropPending() {
        for (slot in slots.values) {
            slot.pending = null
            slot.drag = null
        }
        dragging.clear()
    }

    fun face(widget: WidgetSpec): ControlFace? {
        if (!widget.isLightControl()) {
            return null
        }
        val id = widget.entity.single() ?: return null
        val slot = slots[id] ?: return null
        val dimmable = widget.kind == "light" || widget.kind == "room"
        val dimmer = dimmable && (widget.wantsDimmer() || slot.markedDimmer || slot.sawBrightness)
        return ControlFace(
            entityId = id,
            on = slot.shownOn(),
            brightness = slot.shownBrightness(),
            dimmer = dimmer,
            unavailable = slot.unavailable && slot.pending == null && slot.drag == null,
        )
    }

    fun faces(template: FrameTemplate?): Map<String, ControlFace> {
        if (template == null) {
            return emptyMap()
        }
        val out = LinkedHashMap<String, ControlFace>()
        for (page in template.pages) {
            for (widget in page.widgets) {
                val shown = face(widget) ?: continue
                out[widgetKey(page.id, widget.id)] = shown
            }
        }
        return out
    }

    fun toggle(widget: WidgetSpec): Message.Command? {
        val domain = domainOf(widget.kind) ?: return null
        val id = widget.entity.single() ?: return null
        val slot = slots[id] ?: return null
        if (slot.unavailable && slot.pending == null) {
            return null
        }
        val nextOn = !slot.shownOn()
        dragging.remove(id)
        slot.drag = null
        val dimmable = widget.kind == "light" || widget.kind == "room"
        val dimmer = dimmable && (widget.wantsDimmer() || slot.markedDimmer || slot.sawBrightness)
        val brightness = if (dimmer && nextOn) {
            (slot.confirmedBrightness ?: FULL).coerceIn(1, FULL)
        } else {
            null
        }
        return remember(slot, id, domain, nextOn, brightness, includeBrightness = brightness != null)
    }

    /** Turns the light on with an RGB colour. Used by room sheet colour presets. */
    fun commitColor(entityId: String, rgb: List<Int>): Message.Command? {
        if (rgb.size != 3) {
            return null
        }
        val slot = slots[entityId] ?: return null
        val requestId = "tile-${++nextId}"
        slot.entityId = entityId
        slot.pending = Pending(requestId, on = true, brightness = slot.shownBrightness().coerceIn(1, FULL))
        slot.confirmedOn = true
        return Message.Command(
            requestId = requestId,
            name = CALL_SERVICE,
            entityId = entityId,
            service = "light.turn_on",
            data = mapOf(
                "rgb_color" to JsonValue.Arr(
                    rgb.map { JsonValue.Num(it.coerceIn(0, 255).toLong()) },
                ),
            ),
        )
    }

    fun beginDrag(entityId: String) {
        val slot = slots[entityId] ?: return
        if (!slot.sawBrightness && !slot.markedDimmer) {
            return
        }
        dragging.add(entityId)
        slot.entityId = entityId
        slot.drag = slot.shownBrightness()
    }

    fun preview(entityId: String, brightness: Int) {
        val slot = slots[entityId] ?: return
        if (entityId !in dragging) {
            return
        }
        slot.drag = brightness.coerceIn(0, FULL)
    }

    fun endDrag(entityId: String) {
        dragging.remove(entityId)
        slots[entityId]?.drag = null
    }

    fun commitBrightness(entityId: String, brightness: Int): Message.Command? {
        val slot = slots[entityId] ?: return null
        if (!slot.sawBrightness && !slot.markedDimmer) {
            return null
        }
        val level = brightness.coerceIn(0, FULL)
        return remember(
            slot,
            entityId,
            "light",
            on = level > 0,
            brightness = level,
            includeBrightness = level > 0,
        )
    }

    private fun remember(
        slot: Slot,
        entityId: String,
        domain: String,
        on: Boolean,
        brightness: Int?,
        includeBrightness: Boolean,
    ): Message.Command {
        val requestId = "tile-${++nextId}"
        slot.entityId = entityId
        slot.pending = Pending(requestId, on, brightness)
        val service = if (on) "$domain.turn_on" else "$domain.turn_off"
        val data = if (includeBrightness && brightness != null) {
            mapOf("brightness" to JsonValue.Num(brightness.toLong()))
        } else {
            emptyMap()
        }
        return Message.Command(
            requestId = requestId,
            name = CALL_SERVICE,
            entityId = entityId,
            service = service,
            data = data,
        )
    }

    private fun domainOf(kind: String): String? {
        return when (kind) {
            "light", "room" -> "light"
            "switch" -> "switch"
            else -> null
        }
    }

    private class Slot {
        var entityId: String = ""
        var confirmedOn: Boolean = false
        var confirmedBrightness: Int? = null
        var unavailable: Boolean = false
        var sawBrightness: Boolean = false
        var markedDimmer: Boolean = false
        var pending: Pending? = null
        var drag: Int? = null

        fun shownOn(): Boolean {
            drag?.let { return it > 0 }
            pending?.let { return it.on }
            if (unavailable) {
                return false
            }
            return confirmedOn
        }

        fun shownBrightness(): Int {
            if (!shownOn()) {
                return 0
            }
            drag?.let { return it }
            pending?.brightness?.let { return it }
            return confirmedBrightness ?: FULL
        }
    }

    private data class Pending(
        val requestId: String,
        val on: Boolean,
        val brightness: Int?,
    )

    companion object {
        const val FULL = 255

        fun percent(brightness: Int): Int {
            return (brightness.coerceIn(0, FULL) * 100 + 127) / FULL
        }

        fun fromPercent(percent: Int): Int {
            return (percent.coerceIn(0, 100) * FULL + 50) / 100
        }
    }
}

private fun EntityRef.single(): String? = (this as? EntityRef.One)?.id
