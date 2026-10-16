package de.tillmaessen.fernanzeiger.assistant

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.util.AttributeSet
import android.view.Choreographer
import android.view.View
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt
import kotlin.math.tan

/**
 * Two flat eyes. Paths and paints are reused; [onDraw] does not allocate.
 * The choreographer steps the rig and [invalidate]s only this view.
 */
class AssistantView(context: Context, attrs: AttributeSet? = null) : View(context, attrs) {
    val runtime: RigRuntime = RigRuntime(load(context))

    var showFps: Boolean = false
    var onOpenDebug: (() -> Unit)? = null

    private val drawer = EyeDrawer()
    private val frameCallback = Choreographer.FrameCallback { nanos -> onFrame(nanos) }
    private var running = false
    private var haveClock = false
    private var frameNow = 0L
    private var lastDraw = 0L
    private var eyePx = 1f
    private var tilePx = 1f
    private var frames = 0
    private var fpsWindow = 0L
    private var fpsShown = -1
    private var fpsText = "0 fps"
    private var pendingPreset: String? = null
    private var pendingSequence: String? = null
    private var presentUntil = 0L

    init {
        setBackgroundColor(0)
        setLayerType(LAYER_TYPE_HARDWARE, null)
        isLongClickable = true
        isHapticFeedbackEnabled = false
        contentDescription = "Assistent"
        setOnLongClickListener {
            val open = onOpenDebug ?: return@setOnLongClickListener false
            open()
            true
        }
    }

    fun presetNames(): List<String> = runtime.doc.presets.keys.toList()

    fun sequenceNames(): List<String> = runtime.doc.sequences.keys.toList()

    fun tileNames(): List<String> = runtime.doc.tileStates.keys.toList()

    fun shapeNames(): List<String> = runtime.doc.shapes

    fun applyPreset(name: String) {
        if (!haveClock) {
            pendingPreset = name
            return
        }
        runtime.applyPreset(name, frameNow)
        holdFrame()
        wake()
    }

    fun playSequence(name: String) {
        if (!haveClock) {
            pendingSequence = name
            return
        }
        runtime.playSequence(name, frameNow)
        holdFrame()
        wake()
    }

    fun setTile(name: String) {
        runtime.setTile(name)
        holdFrame()
        wake()
    }

    fun setNight(enabled: Boolean) {
        runtime.night = enabled
        holdFrame()
        wake()
    }

    fun setBoardEyes(enabled: Boolean) {
        runtime.boardEyes = enabled
        holdFrame()
        wake()
    }

    fun setIdle(blink: Boolean? = null, saccade: Boolean? = null, wander: Boolean? = null) {
        var changed = false
        if (blink != null && runtime.blinkEnabled != blink) {
            runtime.blinkEnabled = blink
            changed = true
        }
        if (saccade != null && runtime.saccadeEnabled != saccade) {
            runtime.saccadeEnabled = saccade
            changed = true
        }
        if (wander != null && runtime.wanderEnabled != wander) {
            runtime.wanderEnabled = wander
            changed = true
        }
        if (changed) {
            wake()
        }
    }

    fun setShape(shape: String) {
        if (!haveClock) {
            return
        }
        runtime.setShape(shape, frameNow)
        wake()
    }

    fun setFillFrom(from: String) {
        runtime.setFillFrom(from)
        wake()
    }

    fun setRigParam(name: String, value: Float) {
        if (!haveClock) {
            return
        }
        runtime.setRigParam(name, value, frameNow)
        wake()
    }

    fun rigParam(name: String): Float = runtime.rigParam(name)

    fun currentShape(): String = runtime.left.swap.pending

