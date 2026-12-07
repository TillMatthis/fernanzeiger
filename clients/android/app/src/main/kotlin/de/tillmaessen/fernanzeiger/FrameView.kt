package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import de.tillmaessen.fernanzeiger.template.widgetKey

data class PanelFeed(
    val weather: List<de.tillmaessen.fernanzeiger.proto.ForecastReport> = emptyList(),
    val events: List<de.tillmaessen.fernanzeiger.proto.CalendarEvent> = emptyList(),
    val climates: Map<String, ClimateFace> = emptyMap(),
    val covers: Map<String, CoverFace> = emptyMap(),
    val sensors: Map<String, SensorFace> = emptyMap(),
    /** Scene names the hub reported, and the scenes that lit up after a tap. */
    val sceneNames: Map<String, String> = emptyMap(),
    val flashing: Set<String> = emptySet(),
    val weekFilters: Map<String, String> = emptyMap(),
    val calendars: List<de.tillmaessen.fernanzeiger.template.CalendarSource> = emptyList(),
)

data class PanelPicture(
    val template: FrameTemplate? = null,
    val pageId: String = "home",
    val overview: Boolean = false,
    /** The panel sleeps: black; the assistant (separate view) keeps its home-page tile. */
    val nightFace: Boolean = false,
    val overlayKey: String? = null,
    val detailsKey: String? = null,
    val faces: Map<String, ControlFace> = emptyMap(),
    val feed: PanelFeed = PanelFeed(),
)

/** Fullscreen canvas. Touches are in view pixels and mapped onto the 1280×800 panel. */
class FrameView(context: Context) : View(context) {
    private val painter = FramePainter(this)
    private val fadePaint = Paint()
    private val fadeRect = RectF()

    var onToggle: ((WidgetSpec) -> Unit)? = null
    var onPreset: ((WidgetSpec, Int) -> Unit)? = null
    var onColor: ((String, List<Int>) -> Unit)? = null
    var onScene: ((String) -> Unit)? = null
    var onCover: ((CoverOp, List<String>) -> Unit)? = null
    var onOpenOverlay: ((String) -> Unit)? = null
    var onCloseOverlay: (() -> Unit)? = null
    var onOpenDetails: ((String) -> Unit)? = null
    var onCloseDetails: (() -> Unit)? = null
    var onPage: ((String) -> Unit)? = null
    var onOverview: (() -> Unit)? = null
    var onDragStart: ((String) -> Unit)? = null
    var onDragCancel: ((String) -> Unit)? = null
    var onBrightness: ((String, Int, Boolean) -> Unit)? = null
    var onConfigureHub: (() -> Unit)? = null
    var onUserTouch: (() -> Unit)? = null
    var onOpenHeat: ((String) -> Unit)? = null
    var onHeatTarget: ((String, Int, Boolean) -> Unit)? = null
    var onHeatMode: ((String, String) -> Unit)? = null
    var onWeekFilter: ((String, String) -> Unit)? = null
    var onHeatDragStart: ((String) -> Unit)? = null
    var onHeatDragCancel: ((String) -> Unit)? = null
    var onOpenAssistant: (() -> Unit)? = null

    var linkStatus: LinkStatus = LinkStatus.Disconnected
        set(value) {
            field = value
            refreshDescription()
        }

    var picture: PanelPicture = PanelPicture()
        set(value) {
            val previous = field
            field = value
            if (previous.nightFace != value.nightFace) {
                fadeFrom = null
            } else if (previous.pageId != value.pageId || previous.overview != value.overview) {
                fadeFrom = previous
                fadeStart = SystemClock.uptimeMillis()
            }
            latchOverlay(previous.overlayKey, value.overlayKey)
            latchDetails(previous.detailsKey, value.detailsKey)
            refreshDescription()
            kick()
        }

    private var fadeFrom: PanelPicture? = null
    private var fadeStart = 0L
    private var overlayDrawn: String? = null
    private var overlayFrom = 0f
    private var overlayTo = 0f
    private var overlayStart = 0L
    private var detailsDrawn: String? = null
    private var detailsFrom = 0f
    private var detailsTo = 0f
    private var detailsStart = 0L

