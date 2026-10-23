package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.View

/** Full-screen critical message. A tap acks it. */
class MessageTakeover(context: Context) : View(context) {
    var title: String = ""
    var text: String = ""
    var onAck: (() -> Unit)? = null

    private val fonts = PanelType(context)
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val card = RectF()

    init {
        setBackgroundColor(0xE012151C.toInt())
        isClickable = true
        contentDescription = "Wichtige Nachricht"
        setOnClickListener { onAck?.invoke() }
    }

    override fun onDraw(canvas: Canvas) {
        val pad = 48f * resources.displayMetrics.density
        card.set(pad, height * 0.22f, width - pad, height * 0.78f)
        paint.style = Paint.Style.FILL
        paint.color = 0xFFB8322A.toInt()
        canvas.drawRoundRect(card, 24f, 24f, paint)
        paint.color = 0xFFF6EFD3.toInt()
        paint.textAlign = Paint.Align.LEFT
        paint.letterSpacing = 0f
        paint.typeface = fonts.semi
        paint.textSize = 28f * resources.displayMetrics.density
        val left = card.left + pad * 0.6f
        var y = card.top + pad
        if (title.isNotEmpty()) {
            canvas.drawText(title, left, y, paint)
            y += paint.textSize * 1.4f
        }
        paint.typeface = fonts.regular
        paint.textSize = 22f * resources.displayMetrics.density
        for (line in text.lineSequence().take(6)) {
            canvas.drawText(line, left, y, paint)
            y += paint.textSize * 1.3f
        }
        paint.typeface = fonts.bold
        paint.letterSpacing = PanelTheme.trackButton
        paint.textSize = PanelTheme.button * resources.displayMetrics.density
        canvas.drawText(FrameLabels.upper("Tippen zum Schließen"), left, card.bottom - pad * 0.4f, paint)
    }
}
