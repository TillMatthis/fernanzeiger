package de.tillmaessen.fernanzeiger

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tan

/** One absolute drawing command inside a 24×24 Lucide viewBox. */
sealed class Op {
    data class Move(val x: Float, val y: Float) : Op()
    data class Line(val x: Float, val y: Float) : Op()
    data class Cubic(
        val c1x: Float,
        val c1y: Float,
        val c2x: Float,
        val c2y: Float,
        val x: Float,
        val y: Float,
    ) : Op()

    data object Close : Op()
}

data class Icon(val ops: List<Op>)

/**
 * SVG path subset used by Lucide: M/L/H/V/C/S/Q/T/A/Z, absolute and relative.
 * Arcs become cubics so the result is plain line data.
 */
object IconPath {
    fun parse(d: String): List<Op> {
        val s = Scanner(d)
        val out = ArrayList<Op>()
        var cmd = ' '
        var cx = 0f
        var cy = 0f
        var sx = 0f
        var sy = 0f
        var lastCtrlX = 0f
        var lastCtrlY = 0f
        var prevCurve = false
        var prevQuad = false
        while (!s.eof()) {
            s.skipSep()
            if (s.eof()) {
                break
            }
            val peeked = s.peek()
            if (peeked != null && peeked in COMMANDS) {
                cmd = s.read()
            } else if (cmd == ' ') {
                throw IllegalArgumentException("path does not start with a command")
            }
            val relative = cmd.isLowerCase()
            when (cmd.lowercaseChar()) {
                'm' -> {
                    val x = s.number()
                    val y = s.number()
                    cx = if (relative) cx + x else x
                    cy = if (relative) cy + y else y
                    out.add(Op.Move(cx, cy))
                    sx = cx
                    sy = cy
                    cmd = if (relative) 'l' else 'L'
                    prevCurve = false
                    prevQuad = false
                }
                'l' -> {
                    val x = s.number()
                    val y = s.number()
                    cx = if (relative) cx + x else x
                    cy = if (relative) cy + y else y
                    out.add(Op.Line(cx, cy))
                    prevCurve = false
                    prevQuad = false
                }
                'h' -> {
                    val x = s.number()
                    cx = if (relative) cx + x else x
                    out.add(Op.Line(cx, cy))
                    prevCurve = false
                    prevQuad = false
                }
                'v' -> {
                    val y = s.number()
                    cy = if (relative) cy + y else y
                    out.add(Op.Line(cx, cy))
                    prevCurve = false
                    prevQuad = false
                }
                'c' -> {
                    val nums = FloatArray(6) { s.number() }
                    val c1x = if (relative) cx + nums[0] else nums[0]
                    val c1y = if (relative) cy + nums[1] else nums[1]
                    val c2x = if (relative) cx + nums[2] else nums[2]
                    val c2y = if (relative) cy + nums[3] else nums[3]
                    val x = if (relative) cx + nums[4] else nums[4]
                    val y = if (relative) cy + nums[5] else nums[5]
                    out.add(Op.Cubic(c1x, c1y, c2x, c2y, x, y))
                    cx = x
                    cy = y
                    lastCtrlX = c2x
                    lastCtrlY = c2y
                    prevCurve = true
                    prevQuad = false
                }
                's' -> {
                    val reflectX = if (prevCurve) cx * 2f - lastCtrlX else cx
                    val reflectY = if (prevCurve) cy * 2f - lastCtrlY else cy
                    val c2x = absCoord(relative, cx, s.number())
                    val c2y = absCoord(relative, cy, s.number())
                    val x = absCoord(relative, cx, s.number())
                    val y = absCoord(relative, cy, s.number())
                    out.add(Op.Cubic(reflectX, reflectY, c2x, c2y, x, y))
                    cx = x
                    cy = y
                    lastCtrlX = c2x
                    lastCtrlY = c2y
                    prevCurve = true
                    prevQuad = false
                }
                'q' -> {
                    val qx = absCoord(relative, cx, s.number())
                    val qy = absCoord(relative, cy, s.number())
                    val x = absCoord(relative, cx, s.number())
                    val y = absCoord(relative, cy, s.number())
                    quad(out, cx, cy, qx, qy, x, y)
                    lastCtrlX = qx
                    lastCtrlY = qy
                    cx = x
                    cy = y
                    prevCurve = false
                    prevQuad = true
                }
                't' -> {
                    val qx = if (prevQuad) cx * 2f - lastCtrlX else cx
                    val qy = if (prevQuad) cy * 2f - lastCtrlY else cy
                    val x = absCoord(relative, cx, s.number())
                    val y = absCoord(relative, cy, s.number())
                    quad(out, cx, cy, qx, qy, x, y)
                    lastCtrlX = qx
                    lastCtrlY = qy
                    cx = x
                    cy = y
                    prevCurve = false
                    prevQuad = true
                }
                'a' -> {
                    val rx = s.number()
                    val ry = s.number()
                    val angle = s.number()
                    // Flags are a single 0 or 1 so `00-2.4` is two flags and a number.
                    val large = s.flag()
                    val sweep = s.flag()
                    val x = absCoord(relative, cx, s.number())
                    val y = absCoord(relative, cy, s.number())
                    arc(out, cx, cy, rx, ry, angle, large, sweep, x, y)
                    cx = x
                    cy = y
                    prevCurve = false
                    prevQuad = false
                }
                'z' -> {
                    out.add(Op.Close)
                    cx = sx
                    cy = sy
                    prevCurve = false
                    prevQuad = false
                }
                else -> throw IllegalArgumentException("unknown path command $cmd")
            }
        }
        return out
    }

