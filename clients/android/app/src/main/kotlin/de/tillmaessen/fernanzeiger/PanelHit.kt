package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.JsonTree
import de.tillmaessen.fernanzeiger.template.OVERVIEW_PAGE
import de.tillmaessen.fernanzeiger.template.PageSpec
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import kotlin.math.min

data class RailSlot(
    val page: String,
    val label: String,
    val icon: String,
    val overview: Boolean,
    val box: Box,
)

data class OverviewCard(
    val page: PageSpec,
    val outer: Box,
    val preview: Box,
)

sealed class TileAction {
    data object None : TileAction()
    data object Toggle : TileAction()
    data object Adjust : TileAction()
    data object OpenHeat : TileAction()
    data class Preset(val percent: Int) : TileAction()
    data class Color(val rgb: List<Int>) : TileAction()
    data class Scene(val entityId: String) : TileAction()
    data class Cover(val op: CoverOp, val entityIds: List<String>) : TileAction()
}

/** Hit targets in 1280×800 panel pixels. Drawing uses the same boxes. */
object PanelHit {
    const val OVERVIEW_HEADER = 64
    const val OVERVIEW_GAP = 24
    private const val CARD_PAD = 12f
    private const val PREVIEW_H = 136f
    private const val LABEL_BLOCK = 40f

    fun rail(template: FrameTemplate): List<RailSlot> {
        val top = ArrayList<RailSlot>()
        var bottomLabel = "Alles"
        var bottomIcon = "layout-grid"
        for (item in template.rail) {
            if (item.page == OVERVIEW_PAGE) {
                bottomLabel = item.label
                bottomIcon = item.icon
                continue
            }
            val page = template.page(item.page) ?: continue
            if (page.hidden || item.position == "bottom") {
                continue
            }
            top.add(placeholder(item.page, item.label, item.icon, overview = false))
        }
        val bottomY = PanelGrid.SCREEN_H - PanelGrid.RAIL_PAD_Y - PanelGrid.RAIL_ITEM
        val placed = ArrayList<RailSlot>(top.size + 1)
        var y = PanelGrid.RAIL_PAD_Y
        for (slot in top) {
            val next = y + PanelGrid.RAIL_ITEM
            if (next > bottomY - PanelGrid.RAIL_GAP) {
                break
            }
            placed.add(slot.copy(box = itemBox(y)))
            y += PanelGrid.RAIL_ITEM + PanelGrid.RAIL_GAP
        }
        placed.add(
            RailSlot(OVERVIEW_PAGE, bottomLabel, bottomIcon, overview = true, box = itemBox(bottomY)),
        )
        return placed
    }

    fun overviewCards(pages: List<PageSpec>): List<OverviewCard> {
        if (pages.isEmpty()) {
            return emptyList()
        }
        val cols = min(4, pages.size)
        val rows = (pages.size + cols - 1) / cols
        val gap = PanelGrid.GUTTER.toFloat()
        val width = (PanelGrid.span(PanelGrid.COLS) - gap * (cols - 1)) / cols
        val natural = CARD_PAD + PREVIEW_H + LABEL_BLOCK
        val available = PanelGrid.SCREEN_H - PanelGrid.CONTENT_Y - cardTop() - PanelGrid.MARGIN_TB
        val height = if (rows <= 1) {
            natural
        } else {
            val needed = rows * natural + (rows - 1) * gap
            if (needed <= available) natural else (available - (rows - 1) * gap) / rows
        }
        return pages.mapIndexed { index, page ->
            val col = index % cols
            val row = index / cols
            val left = PanelGrid.CONTENT_X + col * (width + gap)
            val top = cardTop() + row * (height + gap)
            val outer = Box(left, top, left + width, top + height)
            val previewBottom = (outer.bottom - LABEL_BLOCK).coerceAtLeast(outer.top + CARD_PAD)
            OverviewCard(
                page = page,
                outer = outer,
                preview = Box(
                    outer.left + CARD_PAD,
                    outer.top + CARD_PAD,
                    outer.right - CARD_PAD,
                    previewBottom,
                ),
            )
        }
    }

