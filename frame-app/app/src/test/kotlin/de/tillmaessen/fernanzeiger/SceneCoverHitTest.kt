package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.template.EntityRef
import de.tillmaessen.fernanzeiger.template.JsonTree
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import org.junit.Assert.assertEquals
import org.junit.Test

class SceneCoverHitTest {
    @Test
    fun aSceneTileRunsItsScene() {
        val tile = scene("sz", "scene.film", col = 2, row = 3)
        val (x, y) = centre(tile)
        assertEquals(TileAction.Scene("scene.film"), PanelHit.sceneAction(tile, x, y))
        assertEquals(TileAction.None, PanelHit.sceneAction(tile, 0f, 0f))
    }

    @Test
    fun aSceneWithATodoIdDoesNothing() {
        val tile = scene("sz", "TODO.scene_film", col = 2, row = 3)
        val (x, y) = centre(tile)
        assertEquals(TileAction.None, PanelHit.sceneAction(tile, x, y))
    }

    @Test
    fun eachPillOfASceneBarRunsItsOwnScene() {
        val ids = listOf("scene.a", "scene.b", "TODO.scene_c", "scene.d", "scene.e")
        val bar = WidgetSpec("bar", "scene_bar", EntityRef.Many(ids), 0, 3, 6, 1, emptyMap())
        val box = PanelGrid.rect(bar.col, bar.row, bar.w, bar.h)
        val pills = PanelHit.presetBoxes(box, ids.size)
        assertEquals(ids.size, pills.size)
        for ((index, pill) in pills.withIndex()) {
            val expected = if (ids[index].startsWith("TODO")) TileAction.None else TileAction.Scene(ids[index])
            assertEquals(expected, PanelHit.sceneAction(bar, (pill.left + pill.right) / 2f, (pill.top + pill.bottom) / 2f))
        }
        assertEquals(TileAction.None, PanelHit.sceneAction(bar, box.left + 40f, box.top + 24f))
    }

    @Test
    fun aSmallCoverTileStopsAMovingCoverAndOtherwiseFlipsIt() {
        val tile = cover("rk", "cover.kuche", w = 1)
        val (x, y) = centre(tile)
        fun tap(motion: CoverMotion?): TileAction {
            val covers = motion?.let { mapOf("cover.kuche" to CoverFace("cover.kuche", it, null)) }.orEmpty()
            return PanelHit.coverAction(tile, covers, x, y)
        }
        assertEquals(TileAction.Cover(CoverOp.Close, listOf("cover.kuche")), tap(CoverMotion.Open))
        assertEquals(TileAction.Cover(CoverOp.Open, listOf("cover.kuche")), tap(CoverMotion.Closed))
        assertEquals(TileAction.Cover(CoverOp.Stop, listOf("cover.kuche")), tap(CoverMotion.Closing))
        assertEquals(TileAction.None, tap(CoverMotion.Unavailable))
        assertEquals(TileAction.None, tap(null))
    }

    @Test
    fun aWideCoverTileHasOpenStopAndCloseButtons() {
        val tile = cover("re", "cover.esstisch", w = 2)
        assertEquals(listOf(CoverOp.Open, CoverOp.Stop, CoverOp.Close), PanelHit.coverButtons(tile))
        val box = PanelGrid.rect(tile.col, tile.row, tile.w, tile.h)
        val covers = mapOf("cover.esstisch" to CoverFace("cover.esstisch", CoverMotion.Open, 100))
        val pills = PanelHit.presetBoxes(box, 3)
        val ops = pills.map { pill ->
            PanelHit.coverAction(tile, covers, (pill.left + pill.right) / 2f, (pill.top + pill.bottom) / 2f)
        }
        assertEquals(
            listOf(
                TileAction.Cover(CoverOp.Open, listOf("cover.esstisch")),
                TileAction.Cover(CoverOp.Stop, listOf("cover.esstisch")),
                TileAction.Cover(CoverOp.Close, listOf("cover.esstisch")),
            ),
            ops,
        )
        assertEquals(TileAction.None, PanelHit.coverAction(tile, covers, box.left + 40f, box.top + 24f))
    }

    @Test
    fun theButtonsOptionPicksAndOrdersTheButtons() {
        val buttons = JsonTree.Arr(listOf(JsonTree.Str("close"), JsonTree.Str("open"), JsonTree.Str("bogus")))
        val tile = cover("re", "cover.esstisch", w = 2).copy(options = mapOf("buttons" to buttons))
        assertEquals(listOf(CoverOp.Close, CoverOp.Open), PanelHit.coverButtons(tile))
        val onlyBogus = tile.copy(options = mapOf("buttons" to JsonTree.Arr(listOf(JsonTree.Str("bogus")))))
        assertEquals(listOf(CoverOp.Open, CoverOp.Stop, CoverOp.Close), PanelHit.coverButtons(onlyBogus))
    }

    @Test
    fun aCoverGroupRunsTheOperationOnEveryMember() {
        val ids = listOf("cover.kuche", "cover.esstisch", "cover.wohnen_links")
        val group = WidgetSpec("rall", "cover_group", EntityRef.Many(ids), 4, 2, 2, 1, emptyMap())
        assertEquals(listOf(CoverOp.Open, CoverOp.Close), PanelHit.coverButtons(group))
        val covers = ids.associateWith { CoverFace(it, CoverMotion.Open, 100) }
        val box = PanelGrid.rect(group.col, group.row, group.w, group.h)
        val close = PanelHit.presetBoxes(box, 2)[1]
        val action = PanelHit.coverAction(group, covers, (close.left + close.right) / 2f, (close.top + close.bottom) / 2f)
        assertEquals(TileAction.Cover(CoverOp.Close, ids), action)
    }

    @Test
    fun aCoverWithATodoIdDoesNothing() {
        val tile = cover("rk", "TODO.cover_kuche", w = 1)
        val (x, y) = centre(tile)
        val covers = mapOf("TODO.cover_kuche" to CoverFace("TODO.cover_kuche", CoverMotion.Open, null))
        assertEquals(TileAction.None, PanelHit.coverAction(tile, covers, x, y))
    }

    private fun scene(id: String, entity: String, col: Int, row: Int): WidgetSpec {
        return WidgetSpec(id, "scene", EntityRef.One(entity), col, row, 1, 1, emptyMap())
    }

    private fun cover(id: String, entity: String, w: Int): WidgetSpec {
        return WidgetSpec(id, "cover", EntityRef.One(entity), 3, 1, w, 1, emptyMap())
    }

    private fun centre(widget: WidgetSpec): Pair<Float, Float> {
        val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
        return (box.left + box.right) / 2f to (box.top + box.bottom) / 2f
    }
}
