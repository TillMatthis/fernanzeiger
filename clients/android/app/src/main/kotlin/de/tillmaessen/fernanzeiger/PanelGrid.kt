package de.tillmaessen.fernanzeiger

import kotlin.math.min

/** One axis-aligned box in panel pixels. */
data class Box(
    val left: Float,
    val top: Float,
    val right: Float,
    val bottom: Float,
) {
    val width: Float get() = right - left
    val height: Float get() = bottom - top

    fun contains(x: Float, y: Float): Boolean {
        return x in left..right && y >= top && y <= bottom
    }
}

/**
 * 1280×800 layout from the design tokens.
 *
 * Cell origin is `x = 128 + col * 192`, `y = 24 + row * 192`.
 * A span is `n * 176 + (n - 1) * 16`. Density on the target panel is 1,
 * so these values are pixels. [PanelSpace] letterboxes any other view size.
 */
object PanelGrid {
    const val SCREEN_W = 1280
    const val SCREEN_H = 800
    const val COLS = 6
    const val ROWS = 4
    const val RAIL_W = 112
    const val MARGIN_L = 16
    const val MARGIN_R = 16
    const val MARGIN_TB = 24
    const val CELL = 176
    const val GUTTER = 16
    const val PITCH = 192
    const val CONTENT_X = 128
    const val CONTENT_Y = 24
    const val TILE_PAD = 16
    const val OVERLAY_PAD = 32
    const val RADIUS = 16f
    const val RADIUS_SM = 8f

    const val RAIL_ITEM = 80
    const val RAIL_GAP = 8
    const val RAIL_PAD_Y = 24
    const val ICON = 28

    fun x(col: Int): Int = CONTENT_X + col * PITCH

    fun y(row: Int): Int = CONTENT_Y + row * PITCH

    fun span(n: Int): Int = n * CELL + (n - 1).coerceAtLeast(0) * GUTTER

    fun rect(col: Int, row: Int, w: Int, h: Int): Box {
        val left = x(col).toFloat()
        val top = y(row).toFloat()
        return Box(left, top, left + span(w), top + span(h))
    }

    /** 112+16+6×176+5×16+16 = 1280 and 24+4×176+3×16+24 = 800. */
    fun screenChecks(): Boolean {
        val width = RAIL_W + MARGIN_L + COLS * CELL + (COLS - 1) * GUTTER + MARGIN_R
        val height = MARGIN_TB + ROWS * CELL + (ROWS - 1) * GUTTER + MARGIN_TB
        return width == SCREEN_W && height == SCREEN_H &&
            CONTENT_X == RAIL_W + MARGIN_L &&
            CONTENT_Y == MARGIN_TB &&
            PITCH == CELL + GUTTER
    }
}

/** Maps view pixels onto the 1280×800 panel. */
data class PanelSpace(
    val scale: Float,
    val dx: Float,
    val dy: Float,
) {
    fun toPanel(x: Float, y: Float): Pair<Float, Float> {
        return (x - dx) / scale to (y - dy) / scale
    }

    companion object {
        fun of(width: Int, height: Int): PanelSpace {
            if (width <= 0 || height <= 0) {
                return PanelSpace(1f, 0f, 0f)
            }
            val scale = min(width / PanelGrid.SCREEN_W.toFloat(), height / PanelGrid.SCREEN_H.toFloat())
            val dx = (width - PanelGrid.SCREEN_W * scale) / 2f
            val dy = (height - PanelGrid.SCREEN_H * scale) / 2f
            return PanelSpace(scale, dx, dy)
        }
    }
}
