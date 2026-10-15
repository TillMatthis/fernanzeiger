package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.JsonValue
import de.tillmaessen.fernanzeiger.template.TemplateJson
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ClimateWidgetTest {
    @Test
    fun homeWeatherStaysLargeAndTheIndoorLineOpensTheSheet() {
        val kitchen = template("kueche-flur.json")
        assertTrue(kitchen.pages.flatMap { it.widgets }.none { it.kind == "climate" })
        val weather = kitchen.page("home")!!.widgets.first { it.id == "wetter" }
        assertEquals(4, weather.col)
        assertEquals(0, weather.row)
        assertEquals(2, weather.w)
        assertEquals(2, weather.h)
        assertEquals("climate.zuhause_zone_1_circuit_0_climate", weather.optionText("climate"))
        val box = PanelGrid.rect(weather.col, weather.row, weather.w, weather.h)
        val band = PanelHit.climateBand(box)
        assertEquals(box.left, band.left)
        assertEquals(box.right, band.right)
        assertTrue(band.height >= 64f)
        assertTrue(band.contains(box.left + 4f, box.bottom - 8f))
        assertTrue(band.contains(box.right - 4f, box.bottom - 8f))
        assertEquals(false, band.contains(box.left + 8f, band.top - 8f))
        assertEquals("20,6° · Auto", ClimateText.indoorValue(206, "auto"))
        assertEquals(PanelTheme.accent, ClimateText.indoorValueColor("heating"))
        assertEquals(PanelTheme.text, ClimateText.indoorValueColor("idle"))
        assertEquals(PanelTheme.muted, PanelTheme.indoorLabel)
    }

    @Test
    fun setTargetStepsByHalfADegreeAndRollsBackOnError() {
        val board = ClimateBoard()
        val id = "climate.zuhause_zone_1_circuit_0_climate"
        board.applySnapshot(
            listOf(
                EntityState(
                    id = id,
                    kind = EntityKind.Climate,
                    name = "Zuhause",
                    state = "auto",
                    currentTemperature = 206,
                    targetTemperature = 210,
                    hvacAction = "idle",
                ),
            ),
        )
        val command = board.setTarget(id, 203)!!
        assertEquals("climate.set_temperature", command.service)
        assertEquals(JsonValue.Decimal(20.5), command.data["temperature"])
        assertEquals(205, board.face(id)!!.target)
        assertEquals("Soll 20,5°", ClimateText.soll(board.face(id)!!.target))
        board.onAck(command.requestId, ok = false)
        assertEquals(210, board.face(id)!!.target)

        val mode = board.setMode(id, "heat")!!
        assertEquals("climate.set_hvac_mode", mode.service)
        assertEquals(JsonValue.Text("heat"), mode.data["hvac_mode"])
        assertEquals("heat", board.face(id)!!.mode)
        assertEquals("HEIZEN", ClimateText.modePill(board.face(id)!!.mode))
    }

    private fun template(name: String) = TemplateJson.parse(
        File(System.getProperty("fernanzeiger.templates"), name).readText(),
    )
}
