package de.tillmaessen.fernanzeiger.assistant

import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tan

/**
 * Silhouette samples in eye-local space, y down, origin at the eye centre.
 * Callers pass the arrays. Nothing here allocates.
 */
object EyeGeometry {
    const val CAPACITY = 96

    /** `r = min(0.22·w, 0.45·fillHeight)`. v6 uses the full silhouette width. */
    const val FILL_WIDTH_FACTOR = 0.22f
    const val FILL_HEIGHT_FACTOR = 0.45f

    /** Pill and oval below this squash are a straight slit, not a squashed blob. */
    const val SLIT_SQUASH = 0.6f

    fun fillRadius(width: Float, fillHeight: Float): Float {
        if (width <= 0f || fillHeight <= 0f) {
            return 0f
        }
        return min(FILL_WIDTH_FACTOR * width, FILL_HEIGHT_FACTOR * fillHeight)
    }

    fun slit(shape: String, squashY: Float): Boolean {
        return squashY < SLIT_SQUASH && (shape == "pill" || shape == "oval")
    }

    /** Writes width, height, and corner radius of the straight slit. [out] length at least 3. */
    fun slitSize(w: Float, h: Float, sx: Float, sy: Float, out: FloatArray) {
        val bw = w * sx
        val bh = (h * sy).coerceAtLeast(2f)
        out[0] = bw
        out[1] = bh
        out[2] = min(bw, bh) / 2f
    }

    /**
     * Inset the silhouette by [round], then clip to the fill half-plane shifted
     * in by the same radius. The caller fills and strokes the polygon with
     * width `2·round` and a round join. No allocation.
     */
    fun clipRoundedFill(
        shape: String,
        w: Float,
        h: Float,
        shapeRadius: Float,
        fill: Float,
        cutDeg: Float,
        fromTop: Boolean,
        round: Float,
        xs: FloatArray,
        ys: FloatArray,
        outX: FloatArray,
        outY: FloatArray,
    ): Int {
        val sampleW = (w - 2f * round).coerceAtLeast(1f)
        val sampleH = (h - 2f * round).coerceAtLeast(1f)
        val n = sample(shape, sampleW, sampleH, shapeRadius, xs, ys)
        val slope = tan(Math.toRadians(cutDeg.toDouble())).toFloat()
        val shift = round * sqrt(1f + slope * slope)
        val ax: Float
        val by: Float
        val c: Float
        if (fromTop) {
            val y0 = -h / 2f + fill * h
            ax = slope
            by = -1f
            c = y0 - shift
        } else {
            val y0 = h / 2f - fill * h
            ax = -slope
            by = 1f
            c = -(y0 + shift)
        }
        return clip(xs, ys, n, ax, by, c, outX, outY)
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

/** Which paint the eye uses. There is no outline pass. */
enum class EyePass {
    NONE,
    SLIT,
    CRESCENT,
    SOLID,
    ROUNDED_FILL,
}

object EyeDraw {
    fun pass(shape: String, squashY: Float, fill: Float, cut: Float): EyePass {
        if (EyeGeometry.slit(shape, squashY)) {
            return EyePass.SLIT
        }
        if (shape == "crescent") {
            return EyePass.CRESCENT
        }
        if (fill >= 0.999f && abs(cut) < 0.01f) {
            return EyePass.SOLID
        }
        if (fill > 0f) {
            return EyePass.ROUNDED_FILL
        }
        return EyePass.NONE
    }
}