    fun cardTop(): Float {
        return (PanelGrid.CONTENT_Y + OVERVIEW_HEADER + OVERVIEW_GAP).toFloat()
    }

    fun opensDetails(kind: String): Boolean {
        return kind == "light" || kind == "switch" || kind == "room" ||
            kind == "climate" || kind == "sensor" || kind == "binary_sensor"
    }

    /** Colour presets on a room sheet when `options.color` is set. */
    val roomColors: List<Pair<String, List<Int>>> = listOf(
        "Warm" to listOf(255, 180, 80),
        "Neutral" to listOf(255, 220, 180),
        "Kühl" to listOf(180, 210, 255),
        "Soft" to listOf(255, 120, 160),
    )

    fun roomCoverIds(widget: WidgetSpec): List<String> = widget.coverIds()

    /** Habitat tile. The template kind is still open; both names are accepted. */
    fun opensAssistant(kind: String): Boolean = kind == "assistant" || kind == "habitat"

    /**
     * Empty strip above the rail icons, where the link dot sits.
     * A long-press here opens the assistant bench when the page has no habitat tile.
     */
    fun assistantDebugStrip(x: Float, y: Float): Boolean {
        return x >= 0f && x < PanelGrid.RAIL_W && y >= 0f && y < PanelGrid.RAIL_PAD_Y
    }

    const val ASSISTANT_DEBUG = "__assistant_debug"

    /** The whole climate tile opens the heating sheet, including the mode pill. */
    fun climateAction(widget: WidgetSpec, x: Float, y: Float): TileAction {
        if (widget.kind != "climate") {
            return TileAction.None
        }
        val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
        return if (box.contains(x, y)) TileAction.OpenHeat else TileAction.None
    }

    /** A scene tile runs its scene. A scene bar has one pill per scene. A `TODO` id stays inert. */
    fun sceneAction(widget: WidgetSpec, x: Float, y: Float): TileAction {
        val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
        if (!box.contains(x, y)) {
            return TileAction.None
        }
        val ids = widget.entity.all()
        val id = when (widget.kind) {
            "scene" -> ids.singleOrNull()
            "scene_bar" -> ids.getOrNull(presetBoxes(box, ids.size).indexOfFirst { it.contains(x, y) })
            else -> null
        } ?: return TileAction.None
        return if (id.startsWith("TODO")) TileAction.None else TileAction.Scene(id)
    }

    /**
     * Buttons on a cover tile, in order. Only tiles at least two cells wide have them:
     * `options.buttons` when it names known operations, else open/stop/close (open/close for a group).
     */
    fun coverButtons(widget: WidgetSpec): List<CoverOp> {
        if (widget.w < 2) {
            return emptyList()
        }
        val named = (widget.options["buttons"] as? JsonTree.Arr)?.items
            ?.mapNotNull { node -> (node as? JsonTree.Str)?.value?.let { CoverOp.fromName(it) } }
            ?.distinct()
        if (!named.isNullOrEmpty()) {
            return named
        }
        return if (widget.kind == "cover_group") {
            listOf(CoverOp.Open, CoverOp.Close)
        } else {
            listOf(CoverOp.Open, CoverOp.Stop, CoverOp.Close)
        }
    }

    /**
     * A cover button, or a tap on a tile without buttons (stop while moving, else flip it).
     * Nothing happens while no cover of the tile is usable, or while an id is still `TODO`.
     */
    fun coverAction(widget: WidgetSpec, covers: Map<String, CoverFace>, x: Float, y: Float): TileAction {
        val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
        if (!box.contains(x, y)) {
            return TileAction.None
        }
        val ids = widget.entity.all()
        if (ids.isEmpty() || ids.any { it.startsWith("TODO") }) {
            return TileAction.None
        }
        val face = CoverBoard.aggregate(ids.map { covers[it] }) ?: return TileAction.None
        val buttons = coverButtons(widget)
        if (buttons.isNotEmpty()) {
            val hit = presetBoxes(box, buttons.size).indexOfFirst { it.contains(x, y) }
            return if (hit >= 0) TileAction.Cover(buttons[hit], ids) else TileAction.None
        }
        val op = CoverBoard.tapOp(face) ?: return TileAction.None
        return TileAction.Cover(op, ids)
    }

