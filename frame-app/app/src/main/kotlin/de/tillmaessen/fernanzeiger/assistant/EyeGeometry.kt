package de.tillmaessen.fernanzeiger.assistant

import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Silhouette samples in eye-local space, y down, origin at the eye centre.
 * Callers pass the arrays. Nothing here allocates.
 */
object EyeGeometry {
    const val CAPACITY = 96

    fun fillRadius(outline: Float, innerW: Float, fullW: Float, fillHeight: Float): Float {
        if (fillHeight <= 0f) {
            return 0f
        }
        val base = if (outline > 0.5f) 0.3f * innerW else 0.22f * fullW
        return min(base, 0.45f * fillHeight).coerceAtLeast(0f)
    }

    fun sample(shape: String, w: Float, h: Float, radius: Float, xs: FloatArray, ys: FloatArray): Int {
        val width = w.coerceAtLeast(1f)
        val height = h.coerceAtLeast(1f)
        return when (shape) {
            "oval", "circle" -> ellipse(width, height, xs, ys)
            "half" -> half(width, height, xs, ys)
            "bowl" -> bowl(width, height, xs, ys)
            "tri" -> tri(width, height, xs, ys)
            "crescent" -> crescent(width, height, xs, ys)
            else -> pill(width, height, radius, xs, ys)
        }
    }

    /**
     * Sutherland–Hodgman against `ax * x + by * y + c >= 0`.
     * [outX] must be longer than [count].
     */
    fun clip(
        xs: FloatArray,
        ys: FloatArray,
        count: Int,
        ax: Float,
        by: Float,
        c: Float,
        outX: FloatArray,
        outY: FloatArray,
    ): Int {
        if (count <= 0) {
            return 0
        }
        var written = 0
        val limit = min(outX.size, outY.size) - 1
        var i = 0
        while (i < count && written < limit) {
            val j = if (i + 1 == count) 0 else i + 1
            val px = xs[i]
            val py = ys[i]
            val qx = xs[j]
            val qy = ys[j]
            val kp = ax * px + by * py + c
            val kq = ax * qx + by * qy + c
            if (kp >= 0f) {
                outX[written] = px
                outY[written] = py
                written++
            }
            if ((kp >= 0f) != (kq >= 0f) && written < limit) {
                val denom = kp - kq
                val t = if (denom == 0f) 0f else kp / denom
                outX[written] = px + (qx - px) * t
                outY[written] = py + (qy - py) * t
                written++
            }
            i++
        }
        return written
    }

    private fun ellipse(w: Float, h: Float, xs: FloatArray, ys: FloatArray): Int {
        val n = 64
        val rx = w / 2f
        val ry = h / 2f
        for (i in 0 until n) {
            val t = (Math.PI * 2.0 * i / n)
            xs[i] = (rx * cos(t)).toFloat()
            ys[i] = (ry * sin(t)).toFloat()
        }
        return n
    }

    private fun pill(w: Float, h: Float, radius: Float, xs: FloatArray, ys: FloatArray): Int {
        val cap = (min(w, h) / 2f * radius.coerceIn(0.05f, 1f)).coerceAtMost(min(w, h) / 2f)
        val steps = 24
        var n = 0
        if (h >= w) {
            val c = h / 2f - cap
            n = arc(0f, -c, cap, cap, 180f, 180f, steps, xs, ys, n)
            n = arc(0f, c, cap, cap, 0f, 180f, steps, xs, ys, n)
        } else {
            val c = w / 2f - cap
            n = arc(c, 0f, cap, cap, 270f, 180f, steps, xs, ys, n)
            n = arc(-c, 0f, cap, cap, 90f, 180f, steps, xs, ys, n)
        }
        return n
    }

    private fun half(w: Float, h: Float, xs: FloatArray, ys: FloatArray): Int {
        val a = w / 2f
        val b = h / 2f
        val rr = min(w, h) * 0.18f
        val cy = b - rr
        var n = arc(0f, cy, a, (h - rr).coerceAtLeast(1f), 180f, 180f, 24, xs, ys, 0)
        n = quad(a, cy, a, b, a - rr, b, xs, ys, n)
        n = line(-a + rr, b, xs, ys, n)
        n = quad(-a + rr, b, -a, b, -a, cy, xs, ys, n)
        return n
    }

