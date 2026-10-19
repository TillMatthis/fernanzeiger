package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CALL_SERVICE
import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.Message
import java.util.Locale

/**
 * Scene names from the hub, and the short highlight a tap leaves behind.
 *
 * A scene has no steady on/off state, so the tile cannot show that it ran. It
 * lights up for [FLASH_MS] after a tap instead. An error `ack` cancels that.
 */
class SceneBoard {
    private val names = HashMap<String, String>()
    private val flashUntil = HashMap<String, Long>()
    private val pending = HashMap<String, String>()
    private var nextId = 0

    fun applySnapshot(entities: List<EntityState>) {
        names.clear()
        applyDelta(entities)
    }

    fun applyDelta(entities: List<EntityState>) {
        for (entity in entities) {
            if (entity.kind == EntityKind.Scene) {
                names[entity.id] = entity.name
            }
        }
    }

    fun names(): Map<String, String> = names.toMap()

    fun activate(entityId: String, nowMs: Long): Message.Command {
        val requestId = "scene-${++nextId}"
        pending[requestId] = entityId
        flashUntil[entityId] = nowMs + FLASH_MS
        return Message.Command(
            requestId = requestId,
            name = CALL_SERVICE,
            entityId = entityId,
            service = "scene.turn_on",
            data = emptyMap(),
        )
    }

    fun onAck(requestId: String, ok: Boolean) {
        val entityId = pending.remove(requestId) ?: return
        if (!ok) {
            flashUntil.remove(entityId)
        }
    }

    fun dropPending() {
        pending.clear()
        flashUntil.clear()
    }

    fun flashing(nowMs: Long): Set<String> {
        flashUntil.values.removeAll { until -> until <= nowMs }
        return flashUntil.keys.toSet()
    }

    companion object {
        const val FLASH_MS = 1200L

        /** A readable name for a scene the hub has not reported: `scene.movie_night` is "Movie night". */
        fun fallbackName(entityId: String): String {
            val tail = entityId.substringAfter('.').replace('_', ' ').trim()
            return tail.replaceFirstChar { first -> first.titlecase(Locale.GERMANY) }
        }
    }
}
