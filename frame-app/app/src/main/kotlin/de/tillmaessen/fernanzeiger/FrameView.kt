package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.view.MotionEvent
import android.view.View

/** Fullscreen canvas for the wall panel. */
class FrameView(context: Context) : View(context) {
    private val painter = FramePainter(this)

    var linkStatus: LinkStatus = LinkStatus.Disconnected
        set(value) {
            field = value
            refreshDescription()
        }

    var entityCount: Int = 0
        set(value) {
            field = value
            refreshDescription()
        }

    init {
        setBackgroundColor(Color.BLACK)
        contentDescription = spokenLabel()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        painter.draw(canvas, width, height, linkStatus, entityCount)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (event.action == MotionEvent.ACTION_UP) {
            performClick()
        }
        return super.onTouchEvent(event)
    }

    override fun performClick(): Boolean {
        return super.performClick()
    }

    private fun refreshDescription() {
        contentDescription = spokenLabel()
        invalidate()
    }

    private fun spokenLabel(): String {
        return "${FrameLabels.APP_NAME}. ${linkStatus.label}. ${FrameLabels.entities(entityCount)}."
    }
}
