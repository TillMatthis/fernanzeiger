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
        nav.openPage("licht")
        nav.openOverlay("licht/e1")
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
    fun aDimmerValueOpensTheOverlayAndASwitchDoesNot() {
        val template = family()
        val spots = template.page("home")!!.widgets.first { it.id == "licht_kueche" }
        val value = PanelHit.tileAction(spots, dimmer = true, unavailable = false, x = 128f + 40f, y = PanelGrid.y(2) + 160f)
        assertEquals(TileAction.Adjust, value)
        val header = PanelHit.tileAction(spots, dimmer = true, unavailable = false, x = 128f + 40f, y = PanelGrid.y(2) + 30f)
        assertEquals(TileAction.Toggle, header)
        val deck = template.page("licht")!!.widgets.first { it.id == "k1" }
        val anywhere = PanelHit.tileAction(deck, dimmer = false, unavailable = false, x = deck.col * 192f + 160f, y = 40f)
        assertEquals(TileAction.Toggle, anywhere)
    }

    private fun family() = TemplateJson.parse(
        File(System.getProperty("fernanzeiger.templates"), "kueche-flur.json").readText(),
    )
}