    fun tileAction(widget: WidgetSpec, dimmer: Boolean, unavailable: Boolean, x: Float, y: Float): TileAction {
        val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
        if (!box.contains(x, y) || unavailable) {
            return TileAction.None
        }
        if (widget.kind != "light" && widget.kind != "switch" && widget.kind != "room") {
            return TileAction.None
        }
        // A room always opens its sheet from the lower band (brightness, colour, covers).
        if (widget.kind == "room") {
            val adjustTop = if (widget.w >= 2) box.bottom - 112f else box.bottom - 72f
            return if (y >= adjustTop) TileAction.Adjust else TileAction.Toggle
        }
        if (!dimmer) {
            return TileAction.Toggle
        }
        if (widget.w >= 2 && widget.h >= 2) {
            val presets = largePresets(widget)
            val boxes = presetBoxes(box, presets.size)
            val hit = boxes.indexOfFirst { it.contains(x, y) }
            if (hit >= 0) {
                return TileAction.Preset(presets[hit])
            }
            val presetTop = boxes.firstOrNull()?.top ?: (box.bottom - PanelGrid.TILE_PAD - 48f)
            if (y >= box.top + 72f && y < presetTop) {
                return TileAction.Adjust
            }
            return TileAction.Toggle
        }
        val adjustTop = if (widget.w >= 2) box.bottom - 112f else box.bottom - 72f
        return if (y >= adjustTop) TileAction.Adjust else TileAction.Toggle
    }

    fun largePresets(widget: WidgetSpec): List<Int> {
        return widget.optionInts("presets") ?: listOf(0, 50, 100)
    }

    fun overlayPresets(widget: WidgetSpec): List<Int> {
        return widget.optionInts("presets") ?: listOf(0, 25, 50, 75, 100)
    }

    fun presetBoxes(box: Box, count: Int, height: Float = 48f): List<Box> {
        if (count <= 0) {
            return emptyList()
        }
        val bottom = box.bottom - PanelGrid.TILE_PAD
        val top = bottom - height
        val gap = 8f
        val left = box.left + PanelGrid.TILE_PAD
        val right = box.right - PanelGrid.TILE_PAD
        val width = (right - left - gap * (count - 1)) / count
        return List(count) { index ->
            val start = left + index * (width + gap)
            Box(start, top, start + width, bottom)
        }
    }

    val overlayPanel = Box(304f, 120f, 1088f, 680f)
    val detailsPanel = Box(304f, 180f, 1088f, 620f)

    fun closeBox(panel: Box): Box {
        val left = panel.right - PanelGrid.OVERLAY_PAD - 64f
        val top = panel.top + PanelGrid.OVERLAY_PAD
        return Box(left, top, left + 64f, top + 64f)
    }

    fun overlaySlider(): Box {
        val left = overlayPanel.left + PanelGrid.OVERLAY_PAD
        val top = overlayPanel.top + PanelGrid.OVERLAY_PAD + 80f
        val bottom = overlayPanel.bottom - PanelGrid.OVERLAY_PAD
        return Box(left, top, left + 160f, bottom)
    }

    fun overlayPresetBoxes(count: Int): List<Box> {
        if (count <= 0) {
            return emptyList()
        }
        val left = overlayPanel.left + PanelGrid.OVERLAY_PAD + 160f + 40f
        val right = overlayPanel.right - PanelGrid.OVERLAY_PAD
        val bottom = overlayPanel.bottom - PanelGrid.OVERLAY_PAD
        val top = bottom - 64f
        val gap = 8f
        val width = (right - left - gap * (count - 1)) / count
        return List(count) { index ->
            val start = left + index * (width + gap)
            Box(start, top, start + width, bottom)
        }
    }

