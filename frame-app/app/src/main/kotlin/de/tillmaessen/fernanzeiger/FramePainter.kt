package de.tillmaessen.fernanzeiger

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.util.TypedValue
import android.view.View
import de.tillmaessen.fernanzeiger.proto.TileKind

/** Draws the header and the tile grid. Colors come from [PanelTheme]. */
internal class FramePainter(view: View) {
    private val density = view.resources.displayMetrics.density
    private val display = loadDisplay(view)
    private val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = PanelTheme.cream
        textAlign = Paint.Align.LEFT
        typeface = display
        textSize = sp(view, PanelTheme.titleSp)
    }
    private val valuePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = PanelTheme.creamMuted
        textAlign = Paint.Align.LEFT
        typeface = Typeface.SANS_SERIF
        textSize = sp(view, PanelTheme.valueSp)
    }
    private val statusPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = PanelTheme.creamMuted
        textAlign = Paint.Align.RIGHT
        typeface = Typeface.SANS_SERIF
        textSize = sp(view, PanelTheme.statusSp)
    }
    private val headerPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = PanelTheme.cream
        textAlign = Paint.Align.LEFT
        typeface = display
        textSize = sp(view, PanelTheme.titleSp)
    }
    private val cardPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val markPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val trackPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val rect = RectF()

    fun draw(
        canvas: Canvas,
        width: Int,
        height: Int,
        status: LinkStatus,
        tiles: List<TileFace>,
    ) {
        canvas.drawColor(PanelTheme.background)
        val margin = TileGeometry.margin(density)
        val header = TileGeometry.header(density)
        canvas.drawText(FrameLabels.APP_NAME, margin, header * 0.62f, headerPaint)
        statusPaint.color = if (status == LinkStatus.Connected) PanelTheme.cream else PanelTheme.creamMuted
        canvas.drawText(status.label, width - margin, header * 0.58f, statusPaint)
        if (tiles.isEmpty()) {
            valuePaint.color = PanelTheme.creamMuted
            valuePaint.textAlign = Paint.Align.CENTER
            canvas.drawText(FrameLabels.NO_TILES, width / 2f, height / 2f, valuePaint)
            valuePaint.textAlign = Paint.Align.LEFT
            return
        }
        val boxes = TileGeometry.place(width.toFloat(), height.toFloat(), tiles.size, density)
        tiles.zip(boxes).forEach { (tile, box) ->
            drawTile(canvas, tile, box)
        }
    }

    private fun drawTile(canvas: Canvas, tile: TileFace, box: Box) {
        cardPaint.color = if (tile.on) PanelTheme.cardOn else PanelTheme.card
        val radius = PanelTheme.cardRadiusDp * density
        rect.set(box.left, box.top, box.right, box.bottom)
        canvas.drawRoundRect(rect, radius, radius, cardPaint)
        if (tile.on) {
            markPaint.color = PanelTheme.accent
            rect.set(box.left, box.top + 18f * density, box.left + 4f * density, box.bottom - 18f * density)
            canvas.drawRoundRect(rect, 2f * density, 2f * density, markPaint)
        }
        val textLeft = box.left + 20f * density
        titlePaint.color = PanelTheme.cream
        canvas.drawText(tile.label, textLeft, box.top + 44f * density, titlePaint)
        valuePaint.color = if (tile.on) PanelTheme.cream else PanelTheme.creamMuted
        val value = if (tile.kind == TileKind.Dimmer && tile.on) {
            "${TileBoard.percent(tile.brightness)}%"
        } else {
            FrameLabels.value(tile.on)
        }
        canvas.drawText(value, textLeft, box.top + 78f * density, valuePaint)
        if (tile.kind == TileKind.Dimmer) {
            drawSlider(canvas, tile, TileGeometry.slider(box, density))
        }
    }

    private fun drawSlider(canvas: Canvas, tile: TileFace, slider: Box) {
        val cy = (slider.top + slider.bottom) / 2f
        val thickness = 4f * density
        trackPaint.color = PanelTheme.track
        rect.set(slider.left, cy - thickness, slider.right, cy + thickness)
        canvas.drawRoundRect(rect, thickness, thickness, trackPaint)
        val span = (slider.right - slider.left).coerceAtLeast(1f)
        val fraction = tile.brightness / TileBoard.FULL.toFloat()
        val knob = slider.left + span * fraction
        if (tile.on) {
            trackPaint.color = PanelTheme.accent
            rect.set(slider.left, cy - thickness, knob, cy + thickness)
            canvas.drawRoundRect(rect, thickness, thickness, trackPaint)
        }
        markPaint.color = if (tile.on) PanelTheme.accent else PanelTheme.creamMuted
        canvas.drawCircle(knob, cy, 8f * density, markPaint)
    }

    private fun sp(view: View, value: Float): Float {
        return TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP,
            value,
            view.resources.displayMetrics,
        )
    }

    private fun loadDisplay(view: View): Typeface {
        return try {
            Typeface.createFromAsset(view.context.assets, "fonts/GravitasOne-Regular.ttf")
        } catch (_: RuntimeException) {
            Typeface.SERIF
        }
    }
}