    fun currentFillFrom(): String = runtime.left.fillFrom

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        if (visibility == VISIBLE) {
            running = true
            Choreographer.getInstance().postFrameCallback(frameCallback)
        }
    }

    override fun onDetachedFromWindow() {
        running = false
        Choreographer.getInstance().removeFrameCallback(frameCallback)
        super.onDetachedFromWindow()
    }

    override fun onVisibilityChanged(changedView: View, visibility: Int) {
        super.onVisibilityChanged(changedView, visibility)
        if (changedView != this) {
            return
        }
        if (visibility == VISIBLE && isAttachedToWindow) {
            running = true
            Choreographer.getInstance().postFrameCallback(frameCallback)
        } else if (visibility != VISIBLE) {
            running = false
            Choreographer.getInstance().removeFrameCallback(frameCallback)
        }
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        if (visibility != VISIBLE) {
            running = false
            Choreographer.getInstance().removeFrameCallback(frameCallback)
        } else if (this.visibility == VISIBLE && isAttachedToWindow) {
            running = true
            Choreographer.getInstance().postFrameCallback(frameCallback)
        }
    }

    override fun onDraw(canvas: Canvas) {
        if (width <= 0 || height <= 0) {
            return
        }
        updateScale()
        val corner = TileMetrics.CORNER_DP * tilePx
        drawer.draw(
            canvas,
            runtime,
            width.toFloat(),
            height.toFloat(),
            eyePx,
            tilePx,
            corner,
            frameNow,
            showFps,
            fpsText,
            resources.displayMetrics.density,
        )
    }

    private fun onFrame(nanos: Long) {
        if (!running) {
            return
        }
        val choreographer = Choreographer.getInstance()
        choreographer.removeFrameCallback(frameCallback)
        val now = nanos / 1_000_000L
        frameNow = now
        haveClock = true
        if (width > 0) {
            updateScale()
            val density = resources.displayMetrics.density.coerceAtLeast(0.1f)
            val inset = runtime.doc.pair.boundsInset * tilePx
            runtime.spanXDp = ((width - 2f * inset) / density).coerceAtLeast(1f)
            runtime.spanYDp = ((height - 2f * inset) / density).coerceAtLeast(1f)
        }
        if (!runtime.started) {
            runtime.start(now)
        }
        val preset = pendingPreset
        if (preset != null) {
            pendingPreset = null
            runtime.applyPreset(preset, now)
            presentUntil = now + BG_FADE_MS
        }
        val sequence = pendingSequence
        if (sequence != null) {
            pendingSequence = null
            runtime.playSequence(sequence, now)
            presentUntil = now + BG_FADE_MS
        }
        val due = runtime.nextDeadline(now) <= now
        val presenting = now <= presentUntil
        val first = lastDraw == 0L
        if (!first && !presenting && !runtime.needsFrames(now) && !due) {
            val wait = (runtime.nextDeadline(now) - now).coerceIn(1L, 10_000L)
            choreographer.postFrameCallbackDelayed(frameCallback, wait)
            return
        }
        val budget = runtime.frameIntervalMs(now)
        if (lastDraw != 0L && now - lastDraw < budget) {
            choreographer.postFrameCallbackDelayed(frameCallback, budget - (now - lastDraw))
            return
        }
        runtime.step(now)
        lastDraw = now
        noteFps(now)
        invalidate()
        val next = runtime.frameIntervalMs(now)
        if (presenting || runtime.needsFrames(now) || runtime.nextDeadline(now) <= now + next) {
            choreographer.postFrameCallbackDelayed(frameCallback, next)
        } else {
            val wait = (runtime.nextDeadline(now) - now).coerceIn(next, 10_000L)
            choreographer.postFrameCallbackDelayed(frameCallback, wait)
        }
    }

    private fun noteFps(now: Long) {
        if (fpsWindow == 0L) {
            fpsWindow = now
        }
        frames++
        val span = now - fpsWindow
        if (span < 500L) {
            return
        }
        val fps = ((frames * 1000f) / span.toFloat()).roundToInt()
        if (fps != fpsShown) {
            fpsShown = fps
            fpsText = "$fps fps"
        }
        frames = 0
        fpsWindow = now
    }

    private fun updateScale() {
        val density = resources.displayMetrics.density
        if (width <= 0 || height <= 0 || density <= 0f) {
            return
        }
        val bucket = TileMetrics.bucket(width, height, density)
        val authored = runtime.doc.eye.w
        val sizeW = runtime.doc.sizes[bucket]?.w ?: authored
        val eyeScale = if (authored <= 0f) 1f else sizeW / authored
        val fit = min(width / (refW(bucket) * density), height / (refH(bucket) * density)).coerceAtLeast(0f)
        tilePx = density * fit
        eyePx = eyeScale * tilePx
    }

    private fun refW(bucket: String): Float {
        return when (bucket) {
            "fullscreen" -> TileMetrics.FULL_W_DP
            else -> TileMetrics.REF_TILE_DP
        }
    }

    private fun refH(bucket: String): Float {
        return when (bucket) {
            "2x1" -> TileMetrics.REF_2X1_H_DP
            "fullscreen" -> TileMetrics.FULL_H_DP
            else -> TileMetrics.REF_TILE_DP
        }
    }

    private fun holdFrame() {
        if (haveClock) {
            presentUntil = frameNow + BG_FADE_MS
        }
    }

    private fun wake() {
        if (!running) {
            return
        }
        Choreographer.getInstance().postFrameCallback(frameCallback)
    }

    companion object {
        private fun load(context: Context): AssistantMotion {
            return try {
                context.assets.open("assistant-motion.json").bufferedReader().use { reader ->
                    MotionLoader.parse(reader.readText())
                }
            } catch (_: Exception) {
                MotionDefaults.document(recovered = true)
            }
        }

        const val BG_FADE_MS = 200L
    }
}

