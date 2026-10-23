package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class PanelGridTest {
    @Test
    fun thePanelAddsUp() {
        assertTrue(PanelGrid.screenChecks())
        assertEquals(1280, PanelGrid.SCREEN_W)
        assertEquals(800, PanelGrid.SCREEN_H)
    }

    @Test
    fun cellsUseThePitchFormula() {
        assertEquals(128, PanelGrid.x(0))
        assertEquals(320, PanelGrid.x(1))
        assertEquals(24, PanelGrid.y(0))
        assertEquals(216, PanelGrid.y(1))
        assertEquals(176, PanelGrid.span(1))
        assertEquals(368, PanelGrid.span(2))
        assertEquals(752, PanelGrid.span(4))
        assertEquals(1136, PanelGrid.span(6))

        val cell = PanelGrid.rect(0, 0, 1, 1)
        assertEquals(Box(128f, 24f, 304f, 200f), cell)

        val wide = PanelGrid.rect(0, 0, 4, 2)
        assertEquals(752f, wide.width)
        assertEquals(368f, wide.height)

        val full = PanelGrid.rect(0, 0, 6, 4)
        assertEquals(1264f, full.right)
        assertEquals(776f, full.bottom)
        assertEquals(PanelGrid.SCREEN_W - PanelGrid.MARGIN_R, full.right.toInt())
        assertEquals(PanelGrid.SCREEN_H - PanelGrid.MARGIN_TB, full.bottom.toInt())
    }

    @Test
    fun aMatchingViewIsOneToOne() {
        val space = PanelSpace.of(1280, 800)
        assertEquals(1f, space.scale)
        assertEquals(0f, space.dx)
        assertEquals(0f, space.dy)
        assertEquals(128f to 24f, space.toPanel(128f, 24f))
    }
}
