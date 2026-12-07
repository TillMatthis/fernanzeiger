package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CALL_SERVICE
import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.JsonValue
import de.tillmaessen.fernanzeiger.proto.Message

data class ClimateFace(
    val entityId: String,
    val name: String,
    val mode: String,
    val action: String?,
    val current: Int?,
    val target: Int?,
    val unavailable: Boolean,
)

/**
 * Optimistic setpoint and mode for the heating line.
 * A drag holds the finger the same way a dimmer does.
 */
class ClimateBoard {
    private val slots = HashMap<String, Slot>()
    private val dragging = HashSet<String>()
    private var nextId = 0

    fun applySnapshot(entities: List<EntityState>) {
        slots.clear()
        dragging.clear()
        for (entity in entities) {
            if (entity.kind == EntityKind.Climate) {
                slots[entity.id] = slotFrom(entity)
            }
        }
    }

    fun applyDelta(entities: List<EntityState>) {
        for (entity in entities) {
            if (entity.kind != EntityKind.Climate) {
                continue
            }
            val slot = slots.getOrPut(entity.id) { slotFrom(entity) }
            slot.name = entity.name
            slot.mode = entity.state
            slot.action = entity.hvacAction
            slot.current = entity.currentTemperature
            slot.target = entity.targetTemperature
            slot.unavailable = entity.state == "unavailable" || entity.state == "unknown"
            if (entity.id !in dragging) {
                slot.pendingTarget = null
                slot.pendingMode = null
            }
        }
    }

    fun onAck(requestId: String, ok: Boolean) {
        if (ok) {
            return
        }
        val slot = slots.values.firstOrNull {
            it.pendingTarget?.first == requestId || it.pendingMode?.first == requestId
        } ?: return
        if (slot.pendingTarget?.first == requestId) {
            slot.pendingTarget = null
            dragging.remove(slot.id)
            slot.drag = null
        }
        if (slot.pendingMode?.first == requestId) {
            slot.pendingMode = null
        }
    }

    fun face(entityId: String): ClimateFace? {
        val slot = slots[entityId] ?: return null
        return ClimateFace(
            entityId = entityId,
            name = slot.name,
            mode = slot.pendingMode?.second ?: slot.mode,
            action = slot.action,
            current = slot.current,
            target = slot.drag ?: slot.pendingTarget?.second ?: slot.target,
            unavailable = slot.unavailable && slot.pendingTarget == null && slot.pendingMode == null && slot.drag == null,
        )
    }

    fun faces(): Map<String, ClimateFace> {
        return slots.keys.mapNotNull { id -> face(id)?.let { id to it } }.toMap()
    }

    fun beginDrag(entityId: String) {
        val slot = slots[entityId] ?: return
        dragging.add(entityId)
        slot.drag = slot.shownTarget()
    }

    fun preview(entityId: String, tenths: Int) {
        if (entityId !in dragging) {
            return
        }
        slots[entityId]?.drag = ClimateText.snap(tenths)
    }

    fun endDrag(entityId: String) {
        dragging.remove(entityId)
        slots[entityId]?.drag = null
    }

    fun setTarget(entityId: String, tenths: Int): Message.Command? {
        val slot = slots.getOrPut(entityId) { Slot(entityId) }
        if (slot.unavailable && slot.pendingTarget == null) {
            return null
        }
        val value = ClimateText.snap(tenths)
        val requestId = "climate-${++nextId}"
        slot.pendingTarget = requestId to value
        slot.drag = null
        dragging.remove(entityId)
        return command(
            requestId,
            entityId,
            "climate.set_temperature",
            mapOf("temperature" to JsonValue.Decimal(value / 10.0)),
        )
    }

    fun setMode(entityId: String, mode: String): Message.Command? {
        val slot = slots.getOrPut(entityId) { Slot(entityId) }
        if (slot.unavailable && slot.pendingMode == null) {
            return null
        }
        val requestId = "climate-${++nextId}"
        slot.pendingMode = requestId to mode
        return command(
            requestId,
            entityId,
            "climate.set_hvac_mode",
            mapOf("hvac_mode" to JsonValue.Text(mode)),
        )
    }

    private fun command(
        requestId: String,
        entityId: String,
        service: String,
        data: Map<String, JsonValue>,
    ): Message.Command {
        return Message.Command(requestId, CALL_SERVICE, entityId, service, data)
    }

    private fun slotFrom(entity: EntityState): Slot {
        return Slot(entity.id).also { slot ->
            slot.name = entity.name
            slot.mode = entity.state
            slot.action = entity.hvacAction
            slot.current = entity.currentTemperature
            slot.target = entity.targetTemperature
            slot.unavailable = entity.state == "unavailable" || entity.state == "unknown"
        }
    }

    private class Slot(val id: String) {
        var name: String = id
        var mode: String = "auto"
        var action: String? = null
        var current: Int? = null
        var target: Int? = null
        var unavailable: Boolean = false
        var pendingTarget: Pair<String, Int>? = null
        var pendingMode: Pair<String, String>? = null
        var drag: Int? = null

        fun shownTarget(): Int = drag ?: pendingTarget?.second ?: target ?: 200
    }
}
