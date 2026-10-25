package de.tillmaessen.fernanzeiger.assistant

import android.content.Context
import android.graphics.Canvas
import android.graphics.Outline
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.util.AttributeSet
import android.util.Log
import android.view.Choreographer
import android.view.View
import android.view.ViewOutlineProvider
import de.tillmaessen.fernanzeiger.ClockFormat
import de.tillmaessen.fernanzeiger.FrameLabels
import de.tillmaessen.fernanzeiger.PanelGrid
import de.tillmaessen.fernanzeiger.PanelTheme
import de.tillmaessen.fernanzeiger.PanelType
import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.Rest
import de.tillmaessen.fernanzeiger.proto.MessageSurface
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt
import kotlin.math.tan

/**
 * Two flat eyes. Paths and paints are reused; [onDraw] does not allocate.
 * The choreographer [invalidate]s only this view. Active motion takes the next
 * vsync; a settled rig sleeps until the next idle event.
 */
class AssistantView(context: Context, attrs: AttributeSet? = null) : View(context, attrs) {
    val runtime: RigRuntime = RigRuntime(load(context))

    var showFps: Boolean = false
    var onOpenDebug: (() -> Unit)? = null

    private val drawer = EyeDrawer()
    private val fonts = PanelType(context)
    private val displayFace = fonts.display
    private val regularFace = fonts.regular
    private val semiFace = fonts.semi
    private val boldFace = fonts.bold
    private val taps = AssistantTaps()
    private var timeText = ""
    private var dateText = ""
    private var shownMinute = Long.MIN_VALUE
    private var pendingCue: AssistantCue? = null
    private var pendingTemplate: ClockOption? = null
    var onShortTap: (() -> Unit)? = null
    var onMessageAck: ((String) -> Unit)? = null
    var onTakeover: ((Message.MessageShow) -> Unit)? = null
    var tapWidgetId: String = "assistant"
    private var shown: ShownMessage? = null
    private var pendingMessage: Message.MessageShow? = null
    private var pendingRest: Rest.Event? = null
    private var holdUntil = -1L // a state a cue from the hub set ends then
    private var asleep = false // night sleep: the night rules for messages
    private var napping = false // day sleep: the eyes are shut, messages wake it
    private var dozeUntil = -1L
    private var revealAt = -1L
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
    private var density = 1f
    private var outlineRadius = -1f
    private var pendingPreset: String? = null
    private var pendingSequence: String? = null
    private var presentUntil = 0L

    init {
        setBackgroundColor(0)
        // A hardware layer re-renders an offscreen buffer on every invalidate.
        // On API 23 that, plus clipPath, measured about 21 fps. This view is already
        // separate from FrameView, so the window display list isolates the redraw.
        setLayerType(LAYER_TYPE_NONE, null)
        outlineProvider = object : ViewOutlineProvider() {
            override fun getOutline(view: View, outline: Outline) {
                outline.setRoundRect(0, 0, view.width, view.height, outlineRadius.coerceAtLeast(0f))
            }
        }
        clipToOutline = true
        isClickable = true
        isLongClickable = true
        isHapticFeedbackEnabled = false
        contentDescription = "Assistent"
        setOnClickListener {
            val current = shown
            if (current != null && current.surface != "takeover") {
                onMessageAck?.invoke(current.id)
                return@setOnClickListener
            }
            onShortTap?.invoke()
            val cue = taps.onTap(frameNow, runtime.doc.presets.keys, runtime.doc.sequences.keys)
            if (cue.preset != null || cue.sequence != null) {
                applyCue(AssistantCue(preset = cue.preset, sequence = cue.sequence), allowPending = false)
            }
            wake()
        }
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

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        updateScale()
        syncOutline()
    }

