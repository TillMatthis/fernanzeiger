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
    fun mediumTileOpensTheSheetAndTheKitchenTemplateLeavesItUnplaced() {
        val kitchen = template("kueche-flur.json")
        assertTrue(kitchen.pages.flatMap { it.widgets }.none { it.kind == "climate" })
        val placed = template("climate-widget.json")
        val heat = placed.page("home")!!.widgets.first { it.kind == "climate" }
        val weather = placed.page("home")!!.widgets.first { it.kind == "weather" }
        assertEquals("climate.zuhause_zone_1_circuit_0_climate", heat.entity.single())
        assertEquals(4, heat.col)
        assertEquals(1, heat.row)
        assertEquals(2, heat.w)
        assertEquals(1, heat.h)
        assertEquals(1, weather.h)
        val box = PanelGrid.rect(heat.col, heat.row, heat.w, heat.h)
        assertEquals(TileAction.OpenHeat, PanelHit.climateAction(heat, box.left + 24f, box.bottom - 24f))
        assertEquals(TileAction.OpenHeat, PanelHit.climateAction(heat, box.right - 20f, box.top + 28f))
        assertTrue(PanelHit.opensDetails("climate"))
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