    private var pressKey: String? = null
    private var pressFrom = 1f
    private var pressTo = 1f
    private var pressStart = 0L

    private var downX = 0f
    private var downY = 0f
    private var tapKey: String? = null
    private var tapAction: TileAction = TileAction.None
    private var sliderEntity: String? = null
    private var heatDrag = false
    private var railBackground = false
    private var skipClick = false

    private val ticker: Runnable = Runnable {
        invalidate()
        if (animating(SystemClock.uptimeMillis())) {
            postOnAnimation(ticker)
        }
    }
    private val clock: Runnable = Runnable {
        invalidate()
        postDelayed(clock, 1000L)
    }

    init {
        setBackgroundColor(PanelTheme.bg)
        isLongClickable = true
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        removeCallbacks(clock)
        postDelayed(clock, 1000L)
    }

    override fun onDetachedFromWindow() {
        removeCallbacks(clock)
        removeCallbacks(ticker)
        super.onDetachedFromWindow()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val now = SystemClock.uptimeMillis()
        if (picture.nightFace) {
            fadeFrom = null
            canvas.drawColor(PanelTheme.nightBg)
            return
        }
        val space = PanelSpace.of(width, height)
        canvas.drawColor(PanelTheme.bg)
        canvas.save()
        canvas.translate(space.dx, space.dy)
        canvas.scale(space.scale, space.scale)
        val template = picture.template
        painter.drawRail(canvas, template, picture.pageId, picture.overview, linkStatus)
        val fade = fadeAmount(now)
        if (fade < 1f && fadeFrom != null) {
            drawBody(canvas, fadeFrom!!, 1f - fade, now)
        }
        drawBody(canvas, picture, if (fadeFrom != null) fade else 1f, now)
        if (fade >= 1f) {
            fadeFrom = null
        }
        val overlayKey = overlayDrawn
        if (overlayKey != null && template != null) {
            val reveal = motion(now, overlayStart, overlayFrom, overlayTo, overlayDuration())
            if (overlayKey.startsWith("heat/")) {
                val id = overlayKey.removePrefix("heat/")
                painter.drawHeat(canvas, id, picture.feed.climates[id], reveal)
            } else {
                painter.drawOverlay(canvas, template, overlayKey, picture.faces, reveal)
            }
        }
        val detailsKey = detailsDrawn
        if (detailsKey != null && template != null) {
            painter.drawDetails(
                canvas,
                template,
                detailsKey,
                picture.faces,
                picture.feed.climates,
                picture.feed.sensors,
                motion(now, detailsStart, detailsFrom, detailsTo, Motion.OVERLAY_IN_MS),
            )
        }
        canvas.restore()
        if (animating(now)) {
            kick()
        }
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> onDown(event.x, event.y)
            MotionEvent.ACTION_MOVE -> onMove(event.x, event.y)
            MotionEvent.ACTION_UP -> {
                onUp(event.x, event.y, cancel = false)
                performClick()
            }
            MotionEvent.ACTION_CANCEL -> onUp(event.x, event.y, cancel = true)
        }
        super.onTouchEvent(event)
        return true
    }

    override fun performClick(): Boolean = super.performClick()

    override fun performLongClick(): Boolean {
        skipClick = true
        val dragged = sliderEntity
        sliderEntity = null
        if (dragged != null) {
            if (heatDrag) {
                onHeatDragCancel?.invoke(dragged)
            } else {
                onDragCancel?.invoke(dragged)
            }
            heatDrag = false
        }
        val key = tapKey
        tapKey = null
        releasePress()
        if (key == PanelHit.ASSISTANT_DEBUG) {
            onOpenAssistant?.invoke()
            return true
        }
        if (key != null && picture.overlayKey == null && picture.detailsKey == null && !picture.overview) {
            val widget = picture.template?.widget(key)?.second
            if (widget != null && PanelHit.opensAssistant(widget.kind)) {
                onOpenAssistant?.invoke()
                return true
            }
            if (widget != null && widget.kind == "room") {
                onOpenOverlay?.invoke(key)
                return true
            }
            if (widget != null && PanelHit.opensDetails(widget.kind)) {
                onOpenDetails?.invoke(key)
                return true
            }
        }
        if (railBackground) {
            onConfigureHub?.invoke()
            return true
        }
        return super.performLongClick()
    }

    private fun drawBody(canvas: Canvas, shot: PanelPicture, alpha: Float, now: Long) {
        val template = shot.template
        if (template == null) {
            if (alpha > 0.9f) {
                painter.drawEmpty(canvas)
            }
            return
        }
        val layer = if (alpha < 0.99f) {
            fadePaint.alpha = (alpha * 255f).toInt().coerceIn(0, 255)
            fadeRect.set(PanelGrid.CONTENT_X.toFloat(), 0f, PanelGrid.SCREEN_W.toFloat(), PanelGrid.SCREEN_H.toFloat())
            canvas.saveLayer(fadeRect, fadePaint)
        } else {
            -1
        }
        val wall = System.currentTimeMillis()
        if (shot.overview) {
            painter.drawOverview(canvas, template, shot.faces, pressKey, pressAlpha(now), wall, shot.feed)
        } else {
            val page = template.page(shot.pageId)
            if (page == null) {
                painter.drawEmpty(canvas)
            } else {
                painter.drawPage(canvas, page, shot.faces, pressKey, pressAlpha(now), wall, shot.feed)
            }
        }
        if (layer >= 0) {
            canvas.restoreToCount(layer)
        }
    }

    private fun onDown(x: Float, y: Float) {
        onUserTouch?.invoke()
        val (px, py) = panel(x, y)
        downX = px
        downY = py
        tapKey = null
        tapAction = TileAction.None
        sliderEntity = null
        railBackground = false
        skipClick = false
        if (overlayDrawn == null && detailsDrawn == null && PanelHit.assistantDebugStrip(px, py)) {
            tapKey = PanelHit.ASSISTANT_DEBUG
            return
        }
        val template = picture.template ?: return
        if (overlayDrawn != null && overlayTo > 0f) {
            onOverlayDown(template, px, py)
            return
        }
        if (detailsDrawn != null && detailsTo > 0f) {
            onDetailsDown(px, py)
            return
        }
        val railHit = PanelHit.rail(template).firstOrNull { it.box.contains(px, py) }
        if (railHit != null) {
            tapKey = if (railHit.overview) "__rail_overview" else "rail/${railHit.page}"
            pressToward(tapKey, 0.7f)
            return
        }
        if (px < PanelGrid.RAIL_W) {
            railBackground = true
            return
        }
        if (picture.overview) {
            val card = PanelHit.overviewCards(template.pages).firstOrNull { it.outer.contains(px, py) }
            if (card != null) {
                tapKey = "overview/${card.page.id}"
                pressToward(tapKey, 0.7f)
            }
            return
        }
        val page = template.page(picture.pageId) ?: return
        for (widget in page.widgets.asReversed()) {
            val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
            if (!box.contains(px, py)) {
                continue
            }
            if (PanelHit.opensAssistant(widget.kind)) {
                tapKey = widgetKey(page.id, widget.id)
                return
            }
            if (widget.kind == "climate") {
                val action = PanelHit.climateAction(widget, px, py)
                if (action !is TileAction.None) {
                    tapKey = widgetKey(page.id, widget.id)
                    tapAction = action
                    pressToward(tapKey, 0.7f)
                }
                return
            }
            if (widget.kind == "scene" || widget.kind == "scene_bar") {
                val action = PanelHit.sceneAction(widget, px, py)
                if (action !is TileAction.None) {
                    tapKey = widgetKey(page.id, widget.id)
                    tapAction = action
                    pressToward(tapKey, 0.7f)
                }
                return
            }
            if (widget.kind == "cover" || widget.kind == "cover_group") {
                val action = PanelHit.coverAction(widget, picture.feed.covers, px, py)
                if (action !is TileAction.None) {
                    tapKey = widgetKey(page.id, widget.id)
                    tapAction = action
                    pressToward(tapKey, 0.7f)
                }
                return
            }
            val climateId = widget.optionText("climate")
            if (widget.kind == "weather" && climateId != null && PanelHit.climateBand(box).contains(px, py)) {
                tapKey = "heat-open/$climateId"
                return
            }
            if (widget.kind == "calendar" && (widget.optionText("mode") == "week" || widget.w >= 6)) {
                val chips = listOf(CalChip(CalendarPlan.ALL, "Alle", "", page.title)) +
                    CalendarPlan.chips(page, picture.feed.calendars)
                val hit = PanelHit.weekPills(box, chips.size).indexOfFirst { it.contains(px, py) }
                if (hit >= 0) {
                    tapKey = "filter/${page.id}/${chips[hit].id}"
                    return
                }
            }
            val key = widgetKey(page.id, widget.id)
            val face = picture.faces[key]
            val action = PanelHit.tileAction(widget, face?.dimmer == true, face?.unavailable == true, px, py)
            if (action !is TileAction.None) {
                tapKey = key
                tapAction = action
                pressToward(key, 0.7f)
                return
            }
            // A tile with no tap, a sensor, still takes the long press that opens its details.
            if (widget.kind == "sensor" || widget.kind == "binary_sensor") {
                tapKey = key
                return
            }
        }
    }

    private fun onOverlayDown(template: FrameTemplate, x: Float, y: Float) {
        val key = overlayDrawn ?: return
        if (key.startsWith("heat/")) {
            onHeatDown(key.removePrefix("heat/"), x, y)
            return
        }
        val widget = template.widget(key)?.second ?: return
        val close = PanelHit.closeBox(PanelHit.overlayPanel)
        if (close.contains(x, y)) {
            tapKey = "overlay-close"
            return
        }
        if (!PanelHit.overlayPanel.contains(x, y)) {
            tapKey = "overlay-dismiss"
            return
        }
        if (widget.kind == "room") {
            onRoomOverlayDown(widget, x, y)
            return
        }
        val slider = PanelHit.overlaySlider()
        if (slider.contains(x, y)) {
            val entity = widget.entity.single() ?: return
            sliderEntity = entity
            cancelLongPress()
            onDragStart?.invoke(entity)
            onBrightness?.invoke(entity, PanelHit.brightnessAt(slider, y), false)
            return
        }
        val presets = PanelHit.overlayPresets(widget)
        val hit = PanelHit.overlayPresetBoxes(presets.size).indexOfFirst { it.contains(x, y) }
        if (hit >= 0) {
            tapKey = "overlay-preset"
            tapAction = TileAction.Preset(presets[hit])
        }
    }

    private fun onRoomOverlayDown(widget: WidgetSpec, x: Float, y: Float) {
        val hasColor = widget.optionBool("color")
        val covers = PanelHit.roomCoverIds(widget).filter { !it.startsWith("TODO") }
        val hasCover = covers.isNotEmpty()
        val dimmer = picture.faces[overlayDrawn]?.dimmer == true || widget.wantsDimmer()
        if (dimmer) {
            val slider = PanelHit.overlaySlider()
            if (slider.contains(x, y)) {
                val entity = widget.entity.single() ?: return
                sliderEntity = entity
                cancelLongPress()
                onDragStart?.invoke(entity)
                onBrightness?.invoke(entity, PanelHit.brightnessAt(slider, y), false)
                return
            }
            val presets = PanelHit.overlayPresets(widget)
            val hit = PanelHit.roomBrightnessPresetBoxes(presets.size, hasColor, hasCover)
                .indexOfFirst { it.contains(x, y) }
            if (hit >= 0) {
                tapKey = "overlay-preset"
                tapAction = TileAction.Preset(presets[hit])
                return
            }
        }
        if (hasColor) {
            val hit = PanelHit.roomColorBoxes(hasCover).indexOfFirst { it.contains(x, y) }
            if (hit >= 0) {
                tapKey = "overlay-color"
                tapAction = TileAction.Color(PanelHit.roomColors[hit].second)
                return
            }
        }
        if (hasCover) {
            val ops = listOf(CoverOp.Open, CoverOp.Stop, CoverOp.Close)
            val hit = PanelHit.roomCoverBoxes().indexOfFirst { it.contains(x, y) }
            if (hit >= 0) {
                tapKey = "overlay-cover"
                tapAction = TileAction.Cover(ops[hit], covers)
            }
        }
    }

    private fun onHeatDown(entityId: String, x: Float, y: Float) {
        val close = PanelHit.closeBox(PanelHit.overlayPanel)
        if (close.contains(x, y)) {
            tapKey = "overlay-close"
            return
        }
        if (!PanelHit.overlayPanel.contains(x, y)) {
            tapKey = "overlay-dismiss"
            return
        }
        val slider = PanelHit.heatSlider()
        if (slider.contains(x, y)) {
            sliderEntity = entityId
            heatDrag = true
            cancelLongPress()
            onHeatDragStart?.invoke(entityId)
            onHeatTarget?.invoke(entityId, heatAt(slider, y), false)
            return
        }
        val preset = PanelHit.heatPresets().indexOfFirst { it.contains(x, y) }
        if (preset >= 0) {
            tapKey = "heat-preset"
            tapAction = TileAction.Preset(ClimateText.presets[preset].second)
            sliderEntity = entityId
            return
        }
        val mode = PanelHit.heatModes().indexOfFirst { it.contains(x, y) }
        if (mode >= 0) {
            tapKey = "heat-mode/$entityId/${ClimateText.modes[mode].second}"
        }
    }

    private fun onDetailsDown(x: Float, y: Float) {
        val close = PanelHit.closeBox(PanelHit.detailsPanel)
        tapKey = when {
            close.contains(x, y) -> "details-close"
            !PanelHit.detailsPanel.contains(x, y) -> "details-dismiss"
            else -> null
        }
    }

    private fun onMove(x: Float, y: Float) {
        val (px, py) = panel(x, y)
        val entity = sliderEntity
        if (entity != null && heatDrag) {
            cancelLongPress()
            onHeatTarget?.invoke(entity, heatAt(PanelHit.heatSlider(), py), false)
            return
        }
        if (entity != null) {
            cancelLongPress()
            onBrightness?.invoke(entity, PanelHit.brightnessAt(PanelHit.overlaySlider(), py), false)
            return
        }
        if (tapKey != null && (kotlin.math.abs(px - downX) > 24f || kotlin.math.abs(py - downY) > 24f)) {
            tapKey = null
            tapAction = TileAction.None
            releasePress()
        }
    }

    private fun onUp(x: Float, y: Float, cancel: Boolean) {
        val (px, py) = panel(x, y)
        val dragged = sliderEntity
        if (dragged != null && heatDrag) {
            onHeatTarget?.invoke(dragged, heatAt(PanelHit.heatSlider(), py), true)
            sliderEntity = null
            heatDrag = false
        } else if (dragged != null) {
            onBrightness?.invoke(dragged, PanelHit.brightnessAt(PanelHit.overlaySlider(), py), true)
            sliderEntity = null
        } else if (!cancel && !skipClick) {
            dispatchTap(px, py)
        }
        tapKey = null
        tapAction = TileAction.None
        railBackground = false
        skipClick = false
        releasePress()
    }

    private fun dispatchTap(x: Float, y: Float) {
        val template = picture.template ?: return
        when (tapKey) {
            "overlay-close", "overlay-dismiss" -> {
                onCloseOverlay?.invoke()
                return
            }
            "details-close", "details-dismiss" -> {
                onCloseDetails?.invoke()
                return
            }
            "overlay-preset" -> {
                val preset = tapAction as? TileAction.Preset ?: return
                val widget = overlayDrawn?.let { template.widget(it)?.second } ?: return
                onPreset?.invoke(widget, preset.percent)
                return
            }
            "overlay-color" -> {
                val color = tapAction as? TileAction.Color ?: return
                val widget = overlayDrawn?.let { template.widget(it)?.second } ?: return
                val id = widget.entity.single() ?: return
                onColor?.invoke(id, color.rgb)
                return
            }
            "overlay-cover" -> {
                val cover = tapAction as? TileAction.Cover ?: return
                onCover?.invoke(cover.op, cover.entityIds)
                return
            }
            "heat-preset" -> {
                val preset = tapAction as? TileAction.Preset ?: return
                val id = overlayDrawn?.removePrefix("heat/") ?: return
                onHeatTarget?.invoke(id, preset.percent, true)
                return
            }
            "__rail_overview" -> {
                onOverview?.invoke()
                return
            }
        }
        val key = tapKey ?: return
        if (key.startsWith("heat-open/")) {
            onOpenHeat?.invoke(key.removePrefix("heat-open/"))
            return
        }
        if (key.startsWith("heat-mode/")) {
            val parts = key.split("/")
            if (parts.size == 3) {
                onHeatMode?.invoke(parts[1], parts[2])
            }
            return
        }
        if (key.startsWith("filter/")) {
            val parts = key.split("/")
            if (parts.size == 3) {
                onWeekFilter?.invoke(parts[1], parts[2])
            }
            return
        }
        if (key.startsWith("rail/")) {
            onPage?.invoke(key.removePrefix("rail/"))
            return
        }
        if (key.startsWith("overview/")) {
            onPage?.invoke(key.removePrefix("overview/"))
            return
        }
        val widget = template.widget(key)?.second ?: return
        if (!stillOnWidget(widget, x, y)) {
            return
        }
        when (val action = tapAction) {
            TileAction.Toggle -> onToggle?.invoke(widget)
            TileAction.Adjust -> onOpenOverlay?.invoke(key)
            TileAction.OpenHeat -> widget.entity.single()?.let { onOpenHeat?.invoke(it) }
            is TileAction.Preset -> onPreset?.invoke(widget, action.percent)
            is TileAction.Color -> widget.entity.single()?.let { onColor?.invoke(it, action.rgb) }
            is TileAction.Scene -> onScene?.invoke(action.entityId)
            is TileAction.Cover -> onCover?.invoke(action.op, action.entityIds)
            TileAction.None -> Unit
        }
    }

    private fun stillOnWidget(widget: WidgetSpec, x: Float, y: Float): Boolean {
        return PanelGrid.rect(widget.col, widget.row, widget.w, widget.h).contains(x, y)
    }

    private fun latchOverlay(previous: String?, next: String?) {
        if (previous == next) {
            return
        }
        val now = SystemClock.uptimeMillis()
        val current = motion(now, overlayStart, overlayFrom, overlayTo, overlayDuration())
        overlayFrom = if (overlayDrawn == null) 0f else current
        overlayStart = now
        if (next != null) {
            overlayDrawn = next
            overlayTo = 1f
        } else {
            overlayTo = 0f
        }
    }

    private fun latchDetails(previous: String?, next: String?) {
        if (previous == next) {
            return
        }
        val now = SystemClock.uptimeMillis()
        val current = motion(now, detailsStart, detailsFrom, detailsTo, Motion.OVERLAY_IN_MS)
        detailsFrom = if (detailsDrawn == null) 0f else current
        detailsStart = now
        if (next != null) {
            detailsDrawn = next
            detailsTo = 1f
        } else {
            detailsTo = 0f
        }
    }

    private fun overlayDuration(): Long {
        return if (overlayTo >= overlayFrom) Motion.OVERLAY_IN_MS else Motion.OVERLAY_OUT_MS
    }

    private fun fadeAmount(now: Long): Float {
        if (fadeFrom == null) {
            return 1f
        }
        return Motion.progress(now, fadeStart, Motion.FADE_MS)
    }

    private fun pressToward(key: String?, target: Float) {
        val now = SystemClock.uptimeMillis()
        pressFrom = pressAlpha(now)
        pressTo = target
        pressStart = now
        pressKey = key
        kick()
    }

    private fun releasePress() {
        val now = SystemClock.uptimeMillis()
        pressFrom = pressAlpha(now)
        pressTo = 1f
        pressStart = now
        kick()
    }

    private fun pressAlpha(now: Long): Float {
        val t = Motion.progress(now, pressStart, Motion.PRESS_MS)
        val value = pressFrom + (pressTo - pressFrom) * t
        if (t >= 1f && pressTo == 1f) {
            pressKey = null
        }
        return value
    }

    private fun animating(now: Long): Boolean {
        if (fadeFrom != null && fadeAmount(now) < 1f) {
            return true
        }
        if (overlayDrawn != null && kotlin.math.abs(motion(now, overlayStart, overlayFrom, overlayTo, overlayDuration()) - overlayTo) > 0.01f) {
            return true
        }
        if (overlayDrawn != null && overlayTo == 0f && motion(now, overlayStart, overlayFrom, overlayTo, overlayDuration()) <= 0.01f) {
            overlayDrawn = null
        }
        if (detailsDrawn != null && kotlin.math.abs(motion(now, detailsStart, detailsFrom, detailsTo, Motion.OVERLAY_IN_MS) - detailsTo) > 0.01f) {
            return true
        }
        if (detailsDrawn != null && detailsTo == 0f && motion(now, detailsStart, detailsFrom, detailsTo, Motion.OVERLAY_IN_MS) <= 0.01f) {
            detailsDrawn = null
        }
        if (pressKey != null && Motion.progress(now, pressStart, Motion.PRESS_MS) < 1f) {
            return true
        }
        return false
    }

    private fun motion(now: Long, start: Long, from: Float, to: Float, duration: Long): Float {
        val t = Motion.progress(now, start, duration)
        return from + (to - from) * t
    }

    private fun heatAt(slider: Box, y: Float): Int {
        val span = (slider.bottom - slider.top).coerceAtLeast(1f)
        val fraction = ((slider.bottom - y) / span).coerceIn(0f, 1f)
        return ClimateText.fromFraction(fraction)
    }

    private fun panel(x: Float, y: Float): Pair<Float, Float> {
        return PanelSpace.of(width, height).toPanel(x, y)
    }

    private fun kick() {
        removeCallbacks(ticker)
        postOnAnimation(ticker)
    }

    private fun refreshDescription() {
        contentDescription = spoken()
        invalidate()
    }

    private fun spoken(): String {
        val template = picture.template
        if (template == null) {
            return "${FrameLabels.APP_NAME}. ${linkStatus.label}. ${FrameLabels.EMPTY}."
        }
        if (picture.overview) {
            return "${FrameLabels.APP_NAME}. ${linkStatus.label}. ${FrameLabels.OVERVIEW}."
        }
        val page = template.page(picture.pageId)
        val parts = page?.widgets?.mapNotNull { widget ->
            val face = picture.faces[widgetKey(page.id, widget.id)]
            val value = when {
                face == null -> null
                face.unavailable -> FrameLabels.UNAVAILABLE
                face.dimmer && face.on -> "${TileBoard.percent(face.brightness)}%"
                face.on -> FrameLabels.ON
                else -> FrameLabels.OFF
            }
            val label = widget.optionText("label") ?: widget.optionText("text") ?: return@mapNotNull null
            if (value == null) label else "$label $value"
        }?.joinToString(". ").orEmpty()
        return "${FrameLabels.APP_NAME}. ${linkStatus.label}. ${page?.title ?: ""}. $parts."
    }
}

private fun de.tillmaessen.fernanzeiger.template.EntityRef.single(): String? {
    return (this as? de.tillmaessen.fernanzeiger.template.EntityRef.One)?.id
}