    /** Brightness presets sit above colour and cover rows on a room sheet. */
    fun roomBrightnessPresetBoxes(count: Int, hasColor: Boolean, hasCover: Boolean): List<Box> {
        if (count <= 0) {
            return emptyList()
        }
        val rows = (if (hasColor) 1 else 0) + (if (hasCover) 1 else 0)
        val bottom = overlayPanel.bottom - PanelGrid.OVERLAY_PAD - rows * 76f
        return rowBoxes(count, bottom - 64f, bottom)
    }

    fun roomColorBoxes(hasCover: Boolean): List<Box> {
        val bottom = overlayPanel.bottom - PanelGrid.OVERLAY_PAD - if (hasCover) 76f else 0f
        return rowBoxes(roomColors.size, bottom - 64f, bottom)
    }

    fun roomCoverBoxes(): List<Box> {
        val bottom = overlayPanel.bottom - PanelGrid.OVERLAY_PAD
        return rowBoxes(3, bottom - 64f, bottom)
    }

    private fun rowBoxes(count: Int, top: Float, bottom: Float): List<Box> {
        if (count <= 0) {
            return emptyList()
        }
        val left = overlayPanel.left + PanelGrid.OVERLAY_PAD + 160f + 40f
        val right = overlayPanel.right - PanelGrid.OVERLAY_PAD
        val gap = 8f
        val width = (right - left - gap * (count - 1)) / count
        return List(count) { index ->
            val start = left + index * (width + gap)
            Box(start, top, start + width, bottom)
        }
    }

    fun climateBand(box: Box): Box {
        return Box(box.left, (box.bottom - 64f).coerceAtLeast(box.top), box.right, box.bottom)
    }

    fun weekPills(box: Box, count: Int): List<Box> {
        if (count <= 0) {
            return emptyList()
        }
        val height = 48f
        val top = box.top + 12f
        val gap = 4f
        val width = 156f
        val right = box.right - 16f
        return List(count) { index ->
            val end = right - (count - 1 - index) * (width + gap)
            Box(end - width, top, end, top + height)
        }
    }

    /** Day columns and the hour grid inside a week widget. */
    fun weekGrid(box: Box): Box {
        return Box(box.left + 16f + 48f, box.top + 128f, box.right - 16f, box.bottom - 16f)
    }

    fun weekDayBoxes(box: Box): List<Box> {
        val grid = weekGrid(box)
        val gap = 8f
        val col = (grid.width - gap * 6f) / 7f
        return List(7) { index ->
            val left = grid.left + index * (col + gap)
            Box(left, box.top + 88f, left + col, box.top + 120f)
        }
    }

    fun heatModes(): List<Box> {
        return overlayPresetBoxes(ClimateText.modes.size)
    }

    fun heatPresets(): List<Box> {
        val row = overlayPresetBoxes(ClimateText.presets.size)
        return row.map { box -> Box(box.left, box.top - 76f, box.right, box.bottom - 76f) }
    }

    fun heatSlider(): Box {
        val slider = overlaySlider()
        val presets = heatPresets()
        val bottom = presets.firstOrNull()?.top?.minus(16f) ?: slider.bottom
        return Box(slider.left, slider.top, slider.right, bottom)
    }

    fun brightnessAt(slider: Box, y: Float): Int {
        val span = (slider.bottom - slider.top).coerceAtLeast(1f)
        val fraction = ((slider.bottom - y) / span).coerceIn(0f, 1f)
        return (fraction * TileBoard.FULL).toInt().coerceIn(0, TileBoard.FULL)
    }

    private fun itemBox(y: Int): Box {
        val left = ((PanelGrid.RAIL_W - PanelGrid.RAIL_ITEM) / 2).toFloat()
        return Box(left, y.toFloat(), left + PanelGrid.RAIL_ITEM, y + PanelGrid.RAIL_ITEM.toFloat())
    }

    private fun placeholder(page: String, label: String, icon: String, overview: Boolean): RailSlot {
        return RailSlot(page, label, icon, overview, box = Box(0f, 0f, 0f, 0f))
    }
}
