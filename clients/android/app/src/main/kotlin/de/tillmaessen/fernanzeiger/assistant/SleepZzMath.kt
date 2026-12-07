package de.tillmaessen.fernanzeiger.assistant

/** One frame of a drifting z. Position is relative to the anchor, in dp. */
data class ZzFrame(
    val dx: Float,
    val dy: Float,
    val size: Float,
    val opacity: Float,
)

/**
 * Three z glyphs, staggered. Each one drifts up-right, grows, and fades.
 * Progress uses the authored ease. There is no blur.
 */
object SleepZzMath {
    fun frame(spec: SleepZz, startMs: Long, now: Long, index: Int): ZzFrame? {
        if (spec.count <= 0 || spec.periodMs <= 0L || index < 0 || index >= spec.count) {
            return null
        }
        val elapsed = now - startMs - index * spec.staggerMs
        if (elapsed < 0L) {
            return null
        }
        val unit = (elapsed % spec.periodMs).toFloat() / spec.periodMs.toFloat()
        val eased = spec.ease.ease(unit).coerceIn(0f, 1f)
        val opacity = when {
            unit < spec.fadeIn -> if (spec.fadeIn <= 0f) 1f else unit / spec.fadeIn
            unit < spec.fadeOutFrom -> 1f
            else -> {
                val span = (1f - spec.fadeOutFrom).coerceAtLeast(0.001f)
                (1f - (unit - spec.fadeOutFrom) / span).coerceIn(0f, 1f)
            }
        }
        return ZzFrame(
            dx = spec.driftDx * eased,
            dy = spec.riseDy * eased,
            size = spec.sizeFrom + (spec.sizeTo - spec.sizeFrom) * eased,
            opacity = opacity.coerceIn(0f, 1f),
        )
    }
}
