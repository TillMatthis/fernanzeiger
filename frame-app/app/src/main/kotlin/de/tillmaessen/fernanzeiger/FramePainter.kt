package de.tillmaessen.fernanzeiger

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.util.TypedValue
import android.view.View

/** Draws the placeholder panel: name, then link status, centered. */
internal class FramePainter(view: View) {
    private val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textAlign = Paint.Align.CENTER
        textSize = sp(view, 48f)
    }
    private val statusPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.rgb(176, 184, 176)
        textAlign = Paint.Align.CENTER
        textSize = sp(view, 22f)
    }

    fun draw(
        canvas: Canvas,
        width: Int,
        height: Int,
        status: LinkStatus,
        entityCount: Int,
        micLine: String,
    ) {
        canvas.drawColor(Color.BLACK)
        val cx = width / 2f
        val cy = height / 2f
        val statusY = cy + titlePaint.textSize * 0.35f
        canvas.drawText(FrameLabels.APP_NAME, cx, cy - statusPaint.textSize, titlePaint)
        canvas.drawText(status.label, cx, statusY, statusPaint)
        canvas.drawText(
            FrameLabels.entities(entityCount),
            cx,
            statusY + statusPaint.textSize * 1.4f,
            statusPaint,
        )
        if (micLine.isNotEmpty()) {
            canvas.drawText(
                micLine,
                cx,
                statusY + statusPaint.textSize * 2.8f,
                statusPaint,
            )
        }
    }

    private fun sp(view: View, value: Float): Float {
        return TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP,
            value,
            view.resources.displayMetrics,
        )
    }
}