    private fun bowl(w: Float, h: Float, xs: FloatArray, ys: FloatArray): Int {
        val a = w / 2f
        val b = h / 2f
        return arc(0f, -b, a, h.coerceAtLeast(1f), 180f, -180f, 32, xs, ys, 0)
    }

    private fun tri(w: Float, h: Float, xs: FloatArray, ys: FloatArray): Int {
        val a = w / 2f
        val b = h / 2f
        var n = line(0f, -b, xs, ys, 0)
        n = quad(0f, -b, a * 0.25f, -b, a, b * 0.7f, xs, ys, n)
        n = quad(a, b * 0.7f, a, b, a * 0.7f, b, xs, ys, n)
        n = line(-a * 0.7f, b, xs, ys, n)
        n = quad(-a * 0.7f, b, -a, b, -a, b * 0.7f, xs, ys, n)
        n = quad(-a, b * 0.7f, -a * 0.25f, -b, 0f, -b, xs, ys, n)
        return n
    }

    private fun crescent(w: Float, h: Float, xs: FloatArray, ys: FloatArray): Int {
        val t = min(w, h) * 0.34f
        val cy = h / 2f - t / 2f
        val rx = (w / 2f - t / 2f).coerceAtLeast(0.5f)
        val ry = (h - t).coerceAtLeast(0.5f)
        return arc(0f, cy, rx, ry, 180f, 180f, 24, xs, ys, 0)
    }

    private fun arc(
        cx: Float,
        cy: Float,
        rx: Float,
        ry: Float,
        startDeg: Float,
        sweepDeg: Float,
        steps: Int,
        xs: FloatArray,
        ys: FloatArray,
        start: Int,
    ): Int {
        var n = start
        val count = steps.coerceAtLeast(1)
        for (i in 0..count) {
            if (n >= xs.size) {
                return n
            }
            val deg = startDeg + sweepDeg * i / count
            val rad = Math.toRadians(deg.toDouble())
            xs[n] = cx + rx * cos(rad).toFloat()
            ys[n] = cy + ry * sin(rad).toFloat()
            n++
        }
        return n
    }

    private fun quad(
        x0: Float,
        y0: Float,
        cx: Float,
        cy: Float,
        x1: Float,
        y1: Float,
        xs: FloatArray,
        ys: FloatArray,
        start: Int,
    ): Int {
        var n = start
        val steps = 6
        for (i in 1..steps) {
            if (n >= xs.size) {
                return n
            }
            val t = i / steps.toFloat()
            val o = 1f - t
            xs[n] = o * o * x0 + 2f * o * t * cx + t * t * x1
            ys[n] = o * o * y0 + 2f * o * t * cy + t * t * y1
            n++
        }
        return n
    }

    private fun line(x: Float, y: Float, xs: FloatArray, ys: FloatArray, start: Int): Int {
        if (start >= xs.size) {
            return start
        }
        xs[start] = x
        ys[start] = y
        return start + 1
    }
}

/** Half-plane of a fill edge, shifted inward by the Minkowski radius. */
object FillEdge {
    fun keepBottom(cutDeg: Float, y0: Float, radius: Float): Plane {
        val t = kotlin.math.tan(Math.toRadians(cutDeg.toDouble())).toFloat()
        val k = sqrt(1f + t * t)
        return Plane(ax = -t, by = 1f, c = -(y0 + radius * k))
    }

    fun keepTop(cutDeg: Float, y0: Float, radius: Float): Plane {
        val t = kotlin.math.tan(Math.toRadians(cutDeg.toDouble())).toFloat()
        val k = sqrt(1f + t * t)
        return Plane(ax = t, by = -1f, c = y0 - radius * k)
    }
}

data class Plane(val ax: Float, val by: Float, val c: Float)
