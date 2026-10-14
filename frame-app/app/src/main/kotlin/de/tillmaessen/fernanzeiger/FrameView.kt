package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Canvas
import android.view.MotionEvent
import android.view.View
import de.tillmaessen.fernanzeiger.proto.TileKind

/** Fullscreen canvas for the wall panel. */
class FrameView(context: Context) : View(context) {
    private val painter = FramePainter(this)

    var onToggle: ((String) -> Unit)? = null
    var onDragStart: ((String) -> Unit)? = null
    var onDragCancel: ((String) -> Unit)? = null

    /** entity id, brightness 0–255, and whether the finger has lifted. */
    var onBrightness: ((String, Int, Boolean) -> Unit)? = null

    var linkStatus: LinkStatus = LinkStatus.Disconnected
        set(value) {
            field = value
            refreshDescription()
        }

    var tiles: List<TileFace> = emptyList()
        set(value) {
            field = value
            refreshDescription()
        }

    private var dragId: String? = null
    private var tapId: String? = null
    private var skipClick = false

    init {
        setBackgroundColor(PanelTheme.background)
        isLongClickable = true
        contentDescription = spokenLabel()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        painter.draw(canvas, width, height, linkStatus, tiles)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        track(event)
        if (event.actionMasked == MotionEvent.ACTION_UP) {
            performClick()
        }
        super.onTouchEvent(event)
        return true
    }

    override fun performClick(): Boolean {
        return super.performClick()
    }

    override fun performLongClick(): Boolean {
        skipClick = true
        val dragged = dragId
        dragId = null
        tapId = null
        if (dragged != null) {
            onDragCancel?.invoke(dragged)
        }
        return super.performLongClick()
    }

    private fun track(event: MotionEvent) {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> onDown(event.x, event.y)
            MotionEvent.ACTION_MOVE -> onMove(event.x)
            MotionEvent.ACTION_UP -> onUp(event.x, event.y, cancel = false)
            MotionEvent.ACTION_CANCEL -> onUp(event.x, event.y, cancel = true)
        }
    }

    private fun onDown(x: Float, y: Float) {
        dragId = null
        tapId = null
        val hit = hit(x, y) ?: return
        val tile = tiles[hit.index]
        val slider = if (tile.kind == TileKind.Dimmer) {
            TileGeometry.slider(hit.box, density())
        } else {
            null
        }
        if (slider != null && slider.contains(x, y)) {
            dragId = tile.entityId
            onDragStart?.invoke(tile.entityId)
            onBrightness?.invoke(tile.entityId, TileGeometry.brightnessAt(slider, x), false)
            cancelLongPress()
        } else {
            tapId = tile.entityId
        }
    }

    private fun onMove(x: Float) {
        val id = dragId ?: return
        cancelLongPress()
        val slider = sliderFor(id) ?: return
        onBrightness?.invoke(id, TileGeometry.brightnessAt(slider, x), false)
    }

    private fun onUp(x: Float, y: Float, cancel: Boolean) {
        val dragged = dragId
        if (dragged != null) {
            val slider = sliderFor(dragged)
            val value = if (slider != null) TileGeometry.brightnessAt(slider, x) else 0
            onBrightness?.invoke(dragged, value, true)
        } else if (!cancel && !skipClick && tapId != null) {
            val hit = hit(x, y)
            val tile = hit?.let { tiles.getOrNull(it.index) }
            if (tile?.entityId == tapId) {
                onToggle?.invoke(tapId!!)
            }
        }
        dragId = null
        tapId = null
        skipClick = false
    }

    private fun sliderFor(entityId: String): Box? {
        val index = tiles.indexOfFirst { it.entityId == entityId }
        if (index < 0) {
            return null
        }
        val box = TileGeometry.place(width.toFloat(), height.toFloat(), tiles.size, density())
            .getOrNull(index) ?: return null
        return TileGeometry.slider(box, density())
    }

    private fun hit(x: Float, y: Float): Hit? {
        val boxes = TileGeometry.place(width.toFloat(), height.toFloat(), tiles.size, density())
        boxes.forEachIndexed { index, box ->
            if (box.contains(x, y)) {
                return Hit(index, box)
            }
        }
        return null
    }

    private fun density(): Float = resources.displayMetrics.density

    private fun refreshDescription() {
        contentDescription = spokenLabel()
        invalidate()
    }

    private fun spokenLabel(): String {
        if (tiles.isEmpty()) {
            return "${FrameLabels.APP_NAME}. ${linkStatus.label}. ${FrameLabels.NO_TILES}."
        }
        val parts = tiles.joinToString(". ") { tile ->
            val level = if (tile.kind == TileKind.Dimmer) {
                "${TileBoard.percent(tile.brightness)}%"
            } else {
                FrameLabels.value(tile.on)
            }
            "${tile.label} $level"
        }
        return "${FrameLabels.APP_NAME}. ${linkStatus.label}. $parts."
    }

    private data class Hit(val index: Int, val box: Box)
}
