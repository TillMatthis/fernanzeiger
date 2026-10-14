package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CALL_SERVICE
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.JsonValue
import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.proto.Tile
import de.tillmaessen.fernanzeiger.proto.TileKind

/** What the canvas draws for one tile. Brightness is 0–255. */
data class TileFace(
    val entityId: String,
    val label: String,
    val kind: TileKind,
    val on: Boolean,
    val brightness: Int,
)

/**
 * Optimistic tile state.
 *
 * A gesture updates the local value immediately and returns the command to
 * send. A later `entity_delta` or `snapshot` replaces that value. An error
 * `ack` with the same `request_id` drops it. A success `ack` does not: the
 * delta is the confirmation. While a dimmer is dragged, the finger wins.
 */
class TileBoard {
    private val slots = linkedMapOf<String, Slot>()
    private val dragging = mutableSetOf<String>()
    private var nextId = 0

    fun applyConfig(tiles: List<Tile>) {
        val previous = slots.toMap()
        slots.clear()
        dragging.clear()
        for (tile in tiles) {
            if (slots.containsKey(tile.entityId)) {
                continue
            }
            val old = previous[tile.entityId]
            slots[tile.entityId] = Slot(
                spec = tile,
                confirmedOn = old?.confirmedOn ?: false,
                confirmedBrightness = old?.confirmedBrightness,
            )
        }
    }

    fun applySnapshot(entities: List<EntityState>) {
        val byId = entities.associateBy { it.id }
        for (slot in slots.values) {
            val entity = byId[slot.spec.entityId]
            slot.confirmedOn = entity?.state == "on"
            slot.confirmedBrightness = entity?.brightness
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
        if (dragging.remove(slot.spec.entityId)) {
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

    fun toggle(entityId: String): Message.Command? {
        val slot = slots[entityId] ?: return null
        val nextOn = !slot.shownOn()
        dragging.remove(entityId)
        slot.drag = null
        val brightness = if (slot.spec.kind == TileKind.Dimmer) {
            if (nextOn) (slot.confirmedBrightness ?: FULL).coerceIn(1, FULL) else 0
        } else {
            null
        }
        return remember(slot, nextOn, brightness)
    }

    fun beginDrag(entityId: String) {
        val slot = slots[entityId] ?: return
        if (slot.spec.kind != TileKind.Dimmer) {
            return
        }
        dragging.add(entityId)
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
        if (slot.spec.kind != TileKind.Dimmer) {
            return null
        }
        return remember(slot, brightness.coerceIn(0, FULL) > 0, brightness.coerceIn(0, FULL))
    }

    fun tiles(): List<TileFace> {
        return slots.values.map { slot ->
            TileFace(
                entityId = slot.spec.entityId,
                label = slot.spec.label,
                kind = slot.spec.kind,
                on = slot.shownOn(),
                brightness = slot.shownBrightness(),
            )
        }
    }

    private fun remember(slot: Slot, on: Boolean, brightness: Int?): Message.Command {
        val requestId = "tile-${++nextId}"
        slot.pending = Pending(requestId, on, brightness)
        val service = if (on) "light.turn_on" else "light.turn_off"
        val data = if (on && slot.spec.kind == TileKind.Dimmer && brightness != null) {
            mapOf("brightness" to JsonValue.Num(brightness.toLong()))
        } else {
            emptyMap()
        }
        return Message.Command(
            requestId = requestId,
            name = CALL_SERVICE,
            entityId = slot.spec.entityId,
            service = service,
            data = data,
        )
    }

    private class Slot(
        val spec: Tile,
        var confirmedOn: Boolean,
        var confirmedBrightness: Int?,
        var pending: Pending? = null,
        var drag: Int? = null,
    ) {
        fun shownOn(): Boolean {
            drag?.let { return it > 0 }
            pending?.let { return it.on }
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
    }
}