/** Reused paths, paints, and point buffers for one tile. */
private class EyeDrawer {
    private val shapePath = Path()
    private val fillPath = Path()
    private val clipPath = Path()
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
    }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.MONOSPACE
        textAlign = Paint.Align.LEFT
    }
    private val rect = RectF()
    private val xs = FloatArray(EyeGeometry.CAPACITY)
    private val ys = FloatArray(EyeGeometry.CAPACITY)
    private val outX = FloatArray(EyeGeometry.CAPACITY + 8)
    private val outY = FloatArray(EyeGeometry.CAPACITY + 8)
    private var bgFrom = 0
    private var bgTo = 0
    private var bgStart = 0L
    private var bgReady = false

    fun draw(
        canvas: Canvas,
        runtime: RigRuntime,
        width: Float,
        height: Float,
        eyePx: Float,
        tilePx: Float,
        corner: Float,
        now: Long,
        showFps: Boolean,
        fpsText: String,
        density: Float,
    ) {
        val background = hexToArgb(runtime.background())
        drawBackground(canvas, background, now, width, height, corner)
        clipPath.rewind()
        rect.set(0f, 0f, width, height)
        clipPath.addRoundRect(rect, corner, corner, Path.Direction.CW)
        canvas.save()
        canvas.clipPath(clipPath)
        val inset = runtime.doc.pair.boundsInset * tilePx
        val innerW = (width - 2f * inset).coerceAtLeast(1f)
        val innerH = (height - 2f * inset).coerceAtLeast(1f)
        val px = inset + runtime.pairX.value * innerW
        val py = inset + runtime.pairY.value * innerH
        val leftW = runtime.left.w.value * eyePx
        val rightW = runtime.right.w.value * eyePx
        val gap = runtime.spacing.value * leftW
        drawEye(
            canvas,
            runtime,
            runtime.left,
            px - gap / 2f - leftW / 2f,
            py,
            eyePx,
            now,
        )
        drawEye(
            canvas,
            runtime,
            runtime.right,
            px + gap / 2f + rightW / 2f,
            py,
            eyePx,
            now,
        )
        canvas.restore()
        if (showFps) {
            drawFps(canvas, fpsText, density)
        }
    }

    private fun drawBackground(canvas: Canvas, color: Int, now: Long, width: Float, height: Float, corner: Float) {
        if (!bgReady) {
            bgFrom = color
            bgTo = color
            bgReady = true
        } else if (color != bgTo) {
            bgFrom = bgTo
            bgTo = color
            bgStart = now
        }
        val t = if (bgFrom == bgTo) {
            1f
        } else {
            ((now - bgStart).toFloat() / AssistantView.BG_FADE_MS.toFloat()).coerceIn(0f, 1f)
        }
        if (t >= 1f) {
            bgFrom = bgTo
        }
        paint.style = Paint.Style.FILL
        paint.strokeWidth = 0f
        paint.alpha = 255
        paint.color = bgFrom
        rect.set(0f, 0f, width, height)
        canvas.drawRoundRect(rect, corner, corner, paint)
        if (t < 1f) {
            paint.color = bgTo
            paint.alpha = (t * 255f).toInt().coerceIn(0, 255)
            canvas.drawRoundRect(rect, corner, corner, paint)
            paint.alpha = 255
        }
    }

    private fun drawEye(
        canvas: Canvas,
        runtime: RigRuntime,
        eye: EyePose,
        cx: Float,
        cy: Float,
        eyePx: Float,
        now: Long,
    ) {
        val w = eye.w.value * eyePx
        val h = eye.h.value * eyePx
        if (w < 1f || h < 1f) {
            return
        }
        val shape = eye.swap.shape
        canvas.save()
        val dx = (eye.offsetX.value + runtime.saccadeX.value) * eyePx
        val dy = (eye.offsetY.value + runtime.saccadeY.value) * eyePx
        canvas.translate(cx + dx, cy + dy)
        canvas.rotate(eye.rotation.value + runtime.saccadeR.value)
        val sx = eye.squashX.value.coerceAtLeast(0.02f)
        val sy = runtime.squashY(eye, now).coerceAtLeast(0.02f)
        canvas.scale(sx, sy)
        paint.color = hexToArgb(runtime.eyeColor(eye))
        paint.alpha = 255
        if (shape == "crescent") {
            strokeCrescent(canvas, w, h)
            canvas.restore()
            return
        }
        buildShape(shapePath, shape, w, h, eye.radius.value)
        canvas.save()
        canvas.clipPath(shapePath)
        val outline = eye.outline.value * eyePx
        val ol = if (outline > 0.5f) outline else 0f
        if (ol > 0f) {
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = ol * 2f
            canvas.drawPath(shapePath, paint)
        }
        val iw = if (ol > 0f) w - 2f * ol else w
        val ih = if (ol > 0f) h - 2f * ol else h
        val fill = runtime.fillOf(eye)
        val cut = eye.fillCut.value
        if (iw > 1f && ih > 1f && fill > 0f) {
            if (fill >= 0.999f && abs(cut) < 0.01f) {
                paint.style = Paint.Style.FILL
                paint.strokeWidth = 0f
                if (ol > 0f) {
                    buildShape(fillPath, shape, iw, ih, eye.radius.value)
                    canvas.drawPath(fillPath, paint)
                } else {
                    canvas.drawPath(shapePath, paint)
                }
            } else {
                drawRoundedFill(canvas, shape, w, iw, ih, eye.radius.value, fill, cut, runtime.fillFromOf(eye), ol)
            }
        }
        canvas.restore()
        canvas.restore()
    }

    private fun drawRoundedFill(
        canvas: Canvas,
        shape: String,
        fullW: Float,
        iw: Float,
        ih: Float,
        radius: Float,
        fill: Float,
        cut: Float,
        fillFrom: String,
        outline: Float,
    ) {
        val fillHeight = fill * ih
        val round = EyeGeometry.fillRadius(outline, iw, fullW, fillHeight)
        val sampleW = (iw - 2f * round).coerceAtLeast(1f)
        val sampleH = (ih - 2f * round).coerceAtLeast(1f)
        val n = EyeGeometry.sample(shape, sampleW, sampleH, radius, xs, ys)
        val slope = tan(Math.toRadians(cut.toDouble())).toFloat()
        val shift = round * sqrt(1f + slope * slope)
        val ax: Float
        val by: Float
        val c: Float
        if (fillFrom == "top") {
            val y0 = -ih / 2f + fillHeight
            ax = slope
            by = -1f
            c = y0 - shift
        } else {
            val y0 = ih / 2f - fillHeight
            ax = -slope
            by = 1f
            c = -(y0 + shift)
        }
        val count = EyeGeometry.clip(xs, ys, n, ax, by, c, outX, outY)
        if (count <= 2) {
            return
        }
        fillPath.rewind()
        fillPath.moveTo(outX[0], outY[0])
        for (i in 1 until count) {
            fillPath.lineTo(outX[i], outY[i])
        }
        fillPath.close()
        paint.style = Paint.Style.FILL_AND_STROKE
        paint.strokeJoin = Paint.Join.ROUND
        paint.strokeWidth = round * 2f
        canvas.drawPath(fillPath, paint)
    }

    private fun strokeCrescent(canvas: Canvas, w: Float, h: Float) {
        val thickness = min(w, h) * 0.34f
        crescent(shapePath, w, h, thickness)
        paint.style = Paint.Style.STROKE
        paint.strokeCap = Paint.Cap.ROUND
        paint.strokeWidth = thickness
        canvas.drawPath(shapePath, paint)
    }

    private fun buildShape(path: Path, shape: String, w: Float, h: Float, radius: Float) {
        path.rewind()
        when (shape) {
            "oval", "circle" -> {
                rect.set(-w / 2f, -h / 2f, w / 2f, h / 2f)
                path.addOval(rect, Path.Direction.CW)
            }
            "half" -> half(path, w, h)
            "bowl" -> bowl(path, w, h)
            "tri" -> tri(path, w, h)
            else -> {
                val cap = (min(w, h) / 2f * radius.coerceIn(0.05f, 1f)).coerceAtMost(min(w, h) / 2f)
                rect.set(-w / 2f, -h / 2f, w / 2f, h / 2f)
                path.addRoundRect(rect, cap, cap, Path.Direction.CW)
            }
        }
    }

    private fun half(path: Path, w: Float, h: Float) {
        val a = w / 2f
        val b = h / 2f
        val rr = min(w, h) * 0.18f
        val cy = b - rr
        val ry = (h - rr).coerceAtLeast(1f)
        rect.set(-a, cy - ry, a, cy + ry)
        path.moveTo(-a, cy)
        path.arcTo(rect, 180f, 180f)
        path.quadTo(a, b, a - rr, b)
        path.lineTo(-a + rr, b)
        path.quadTo(-a, b, -a, cy)
        path.close()
    }

    private fun bowl(path: Path, w: Float, h: Float) {
        val a = w / 2f
        val b = h / 2f
        rect.set(-a, -b - h, a, -b + h)
        path.moveTo(-a, -b)
        path.arcTo(rect, 180f, -180f)
        path.close()
    }

    private fun tri(path: Path, w: Float, h: Float) {
        val a = w / 2f
        val b = h / 2f
        path.moveTo(0f, -b)
        path.quadTo(a * 0.25f, -b, a, b * 0.7f)
        path.quadTo(a, b, a * 0.7f, b)
        path.lineTo(-a * 0.7f, b)
        path.quadTo(-a, b, -a, b * 0.7f)
        path.quadTo(-a * 0.25f, -b, 0f, -b)
        path.close()
    }

    private fun crescent(path: Path, w: Float, h: Float, thickness: Float) {
        val a = w / 2f
        val cy = h / 2f - thickness / 2f
        val rx = (a - thickness / 2f).coerceAtLeast(0.5f)
        val ry = (h - thickness).coerceAtLeast(0.5f)
        rect.set(-rx, cy - ry, rx, cy + ry)
        path.rewind()
        path.moveTo(-rx, cy)
        path.arcTo(rect, 180f, 180f)
    }

    private fun drawFps(canvas: Canvas, text: String, density: Float) {
        val pad = 4f * density
        textPaint.textSize = 12f * density
        textPaint.color = 0xFFF6EFD3.toInt()
        val textWidth = textPaint.measureText(text)
        paint.style = Paint.Style.FILL
        paint.color = 0xCC12151C.toInt()
        paint.alpha = 255
        rect.set(pad, pad, pad * 3f + textWidth, pad * 2f + textPaint.textSize)
        canvas.drawRoundRect(rect, 4f * density, 4f * density, paint)
        canvas.drawText(text, pad * 2f, pad + textPaint.textSize, textPaint)
    }
}
