package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.template.TemplateJson
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class PanelNavTest {
    @Test
    fun idleReturnsHomeAndClosesTheOverlay() {
        val nav = PanelNav()
        nav.applyTemplate(family())
        nav.touch(0L)
        nav.openPage("raeume")
        nav.openOverlay("raeume/r_kueche")
        assertFalse(nav.idleDue(59_999L))
        assertTrue(nav.idleDue(60_000L))
        assertTrue(nav.goIdle())
        assertEquals("home", nav.pageId)
        assertFalse(nav.overview)
        assertNull(nav.overlayKey)
        assertFalse(nav.goIdle())
    }

    @Test
    fun overviewIncludesHiddenPagesAndRailSkipsThem() {
        val template = family()
        val slots = PanelHit.rail(template)
        assertEquals("home", slots.first().page)
        assertTrue(slots.last().overview)
        assertEquals(PanelGrid.SCREEN_H - PanelGrid.RAIL_PAD_Y - PanelGrid.RAIL_ITEM, slots.last().box.top.toInt())
        assertTrue(slots.none { it.page == "diagnose" })
        val cards = PanelHit.overviewCards(template.pages)
        assertEquals(template.pages.size, cards.size)
        assertTrue(cards.any { it.page.hidden })
        assertEquals(272f, cards.first().outer.width)
    }

    @Test
    fun aRoomTileTogglesAboveAndOpensTheSheetBelow() {
        val template = family()
        val kitchen = template.page("home")!!.widgets.first { it.id == "raum_kueche" }
        val box = PanelGrid.rect(kitchen.col, kitchen.row, kitchen.w, kitchen.h)
        val value = PanelHit.tileAction(
            kitchen,
            dimmer = true,
            unavailable = false,
            x = box.left + 40f,
            y = box.bottom - 20f,
        )
        assertEquals(TileAction.Adjust, value)
        val header = PanelHit.tileAction(
            kitchen,
            dimmer = true,
            unavailable = false,
            x = box.left + 40f,
            y = box.top + 30f,
        )
        assertEquals(TileAction.Toggle, header)
        val wide = template.page("raeume")!!.widgets.first { it.id == "r_wohnen" }
        val wideBox = PanelGrid.rect(wide.col, wide.row, wide.w, wide.h)
        val open = PanelHit.tileAction(
            wide,
            dimmer = true,
            unavailable = false,
            x = wideBox.left + 40f,
            y = wideBox.bottom - 20f,
        )
        assertEquals(TileAction.Adjust, open)
    }

    private fun family() = TemplateJson.parse(
        File(System.getProperty("fernanzeiger.templates"), "kueche-flur.json").readText(),
    )
}
