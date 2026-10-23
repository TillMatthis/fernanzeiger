package de.tillmaessen.fernanzeiger.assistant

import kotlin.math.abs

/** Maps a unit time to a unit progress. Built once when a transition is parsed. */
interface Ease {
    fun ease(t: Float): Float
}

/**
 * `cubic-bezier(x1, y1, x2, y2)` with endpoints fixed at (0, 0) and (1, 1).
 * Newton, then bisection if the slope is flat.
 */
class CubicBezier(
    private val x1: Double,
    private val y1: Double,
    private val x2: Double,
    private val y2: Double,
) : Ease {
    override fun ease(t: Float): Float {
        if (t <= 0f) {
            return 0f
        }
        if (t >= 1f) {
            return 1f
        }
        return sampleY(solveX(t.toDouble())).toFloat().coerceIn(0f, 1f)
    }

    private fun sampleX(t: Double): Double {
        val o = 1.0 - t
        return 3.0 * o * o * t * x1 + 3.0 * o * t * t * x2 + t * t * t
    }

    private fun sampleY(t: Double): Double {
        val o = 1.0 - t
        return 3.0 * o * o * t * y1 + 3.0 * o * t * t * y2 + t * t * t
    }

    private fun derivX(t: Double): Double {
        val o = 1.0 - t
        return 3.0 * o * o * x1 + 6.0 * o * t * (x2 - x1) + 3.0 * t * t * (1.0 - x2)
    }

    private fun solveX(x: Double): Double {
        var t = x
        repeat(8) {
            val error = sampleX(t) - x
            if (abs(error) < 1e-5) {
                return t
            }
            val slope = derivX(t)
            if (abs(slope) < 1e-6) {
                return t
            }
            t = (t - error / slope).coerceIn(0.0, 1.0)
        }
        var lo = 0.0
        var hi = 1.0
        repeat(20) {
            t = (lo + hi) * 0.5
            if (sampleX(t) < x) {
                lo = t
            } else {
                hi = t
            }
        }
        return t
    }

    companion object {
        fun parse(spec: String): CubicBezier? {
            val match = PATTERN.matchEntire(spec.trim()) ?: return null
            val x1 = match.groupValues[1].toDoubleOrNull() ?: return null
            val y1 = match.groupValues[2].toDoubleOrNull() ?: return null
            val x2 = match.groupValues[3].toDoubleOrNull() ?: return null
            val y2 = match.groupValues[4].toDoubleOrNull() ?: return null
            if (!x1.isFinite() || !y1.isFinite() || !x2.isFinite() || !y2.isFinite()) {
                return null
            }
            return CubicBezier(x1, y1, x2, y2)
        }

        private val PATTERN =
            Regex("""cubic-bezier\(\s*([+-]?\d*\.?\d+)\s*,\s*([+-]?\d*\.?\d+)\s*,\s*([+-]?\d*\.?\d+)\s*,\s*([+-]?\d*\.?\d+)\s*\)""")
    }
}

object Easing {
    val linear: Ease = object : Ease {
        override fun ease(t: Float): Float = t.coerceIn(0f, 1f)
    }

    /** Holds the start value until the tween duration elapses. */
    val step: Ease = object : Ease {
        override fun ease(t: Float): Float = if (t >= 1f) 1f else 0f
    }

    fun parse(spec: String?): Ease {
        val name = spec?.trim().orEmpty()
        if (name.isEmpty() || name == "linear") {
            return linear
        }
        if (name == "step") {
            return step
        }
        return CubicBezier.parse(name) ?: linear
    }
}
