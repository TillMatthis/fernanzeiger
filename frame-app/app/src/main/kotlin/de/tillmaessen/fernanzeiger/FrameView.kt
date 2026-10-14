package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.view.View

/** Fullscreen canvas for the wall panel. */
class FrameView(context: Context) : View(context) {
    private val painter = FramePainter(this)

    var linkStatus: LinkStatus = LinkStatus.NotConnected
        set(value) {
            field = value
            contentDescription = spokenLabel(value)
            invalidate()
        }

    init {
        setBackgroundColor(Color.BLACK)
        contentDescription = spokenLabel(linkStatus)
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        painter.draw(canvas, width, height, linkStatus)
    }

    private fun spokenLabel(status: LinkStatus): String {
        return "${FrameLabels.APP_NAME}. ${status.label}"
    }
}