    override fun onDraw(canvas: Canvas) {
        if (width <= 0 || height <= 0) {
            return
        }
        updateScale()
        drawer.draw(
            canvas,
            runtime,
            width.toFloat(),
            height.toFloat(),
            eyePx,
            tilePx,
            frameNow,
            showFps,
            fpsText,
            density,
            timeText,
            dateText,
            displayFace,
            regularFace,
            boldFace,
        )
        drawer.drawMessage(
            canvas,
            shown,
            width.toFloat(),
            height.toFloat(),
            frameNow,
            regularFace,
            semiFace,
            boldFace,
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
        pendingTemplate?.let { option ->
            pendingTemplate = null
            runtime.setTemplateClock(option, now)
        }
        pendingCue?.let { cue ->
            pendingCue = null
            applyCue(cue, allowPending = false)
        }
        pendingRest?.let { event ->
            pendingRest = null
            applyRest(event, now)
        }
        pendingMessage?.let { message ->
            pendingMessage = null
            showMessage(message)
        }
        if (revealAt in 0..now) {
            revealAt = -1L
            reveal(now)
        }
        if (asleep && dozeUntil in 0..now) {
            dozeUntil = -1L
            applyCue(AssistantCue(preset = "schlaeft"), allowPending = false)
        }
        if (holdUntil in 0..now) {
            holdUntil = -1L
            // The state of a cue is over: neutral, or the badge's look while a message waits. A bubble or
            // a takeover plays by its own timing and is left alone.
            val current = shown
            if (!asleep && !napping && (current == null || current.surface == "badge")) {
                applyCue(AssistantCue(preset = if (current != null) "hat_nachricht" else "wach_neutral"), allowPending = false)
            }
        }
        demoteBubble(now)
        val calm = taps.calmPreset(now, runtime.doc.presets.keys)
        if (calm != null) {
            applyCue(AssistantCue(preset = calm), allowPending = false)
        }
        val clockDirty = syncClockLabels()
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
        // Sleep: play sleep_close (eyes to the corner), then hold still — no breath, no z.
        val wasFrozen = runtime.frozen
        val resting = asleep || napping
        val busy = dozeUntil >= 0L || runtime.sequence.playing || !runtime.settled()
        runtime.setFrozen(resting && !busy)
        val deadline = paceDeadline(now)
        val due = deadline <= now
        val presenting = now <= presentUntil
        val first = lastDraw == 0L
        val animating = first || presenting || due || runtime.needsFrames(now) || wasFrozen != runtime.frozen
        if (!animating) {
            if (clockDirty) {
                invalidate()
            }
            choreographer.postFrameCallbackDelayed(
                frameCallback,
                FramePace.delayMs(animating = false, now = now, deadline = deadline),
            )
            return
        }
        val startedNs = System.nanoTime()
        runtime.step(now)
        lastDraw = now
        val still = now <= presentUntil || runtime.needsFrames(now)
        noteFps(now, still)
        // invalidate() dirties this view only. FrameView is a sibling and keeps its display list.
        invalidate()
        val breathOnly = still && breathOnly(now)
        if (breathOnly) {
            val spent = (System.nanoTime() - startedNs) / 1_000_000L
            choreographer.postFrameCallbackDelayed(frameCallback, (runtime.frameIntervalMs(now) - spent).coerceAtLeast(0L))
        } else if (still || runtime.nextDeadline(now) <= now + VSYNC_MS) {
            choreographer.postFrameCallback(frameCallback)
        } else {
            choreographer.postFrameCallbackDelayed(
                frameCallback,
                FramePace.delayMs(animating = false, now = now, deadline = paceDeadline(now)),
            )
        }
    }

    /** Night breathing is the only motion. Springs have settled, so 30 fps is enough. */
    private fun breathOnly(now: Long): Boolean {
        return runtime.night &&
            runtime.settled() &&
            !runtime.blink.active &&
            !runtime.sequence.playing &&
            !runtime.left.swap.active &&
            !runtime.right.swap.active &&
            now >= runtime.manualUntil
    }

    private fun noteFps(now: Long, animating: Boolean) {
        if (!animating) {
            frames = 0
            fpsWindow = 0L
            return
        }
        if (fpsWindow == 0L) {
            fpsWindow = now
        }
        frames++
        val span = now - fpsWindow
        if (span < 1000L) {
            return
        }
        val fps = ((frames * 1000f) / span.toFloat()).roundToInt()
        if (fps != fpsShown) {
            fpsShown = fps
            fpsText = "$fps fps"
        }
        Log.i(LOG_TAG, "fps=$fps")
        frames = 0
        fpsWindow = now
    }

    private fun updateScale() {
        val density = resources.displayMetrics.density
        if (width <= 0 || height <= 0 || density <= 0f) {
            return
        }
        this.density = density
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

    private fun syncOutline() {
        val radius = TileMetrics.CORNER_DP * tilePx
        if (radius == outlineRadius) {
            return
        }
        outlineRadius = radius
        invalidateOutline()
    }

    fun showMessage(message: Message.MessageShow) {
        if (!haveClock) {
            pendingMessage = message
            return
        }
        if (message.coalesced && shown?.id == message.id) {
            shown = shown?.copy(title = message.title, text = message.text, unread = message.unread)
            invalidate()
            return
        }
        val now = frameNow
        // Asleep, everything but a takeover waits as a badge: the eyes stay shut, and an important
        // message only stirs them for a moment.
        val sleepingBadge = asleep && message.surface != MessageSurface.Takeover
        shown = ShownMessage(
            id = message.id,
            title = message.title,
            text = message.text,
            priority = message.priority.wire,
            surface = if (sleepingBadge) "badge" else message.surface.wire,
            showMs = message.showMs,
            unread = message.unread,
            startedAt = now,
        )
        if (sleepingBadge) {
            val priority = message.priority.wire
            if (priority == "important" || priority == "critical") {
                applyCue(AssistantCue(preset = "doest"), allowPending = false)
                dozeUntil = now + MessageLayout.NIGHT_EYES_MS
            }
            wake()
            return
        }
        when (message.surface) {
            MessageSurface.Badge -> {
                if (message.eyes == "doest") {
                    applyCue(AssistantCue(preset = "doest"), allowPending = false)
                } else {
                    applyCue(AssistantCue(preset = "hat_nachricht"), allowPending = false)
                }
            }
            MessageSurface.Bubble -> applyCue(AssistantCue(sequence = "message"), allowPending = false)
            MessageSurface.Takeover -> {
                applyCue(AssistantCue(preset = "alarm", clock = "hidden"), allowPending = false)
                onTakeover?.invoke(message)
            }
        }
        wake()
    }

    fun clearMessage(id: String) {
        if (shown?.id != id) {
            return
        }
        shown = null
        // a takeover that ends at night: back to sleep
        applyCue(AssistantCue(preset = if (asleep) "schlaeft" else "wach_neutral"), allowPending = false)
        invalidate()
    }

    /** The panel rests (see `Rest`): the assistant dozes, goes to sleep, or wakes. */
    fun onRest(event: Rest.Event) {
        if (event == Rest.Event.NONE) {
            return
        }
        if (!haveClock) {
            pendingRest = event
            return
        }
        applyRest(event, frameNow)
    }

    private fun applyRest(event: Rest.Event, now: Long) {
        when (event) {
            Rest.Event.NONE -> Unit
            Rest.Event.DOZE -> applyCue(AssistantCue(preset = "doest"), allowPending = false)
            Rest.Event.ROUSE -> applyCue(AssistantCue(preset = "wach_neutral"), allowPending = false)
            Rest.Event.NAP -> {
                napping = true
                runtime.night = true
                dozeUntil = -1L
                applyCue(AssistantCue(sequence = "sleep_close"), allowPending = false)
            }
            Rest.Event.SLEEP -> {
                if (napping) { // already asleep: the night rules start, the eyes do not close again
                    napping = false
                    asleep = true
                    dozeUntil = -1L
                } else {
                    asleep = true
                    runtime.night = true
                    dozeUntil = -1L
                    applyCue(AssistantCue(sequence = "sleep_close"), allowPending = false)
                }
            }
            Rest.Event.SLEEP_NOW -> {
                napping = false
                asleep = true
                runtime.night = true
                dozeUntil = -1L
                applyCue(AssistantCue(preset = "schlaeft"), allowPending = false)
            }
            Rest.Event.WAKE -> {
                asleep = false
                napping = false
                runtime.night = false
                dozeUntil = -1L
                applyCue(AssistantCue(sequence = "wake"), allowPending = false)
                revealAt = if (shown?.surface == "badge") now + MessageLayout.WAKE_MS else -1L
            }
        }
        holdFrame()
        wake()
    }

    /** After waking: a badge that came in meanwhile plays again as a bubble. */
    private fun reveal(now: Long) {
        val current = shown ?: return
        if (asleep || current.surface != "badge") {
            return
        }
        shown = current.copy(surface = "bubble", startedAt = now, showMs = MessageLayout.showMs(current.priority, "bubble"))
        applyCue(AssistantCue(sequence = "message"), allowPending = false)
    }

    private fun demoteBubble(now: Long) {
        val current = shown ?: return
        if (current.surface != "bubble") {
            return
        }
        val limit = current.showMs ?: return
        if (now - current.startedAt < limit) {
            return
        }
        shown = current.copy(surface = "badge")
        applyCue(AssistantCue(preset = "hat_nachricht"), allowPending = false)
    }

    fun setTemplateClock(raw: String?) {
        val option = ClockOption.parse(raw) ?: ClockOption.AUTO
        if (!haveClock) {
            pendingTemplate = option
            return
        }
        runtime.setTemplateClock(option, frameNow)
        wake()
    }

    fun applyAssistant(preset: String?, sequence: String?, lookX: Float?, lookY: Float?, clock: String?) {
        applyCue(
            AssistantCue(fromHub = true, preset = preset, sequence = sequence, lookX = lookX, lookY = lookY, clock = clock),
            allowPending = true,
        )
    }

    private fun applyCue(cue: AssistantCue, allowPending: Boolean) {
        if (!haveClock) {
            if (allowPending) {
                pendingCue = cue
            }
            return
        }
        val now = frameNow
        var changed = false
        // Whatever sets the look now ends the state an earlier cue from the hub had; a cue from the hub
        // may start a new one that ends by itself.
        holdUntil = -1L
        if (cue.fromHub) {
            val hold = CueHold.holdMs(runtime.doc, cue.preset, cue.sequence)
            if (hold > 0L) {
                holdUntil = now + hold
            }
        }
        if (cue.preset != null && runtime.doc.presets.containsKey(cue.preset)) {
            runtime.applyPreset(cue.preset, now)
            changed = true
        }
        if (cue.sequence != null && runtime.doc.sequences.containsKey(cue.sequence)) {
            runtime.playSequence(cue.sequence, now)
            changed = true
        }
        if (cue.lookX != null && cue.lookY != null) {
            runtime.lookAt(cue.lookX, cue.lookY, now)
            changed = true
        }
        if (cue.clock != null) {
            val option = ClockOption.parse(cue.clock)
            if (option != null) {
                runtime.setClockOption(option, now)
                changed = true
            }
        }
        if (changed) {
            holdFrame()
            wake()
        }
    }

    private fun syncClockLabels(): Boolean {
        if (runtime.clock.opacity.target <= 0.02f && runtime.clock.opacity.value <= 0.02f) {
            return false
        }
        val wall = System.currentTimeMillis()
        val minute = wall / 60_000L
        if (minute == shownMinute && timeText.isNotEmpty()) {
            return false
        }
        shownMinute = minute
        val face = ClockFormat.face(wall)
        timeText = face.time
        dateText = FrameLabels.upper(face.date)
        return true
    }

    private fun paceDeadline(now: Long): Long {
        var deadline = runtime.nextDeadline(now)
        val calm = taps.holdUntil()
        if (calm > now) {
            deadline = minOf(deadline, calm)
        }
        for (at in longArrayOf(dozeUntil, revealAt, holdUntil)) {
            if (at > now) {
                deadline = minOf(deadline, at)
            }
        }
        if (runtime.clock.opacity.target > 0.02f) {
            val wall = System.currentTimeMillis()
            val remain = 60_000L - (wall % 60_000L)
            deadline = minOf(deadline, now + remain.coerceAtLeast(1L))
        }
        return deadline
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
        const val LOG_TAG = "FzAssistant"
        const val VSYNC_MS = 16L
    }
}

/**
 * Active motion asks for the next vsync (delay 0). Idle sleeps until the next blink,
 * saccade, or wander. A post-draw delay of 33 ms on top of the draw itself measured ~21 fps.
 */
internal object FramePace {
    fun delayMs(animating: Boolean, now: Long, deadline: Long): Long {
        if (animating) {
            return 0L
        }
        if (deadline == Long.MAX_VALUE) {
            return 10_000L
        }
        return (deadline - now).coerceIn(1L, 10_000L)
    }
}

private data class ShownMessage(
    val id: String,
    val title: String?,
    val text: String,
    val priority: String,
    val surface: String,
    val showMs: Long?,
    val unread: Int,
    val startedAt: Long,
)

/** Reused paths, paints, and point buffers for one tile. */
private class EyeDrawer {
    private val shapePath = Path()
    private val fillPath = Path()
    private val leftShape = ShapeCache()
    private val rightShape = ShapeCache()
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
        now: Long,
        showFps: Boolean,
        fpsText: String,
        density: Float,
        timeText: String,
        dateText: String,
        display: Typeface,
        sans: Typeface,
        bold: Typeface,
    ) {
        val background = hexToArgb(runtime.background())
        val corner = TileMetrics.CORNER_DP * tilePx
        drawBackground(canvas, background, now, width, height, corner)
        val inset = runtime.doc.pair.boundsInset * tilePx
        val innerW = (width - 2f * inset).coerceAtLeast(1f)
        val innerH = (height - 2f * inset).coerceAtLeast(1f)
        val px = inset + runtime.pairX.value * innerW
        val py = inset + runtime.pairY.value * innerH
        val scale = runtime.pairScale.value.coerceIn(0.05f, 2.5f)
        val leftW = runtime.left.w.value * eyePx * scale
        val rightW = runtime.right.w.value * eyePx * scale
        val gap = runtime.spacing.value * leftW
        drawEye(
            canvas,
            runtime,
            runtime.left,
            px - gap / 2f - leftW / 2f,
            py,
            eyePx * scale,
            now,
            leftShape,
        )
        drawEye(
            canvas,
            runtime,
            runtime.right,
            px + gap / 2f + rightW / 2f,
            py,
            eyePx * scale,
            now,
            rightShape,
        )
        val leftEdge = px - gap / 2f - leftW / 2f
        drawClock(canvas, runtime, width, height, timeText, dateText, display, bold)
        drawZz(canvas, runtime, leftEdge, py, width, height, now, display)
        if (showFps) {
            drawFps(canvas, fpsText, density, sans)
        }
    }

    fun drawMessage(
        canvas: Canvas,
        shown: ShownMessage?,
        width: Float,
        height: Float,
        now: Long,
        regular: Typeface,
        semi: Typeface,
        bold: Typeface,
    ) {
        val message = shown ?: return
        if (message.surface == "takeover" || width < 1f || height < 1f) {
            return
        }
        if (message.surface == "badge") {
            drawBadge(canvas, message, width, bold)
            return
        }
        val fraction = MessageLayout.bubbleFraction(now - message.startedAt)
        if (fraction <= 0f) {
            return
        }
        val inset = 16f
        val bubbleH = (height - inset * 2f) * fraction
        val left = width * 0.30f
        val right = width - inset
        val bottom = height - inset
        val top = bottom - bubbleH
        paint.style = Paint.Style.FILL
        paint.color = if (message.priority == "important") 0xFF7A5520.toInt() else 0xFF12151C.toInt()
        rect.set(left, top, right, bottom)
        canvas.drawRoundRect(rect, 16f, 16f, paint)
        paint.color = 0xFFF6EFD3.toInt()
        textPaint.color = 0xFFF6EFD3.toInt()
        textPaint.textAlign = Paint.Align.LEFT
        textPaint.alpha = 255
        var y = top + 28f
        textPaint.letterSpacing = 0f
        if (!message.title.isNullOrEmpty()) {
            textPaint.typeface = semi
            textPaint.textSize = 16f
            canvas.drawText(message.title, left + 16f, y, textPaint)
            y += 22f
        }
        textPaint.typeface = regular
        textPaint.textSize = 18f
        for (line in message.text.lineSequence().take(3)) {
            canvas.drawText(line, left + 16f, y, textPaint)
            y += 24f
            if (y > bottom - 8f) break
        }
    }

    private fun drawBadge(canvas: Canvas, message: ShownMessage, width: Float, bold: Typeface) {
        val label = if (message.unread > 9) "9+" else if (message.unread > 1) message.unread.toString() else "1"
        textPaint.typeface = bold
        textPaint.letterSpacing = 0f
        textPaint.textSize = 14f
        textPaint.textAlign = Paint.Align.CENTER
        textPaint.color = 0xFF12151C.toInt()
        textPaint.alpha = 255
        val cx = width - 28f
        val cy = 28f
        paint.style = Paint.Style.FILL
        paint.color = 0xFFFFB249.toInt()
        canvas.drawCircle(cx, cy, 14f, paint)
        canvas.drawText(label, cx, cy + 5f, textPaint)
    }

    private fun drawClock(
        canvas: Canvas,
        runtime: RigRuntime,
        width: Float,
        height: Float,
        timeText: String,
        dateText: String,
        display: Typeface,
        bold: Typeface,
    ) {
        val clock = runtime.clock
        val scale = clock.scale.value
        val opacity = clock.opacity.value
        if (scale <= 0.02f || opacity <= 0.02f || timeText.isEmpty() || width < 1f || height < 1f) {
            return
        }
        val habitat = runtime.doc.habitat
        val sx = width / habitat.refW
        val sy = height / habitat.refH
        textPaint.textAlign = Paint.Align.LEFT
        textPaint.color = PanelTheme.ink
        textPaint.alpha = (opacity * 255f).toInt().coerceIn(0, 255)
        if (clock.layoutName == "small" && dateText.isNotEmpty()) {
            // A tile label at the top-left, as on the clock widget. It stays put while the digits scale.
            textPaint.typeface = bold
            textPaint.letterSpacing = PanelTheme.trackLabel
            textPaint.textSize = PanelTheme.label * sy
            val pad = PanelGrid.TILE_PAD
            canvas.drawText(dateText, pad * sx, (pad + PanelTheme.label) * sy, textPaint)
        }
        canvas.save()
        canvas.translate(habitat.anchorX * sx, habitat.anchorY * sy)
        canvas.scale(scale, scale)
        textPaint.typeface = display
        textPaint.letterSpacing = 0f
        textPaint.textSize = habitat.basePx * sy
        canvas.drawText(timeText, 0f, 0f, textPaint)
        textPaint.alpha = 255
        canvas.restore()
    }

    /** Three z glyphs. Opacity, position, and size only — no blur. */
    private fun drawZz(
        canvas: Canvas,
        runtime: RigRuntime,
        leftEdge: Float,
        eyeY: Float,
        width: Float,
        height: Float,
        now: Long,
        display: Typeface,
    ) {
        val start = runtime.zzSince
        if (start < 0L || width < 1f || height < 1f) {
            return
        }
        val spec = runtime.doc.sleepZz
        val habitat = runtime.doc.habitat
        val sx = width / habitat.refW
        val sy = height / habitat.refH
        val originX = leftEdge + spec.anchorDx * sx
        val originY = eyeY + spec.anchorDy * sy
        textPaint.typeface = display
        textPaint.textAlign = Paint.Align.LEFT
        textPaint.color = 0xFF12151C.toInt()
        for (index in 0 until spec.count) {
            val frame = SleepZzMath.frame(spec, start, now, index) ?: continue
            if (frame.opacity <= 0.01f) {
                continue
            }
            textPaint.textSize = frame.size * sy
            textPaint.alpha = (frame.opacity * 255f).toInt().coerceIn(0, 255)
            canvas.drawText("z", originX + frame.dx * sx, originY + frame.dy * sy, textPaint)
        }
        textPaint.alpha = 255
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
        cache: ShapeCache,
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
        paint.style = Paint.Style.FILL
        paint.strokeWidth = 0f
        if (shape == "crescent") {
            strokeCrescent(canvas, w, h)
            canvas.restore()
            return
        }
        val outline = eye.outline.value * eyePx
        val ol = if (outline > 0.5f) outline else 0f
        val fill = runtime.fillOf(eye)
        val cut = eye.fillCut.value
        val solid = fill >= 0.999f && abs(cut) < 0.01f
        if (solid) {
            canvas.drawPath(cache.pathFor(shape, w, h, eye.radius.value), paint)
            canvas.restore()
            return
        }
        val iw = if (ol > 0f) w - 2f * ol else w
        val ih = if (ol > 0f) h - 2f * ol else h
        if (fill > 0f && iw > 1f && ih > 1f) {
            drawRoundedFill(canvas, shape, w, iw, ih, eye.radius.value, fill, cut, runtime.fillFromOf(eye), ol)
        }
        if (ol > 0f && iw > 1f && ih > 1f) {
            drawRing(canvas, shape, w, h, iw, ih, eye.radius.value)
        }
        canvas.restore()
    }

    /** Outline ring as an even-odd fill, so the silhouette stays put without clipPath. */
    private fun drawRing(
        canvas: Canvas,
        shape: String,
        w: Float,
        h: Float,
        iw: Float,
        ih: Float,
        radius: Float,
    ) {
        shapePath.rewind()
        shapePath.fillType = Path.FillType.EVEN_ODD
        addShape(shapePath, shape, w, h, radius)
        addShape(shapePath, shape, iw, ih, radius)
        paint.style = Paint.Style.FILL
        paint.strokeWidth = 0f
        canvas.drawPath(shapePath, paint)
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

    private fun drawFps(canvas: Canvas, text: String, density: Float, regular: Typeface) {
        val pad = 4f * density
        textPaint.typeface = regular
        textPaint.textAlign = Paint.Align.LEFT
        textPaint.letterSpacing = 0f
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

/** One eye's silhouette. Rebuilt only when the quantized size or shape changes. */
private class ShapeCache {
    val path: Path = Path()
    private var shape: String = ""
    private var w: Int = Int.MIN_VALUE
    private var h: Int = Int.MIN_VALUE
    private var radius: Int = Int.MIN_VALUE

    fun pathFor(shape: String, width: Float, height: Float, radiusFactor: Float): Path {
        val qw = (width * 4f).toInt()
        val qh = (height * 4f).toInt()
        val qr = (radiusFactor * 100f).toInt()
        if (shape != this.shape || qw != w || qh != h || qr != radius) {
            path.rewind()
            addShape(path, shape, width, height, radiusFactor)
            this.shape = shape
            w = qw
            h = qh
            radius = qr
        }
        return path
    }
}

private fun addShape(path: Path, shape: String, w: Float, h: Float, radius: Float) {
    val rect = SHARED_RECT
    when (shape) {
        "oval", "circle" -> {
            rect.set(-w / 2f, -h / 2f, w / 2f, h / 2f)
            path.addOval(rect, Path.Direction.CW)
        }
        "half" -> {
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
        "bowl" -> {
            val a = w / 2f
            val b = h / 2f
            rect.set(-a, -b - h, a, -b + h)
            path.moveTo(-a, -b)
            path.arcTo(rect, 180f, -180f)
            path.close()
        }
        "tri" -> {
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
        else -> {
            val cap = (min(w, h) / 2f * radius.coerceIn(0.05f, 1f)).coerceAtMost(min(w, h) / 2f)
            rect.set(-w / 2f, -h / 2f, w / 2f, h / 2f)
            path.addRoundRect(rect, cap, cap, Path.Direction.CW)
        }
    }
}

private val SHARED_RECT = RectF()