    fun circle(cx: Float, cy: Float, r: Float): List<Op> {
        val k = 0.55228475f * r
        return listOf(
            Op.Move(cx + r, cy),
            Op.Cubic(cx + r, cy + k, cx + k, cy + r, cx, cy + r),
            Op.Cubic(cx - k, cy + r, cx - r, cy + k, cx - r, cy),
            Op.Cubic(cx - r, cy - k, cx - k, cy - r, cx, cy - r),
            Op.Cubic(cx + k, cy - r, cx + r, cy - k, cx + r, cy),
            Op.Close,
        )
    }

    fun roundRect(x: Float, y: Float, w: Float, h: Float, rx: Float): List<Op> {
        val r = min(rx, min(w, h) / 2f)
        if (r <= 0f) {
            return listOf(
                Op.Move(x, y),
                Op.Line(x + w, y),
                Op.Line(x + w, y + h),
                Op.Line(x, y + h),
                Op.Close,
            )
        }
        val k = 0.55228475f * r
        return listOf(
            Op.Move(x + r, y),
            Op.Line(x + w - r, y),
            Op.Cubic(x + w - r + k, y, x + w, y + r - k, x + w, y + r),
            Op.Line(x + w, y + h - r),
            Op.Cubic(x + w, y + h - r + k, x + w - r + k, y + h, x + w - r, y + h),
            Op.Line(x + r, y + h),
            Op.Cubic(x + r - k, y + h, x, y + h - r + k, x, y + h - r),
            Op.Line(x, y + r),
            Op.Cubic(x, y + r - k, x + r - k, y, x + r, y),
            Op.Close,
        )
    }

    private fun absCoord(relative: Boolean, origin: Float, value: Float): Float {
        return if (relative) origin + value else value
    }

    private fun quad(
        out: MutableList<Op>,
        x0: Float,
        y0: Float,
        qx: Float,
        qy: Float,
        x: Float,
        y: Float,
    ) {
        val c1x = x0 + (2f / 3f) * (qx - x0)
        val c1y = y0 + (2f / 3f) * (qy - y0)
        val c2x = x + (2f / 3f) * (qx - x)
        val c2y = y + (2f / 3f) * (qy - y)
        out.add(Op.Cubic(c1x, c1y, c2x, c2y, x, y))
    }

    private fun arc(
        out: MutableList<Op>,
        x1: Float,
        y1: Float,
        rxIn: Float,
        ryIn: Float,
        angleDeg: Float,
        large: Boolean,
        sweep: Boolean,
        x2: Float,
        y2: Float,
    ) {
        if (rxIn == 0f || ryIn == 0f || (x1 == x2 && y1 == y2)) {
            out.add(Op.Line(x2, y2))
            return
        }
        var rx = abs(rxIn)
        var ry = abs(ryIn)
        val phi = Math.toRadians(angleDeg.toDouble())
        val cosPhi = cos(phi)
        val sinPhi = sin(phi)
        val dx = ((x1 - x2) / 2f).toDouble()
        val dy = ((y1 - y2) / 2f).toDouble()
        val x1p = (cosPhi * dx + sinPhi * dy)
        val y1p = (-sinPhi * dx + cosPhi * dy)
        var rx2 = rx * rx.toDouble()
        var ry2 = ry * ry.toDouble()
        val x1p2 = x1p * x1p
        val y1p2 = y1p * y1p
        val lambda = x1p2 / rx2 + y1p2 / ry2
        if (lambda > 1.0) {
            val scale = sqrt(lambda)
            rx = (rx * scale).toFloat()
            ry = (ry * scale).toFloat()
            rx2 = rx * rx.toDouble()
            ry2 = ry * ry.toDouble()
        }
        var num = rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2
        val den = rx2 * y1p2 + ry2 * x1p2
        if (num < 0.0) {
            num = 0.0
        }
        var coef = if (den == 0.0) 0.0 else sqrt(num / den)
        if (large == sweep) {
            coef = -coef
        }
        val cxp = coef * rx * y1p / ry
        val cyp = coef * -ry * x1p / rx
        val cx = (cosPhi * cxp - sinPhi * cyp + (x1 + x2) / 2.0)
        val cy = (sinPhi * cxp + cosPhi * cyp + (y1 + y2) / 2.0)
        val theta1 = angle(1.0, 0.0, (x1p - cxp) / rx, (y1p - cyp) / ry)
        var dtheta = angle(
            (x1p - cxp) / rx,
            (y1p - cyp) / ry,
            (-x1p - cxp) / rx,
            (-y1p - cyp) / ry,
        )
        if (!sweep && dtheta > 0) {
            dtheta -= 2.0 * PI
        }
        if (sweep && dtheta < 0) {
            dtheta += 2.0 * PI
        }
        var remaining = dtheta
        var start = theta1
        val maxStep = PI / 2.0
        while (abs(remaining) > 1e-4) {
            val step = when {
                remaining > maxStep -> maxStep
                remaining < -maxStep -> -maxStep
                else -> remaining
            }
            cubicArc(out, cx, cy, rx.toDouble(), ry.toDouble(), phi, start, start + step)
            start += step
            remaining -= step
        }
        val last = out.lastOrNull()
        if (last is Op.Cubic && (last.x != x2 || last.y != y2)) {
            out[out.lastIndex] = last.copy(x = x2, y = y2)
        }
    }

