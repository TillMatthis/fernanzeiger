package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.view.GestureDetector
import android.view.MotionEvent
import android.view.View

/** Fullscreen canvas for the wall panel. */
class FrameView(context: Context) : View(context) {
    private val painter = FramePainter(this)
    private val gestures = GestureDetector(
        context,
        object : GestureDetector.SimpleOnGestureListener() {
            override fun onDown(event: MotionEvent): Boolean = true

            override fun onDoubleTap(event: MotionEvent): Boolean {
                onDoubleTap?.invoke()
                return true
            }
        },
    )

    var onDoubleTap: (() -> Unit)? = null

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

    /** Debug microphone line. Blank hides it. */
    var micLine: String = ""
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
        painter.draw(canvas, width, height, linkStatus, entityCount, micLine)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        gestures.onTouchEvent(event)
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
        val mic = if (micLine.isEmpty()) "" else " $micLine."
        return "${FrameLabels.APP_NAME}. ${linkStatus.label}. ${FrameLabels.entities(entityCount)}.$mic"
    }
}
