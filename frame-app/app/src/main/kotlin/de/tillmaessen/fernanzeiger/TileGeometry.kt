package de.tillmaessen.fernanzeiger

/** One axis-aligned box in pixels. */
data class Box(
    val left: Float,
    val top: Float,
    val right: Float,
    val bottom: Float,
) {
    fun contains(x: Float, y: Float): Boolean {
        return x in left..right && y >= top && y <= bottom
    }
}

/** Places tiles for a landscape 1280×800 panel. Extra tiles past the grid are omitted by the caller. */
object TileGeometry {
    fun margin(density: Float): Float = PanelTheme.marginDp * density

    fun header(density: Float): Float = PanelTheme.headerDp * density

    fun place(width: Float, height: Float, count: Int, density: Float): List<Box> {
        if (count <= 0 || width <= 0f || height <= 0f) {
            return emptyList()
        }
        val margin = margin(density)
        val gap = PanelTheme.gapDp * density
        val cols = if (count < PanelTheme.columns) count else PanelTheme.columns
        val rows = (count + cols - 1) / cols
        val tileW = (width - margin * 2f - gap * (cols - 1)) / cols
        val availableH = height - header(density) - margin - gap * (rows - 1)
        val tileH = minOf(availableH / rows, tileW * 0.9f)
        if (tileW <= 1f || tileH <= 1f) {
            return emptyList()
        }
        return List(count) { index ->
            val col = index % cols
            val row = index / cols
            val left = margin + col * (tileW + gap)
            val top = header(density) + row * (tileH + gap)
            Box(left, top, left + tileW, top + tileH)
        }
    }

    /** The hit target and track for a dimmer slider, inside [tile]. */
    fun slider(tile: Box, density: Float): Box {
        val inset = 16f * density
        return Box(
            left = tile.left + inset,
            top = tile.bottom - 48f * density,
            right = tile.right - inset,
            bottom = tile.bottom - 12f * density,
        )
    }

    fun brightnessAt(slider: Box, x: Float): Int {
        val span = (slider.right - slider.left).coerceAtLeast(1f)
        val fraction = ((x - slider.left) / span).coerceIn(0f, 1f)
        return (fraction * TileBoard.FULL).toInt().coerceIn(0, TileBoard.FULL)
    }
}