    private fun cubicArc(
        out: MutableList<Op>,
        cx: Double,
        cy: Double,
        rx: Double,
        ry: Double,
        phi: Double,
        a: Double,
        b: Double,
    ) {
        val k = (4.0 / 3.0) * tan((b - a) / 4.0)
        val cosA = cos(a)
        val sinA = sin(a)
        val cosB = cos(b)
        val sinB = sin(b)
        val p0x = rx * cosA
        val p0y = ry * sinA
        val p3x = rx * cosB
        val p3y = ry * sinB
        val p1x = p0x + k * (-rx * sinA)
        val p1y = p0y + k * (ry * cosA)
        val p2x = p3x - k * (-rx * sinB)
        val p2y = p3y - k * (ry * cosB)
        val c1 = rotate(p1x, p1y, phi, cx, cy)
        val c2 = rotate(p2x, p2y, phi, cx, cy)
        val end = rotate(p3x, p3y, phi, cx, cy)
        out.add(Op.Cubic(c1.first, c1.second, c2.first, c2.second, end.first, end.second))
    }

    private fun rotate(x: Double, y: Double, phi: Double, cx: Double, cy: Double): Pair<Float, Float> {
        val cosPhi = cos(phi)
        val sinPhi = sin(phi)
        return ((cosPhi * x - sinPhi * y + cx).toFloat()) to ((sinPhi * x + cosPhi * y + cy).toFloat())
    }

    private fun angle(ux: Double, uy: Double, vx: Double, vy: Double): Double {
        val dot = ux * vx + uy * vy
        val len = hypot(ux, uy) * hypot(vx, vy)
        if (len == 0.0) {
            return 0.0
        }
        var ang = acos((dot / len).coerceIn(-1.0, 1.0))
        if (ux * vy - uy * vx < 0) {
            ang = -ang
        }
        return ang
    }

    private const val COMMANDS = "MmZzLlHhVvCcSsQqTtAa"

    private class Scanner(val text: String) {
        var index = 0

        fun eof(): Boolean {
            skipSep()
            return index >= text.length
        }

        fun peek(): Char? {
            skipSep()
            return if (index >= text.length) null else text[index]
        }

        fun read(): Char = text[index++]

        fun skipSep() {
            while (index < text.length && (text[index].isWhitespace() || text[index] == ',')) {
                index++
            }
        }

        fun flag(): Boolean {
            skipSep()
            if (index >= text.length || (text[index] != '0' && text[index] != '1')) {
                throw IllegalArgumentException("missing arc flag in path")
            }
            return text[index++] == '1'
        }

        fun number(): Float {
            skipSep()
            if (index >= text.length) {
                throw IllegalArgumentException("missing number in path")
            }
            val start = index
            val c = text[index]
            if (c == '+' || c == '-') {
                index++
            }
            var dot = false
            var digits = false
            while (index < text.length) {
                val ch = text[index]
                when {
                    ch.isDigit() -> {
                        digits = true
                        index++
                    }
                    ch == '.' && !dot -> {
                        dot = true
                        index++
                    }
                    else -> break
                }
            }
            if (!digits && !(dot && index > start + 1)) {
                throw IllegalArgumentException("bad number in path")
            }
            return text.substring(start, index).toFloat()
        }
    }
}
