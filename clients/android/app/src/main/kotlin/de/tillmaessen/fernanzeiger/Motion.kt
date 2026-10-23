package de.tillmaessen.fernanzeiger

import kotlin.math.abs

/**
 * `cubic-bezier(0.2, 0, 0, 1)` from the design tokens.
 * Opacity and position only; callers pick 150, 180, or 200 ms.
 */
object Motion {
    const val PRESS_MS = 150L
    const val FADE_MS = 150L
    const val OVERLAY_IN_MS = 180L
    const val OVERLAY_OUT_MS = 150L
    const val SLIDE_PX = 16f

    fun ease(t: Float): Float {
        val clamped = t.coerceIn(0f, 1f)
        if (clamped == 0f || clamped == 1f) {
            return clamped
        }
        val u = solve(clamped.toDouble())
        return bezierY(u).toFloat().coerceIn(0f, 1f)
    }

    fun progress(now: Long, start: Long, duration: Long): Float {
        if (duration <= 0L) {
            return 1f
        }
        return ease(((now - start).toFloat() / duration.toFloat()))
    }

    private fun bezierX(u: Double): Double {
        val o = 1.0 - u
        return 3.0 * o * o * u * 0.2 + u * u * u
    }

    private fun bezierY(u: Double): Double {
        val o = 1.0 - u
        return 3.0 * o * u * u + u * u * u
    }

    private fun solve(target: Double): Double {
        var u = target
        repeat(8) {
            val x = bezierX(u)
            val dx = 0.6 * (1.0 - u) * (1.0 - 3.0 * u) + 3.0 * u * u
            val delta = x - target
            if (abs(delta) < 1e-5) {
                return u
            }
            if (abs(dx) < 1e-6) {
                return u
            }
            u = (u - delta / dx).coerceIn(0.0, 1.0)
        }
        return u
    }
}
