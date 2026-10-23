package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CALL_SERVICE
import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.Message

/** A Home Assistant cover service the panel can call. */
enum class CoverOp(val service: String, val wire: String) {
    Open("cover.open_cover", "open"),
    Stop("cover.stop_cover", "stop"),
    Close("cover.close_cover", "close"),
    ;

    companion object {
        fun fromName(name: String): CoverOp? = entries.firstOrNull { it.wire == name }
    }
}

enum class CoverMotion { Open, Closed, Opening, Closing, Unavailable }

/** What one cover (or a group of them) shows. [position] is 0 closed to 100 open. */
data class CoverFace(
    val entityId: String,
    val motion: CoverMotion,
    val position: Int?,
)

/**
 * Cover state from the hub, and the commands a tap sends.
 *
 * There is no optimistic state: Home Assistant moves a cover to `opening` or
 * `closing` right after the call, and that `entity_delta` is what the panel
 * shows. A failed call changes nothing on screen.
 */
class CoverBoard {
    private val covers = LinkedHashMap<String, CoverFace>()
    private var nextId = 0

    fun applySnapshot(entities: List<EntityState>) {
        covers.clear()
        applyDelta(entities)
    }

    fun applyDelta(entities: List<EntityState>) {
        for (entity in entities) {
            if (entity.kind == EntityKind.Cover) {
                covers[entity.id] = CoverFace(entity.id, motionOf(entity.state), entity.position)
            }
        }
    }

    fun faces(): Map<String, CoverFace> = covers.toMap()

    fun command(op: CoverOp, entityId: String): Message.Command {
        return Message.Command(
            requestId = "cover-${++nextId}",
            name = CALL_SERVICE,
            entityId = entityId,
            service = op.service,
            data = emptyMap(),
        )
    }

    companion object {
        fun motionOf(state: String): CoverMotion {
            return when (state) {
                "open" -> CoverMotion.Open
                "closed" -> CoverMotion.Closed
                "opening" -> CoverMotion.Opening
                "closing" -> CoverMotion.Closing
                else -> CoverMotion.Unavailable
            }
        }

        /**
         * One face for a tile that names several covers. A moving cover wins,
         * then any open one; closed only when every known cover is closed.
         * Covers that are missing or unavailable are ignored, and null means none is usable.
         */
        fun aggregate(faces: List<CoverFace?>): CoverFace? {
            val known = faces.filterNotNull().filter { it.motion != CoverMotion.Unavailable }
            if (known.isEmpty()) {
                return null
            }
            val motion = when {
                known.any { it.motion == CoverMotion.Opening } -> CoverMotion.Opening
                known.any { it.motion == CoverMotion.Closing } -> CoverMotion.Closing
                known.any { it.motion == CoverMotion.Open } -> CoverMotion.Open
                else -> CoverMotion.Closed
            }
            val position = if (known.size == 1) known[0].position else null
            return CoverFace(known[0].entityId, motion, position)
        }

        /** What a tap on a tile without buttons does: stop a moving cover, else flip it. */
        fun tapOp(face: CoverFace?): CoverOp? {
            return when (face?.motion) {
                CoverMotion.Opening, CoverMotion.Closing -> CoverOp.Stop
                CoverMotion.Closed -> CoverOp.Open
                CoverMotion.Open -> CoverOp.Close
                CoverMotion.Unavailable, null -> null
            }
        }
    }
}
