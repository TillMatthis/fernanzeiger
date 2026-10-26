package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.JsonValue
import de.tillmaessen.fernanzeiger.template.EntityRef
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.IdleSpec
import de.tillmaessen.fernanzeiger.template.NightSpec
import de.tillmaessen.fernanzeiger.template.PageSpec
import de.tillmaessen.fernanzeiger.template.PageType
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import de.tillmaessen.fernanzeiger.template.widgetKey
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TileBoardTest {
    @Test
    fun aToggleShowsOnBeforeTheHubAgrees() {
        val board = kitchen()
        val command = board.toggle(light("kitchen", "light.kitchen"))!!
        assertEquals("light.turn_on", command.service)
        assertTrue(command.data.isEmpty())
        assertTrue(board.face(light("kitchen", "light.kitchen"))!!.on)
    }

    @Test
    fun aSwitchUsesTheSwitchDomain() {
        val board = TileBoard().also { it.applyTemplate(template(switch("hall", "switch.hall"))) }
        val command = board.toggle(switch("hall", "switch.hall"))!!
        assertEquals("switch.turn_on", command.service)
        assertEquals("switch.hall", command.entityId)
        assertTrue(command.data.isEmpty())
        assertFalse(board.face(switch("hall", "switch.hall"))!!.dimmer)
    }

    @Test
    fun anErrorAckRevertsAndASuccessAckDoesNot() {
        val board = kitchen()
        val widget = light("kitchen", "light.kitchen")
        val command = board.toggle(widget)!!
        board.onAck(command.requestId, ok = true)
        assertTrue(board.face(widget)!!.on)
        board.onAck(command.requestId, ok = false)
        assertFalse(board.face(widget)!!.on)
    }

    @Test
    fun anUnrelatedErrorDoesNotRevert() {
        val board = kitchen()
        val widget = light("kitchen", "light.kitchen")
        board.toggle(widget)
        board.onAck("someone-else", ok = false)
        assertTrue(board.face(widget)!!.on)
    }

    @Test
    fun aDeltaReconcilesAndClearsTheOptimisticValue() {
        val board = kitchen()
        val widget = light("kitchen", "light.kitchen")
        val command = board.toggle(widget)!!
        assertTrue(board.face(widget)!!.on)
        board.applyDelta(listOf(entity("light.kitchen", "off", null)))
        assertFalse(board.face(widget)!!.on)
        board.onAck(command.requestId, ok = false)
        assertFalse(board.face(widget)!!.on)
    }

    @Test
    fun aSnapshotReplacesPendingState() {
        val board = kitchen()
        val widget = light("kitchen", "light.kitchen")
        board.toggle(widget)
        board.applySnapshot(listOf(entity("light.kitchen", "off", null)))
        assertFalse(board.face(widget)!!.on)
    }

    @Test
    fun aDimmerSendsBrightnessAndShowsItImmediately() {
        val board = dining()
        val command = board.commitBrightness("light.dining", 80)!!
        assertEquals("light.turn_on", command.service)
        assertEquals(JsonValue.Num(80), command.data["brightness"])
        val face = board.face(dimmer("dining", "light.dining"))!!
        assertTrue(face.on)
        assertTrue(face.dimmer)
        assertEquals(80, face.brightness)
        assertEquals(31, TileBoard.percent(80))
    }

    @Test
    fun aRoomTracksAsALightAndSendsColour() {
        val room = WidgetSpec(
            "essen",
            "room",
            EntityRef.One("light.esszimmer"),
            0,
            0,
            1,
            1,
            mapOf(
                "dimmer" to de.tillmaessen.fernanzeiger.template.JsonTree.Bool(true),
                "color" to de.tillmaessen.fernanzeiger.template.JsonTree.Bool(true),
                "cover" to de.tillmaessen.fernanzeiger.template.JsonTree.Str("cover.esstisch"),
            ),
        )
        val board = TileBoard().also { it.applyTemplate(template(room)) }
        board.applySnapshot(listOf(entity("light.esszimmer", "off", null)))
        assertTrue(board.toggle(room)!!.service == "light.turn_on")
        assertTrue(board.face(room)!!.on)
        val color = board.commitColor("light.esszimmer", listOf(255, 180, 80))!!
        assertEquals("light.turn_on", color.service)
        val rgb = color.data["rgb_color"] as JsonValue.Arr
        assertEquals(3, rgb.items.size)
        assertEquals(listOf("cover.esstisch"), room.coverIds())
    }

    @Test
    fun zeroBrightnessTurnsTheDimmerOff() {
        val board = dining()
        board.applySnapshot(listOf(entity("light.dining", "on", 200)))
        val command = board.commitBrightness("light.dining", 0)!!
        assertEquals("light.turn_off", command.service)
        assertTrue(command.data.isEmpty())
        val face = board.face(dimmer("dining", "light.dining"))!!
        assertFalse(face.on)
        assertEquals(0, face.brightness)
    }

    @Test
    fun aDragHoldsTheFingerAcrossADelta() {
        val board = dining()
        val widget = dimmer("dining", "light.dining")
        board.applySnapshot(listOf(entity("light.dining", "on", 40)))
        board.beginDrag("light.dining")
        board.preview("light.dining", 180)
        board.applyDelta(listOf(entity("light.dining", "on", 40)))
        assertEquals(180, board.face(widget)!!.brightness)
        board.endDrag("light.dining")
        assertEquals(40, board.face(widget)!!.brightness)
    }

    @Test
    fun anErrorDuringADragSnapsBack() {
        val board = dining()
        val widget = dimmer("dining", "light.dining")
        board.applySnapshot(listOf(entity("light.dining", "on", 40)))
        board.beginDrag("light.dining")
        board.preview("light.dining", 180)
        val command = board.commitBrightness("light.dining", 180)!!
        board.onAck(command.requestId, ok = false)
        val face = board.face(widget)!!
        assertEquals(40, face.brightness)
        assertTrue(face.on)
    }

    @Test
    fun togglingADimmerOnRestoresTheLastLevel() {
        val board = dining()
        val widget = dimmer("dining", "light.dining")
        board.applySnapshot(listOf(entity("light.dining", "off", 90)))
        val command = board.toggle(widget)!!
        assertEquals("light.turn_on", command.service)
        assertEquals(JsonValue.Num(90), command.data["brightness"])
        assertEquals(90, board.face(widget)!!.brightness)
    }

    @Test
    fun aLightWithoutBrightnessDoesNotSendALevel() {
        val board = kitchen()
        assertNull(board.commitBrightness("light.kitchen", 10))
        assertNull(board.toggle(light("missing", "light.missing")))
    }

    @Test
    fun theSameEntityIsSharedAcrossPages() {
        val spots = light("spots", "light.essentials_gu10_7")
        val template = template(spots).let { base ->
            base.copy(
                pages = base.pages + PageSpec(
                    id = "licht",
                    title = "Licht",
                    hidden = false,
                    type = PageType.Grid,
                    widgets = listOf(spots.copy(id = "k2")),
                    options = emptyMap(),
                ),
            )
        }
        val board = TileBoard().also { it.applyTemplate(template) }
        board.toggle(spots)
        val faces = board.faces(template)
        assertTrue(faces[widgetKey("home", "spots")]!!.on)
        assertTrue(faces[widgetKey("licht", "k2")]!!.on)
    }

    @Test
    fun unavailableDoesNotToggle() {
        val board = kitchen()
        val widget = light("kitchen", "light.kitchen")
        board.applySnapshot(listOf(entity("light.kitchen", "unavailable", null)))
        assertNull(board.toggle(widget))
        assertTrue(board.face(widget)!!.unavailable)
    }

    private fun kitchen(): TileBoard {
        return TileBoard().also { it.applyTemplate(template(light("kitchen", "light.kitchen"))) }
    }

    private fun dining(): TileBoard {
        return TileBoard().also { it.applyTemplate(template(dimmer("dining", "light.dining"))) }
    }

    private fun template(widget: WidgetSpec): FrameTemplate {
        return FrameTemplate(
            version = 1,
            frameId = "demo",
            calendars = emptyList(),
            pages = listOf(
                PageSpec("home", "Home", hidden = false, PageType.Grid, listOf(widget), emptyMap()),
            ),
            rail = emptyList(),
            idle = IdleSpec("home", 60),
            night = NightSpec(3, 12, 30),
        )
    }

    private fun light(id: String, entity: String): WidgetSpec {
        return WidgetSpec(id, "light", EntityRef.One(entity), 0, 0, 1, 1, emptyMap())
    }

    private fun dimmer(id: String, entity: String): WidgetSpec {
        return light(id, entity).copy(options = mapOf("dimmer" to de.tillmaessen.fernanzeiger.template.JsonTree.Bool(true)))
    }

    private fun switch(id: String, entity: String): WidgetSpec {
        return WidgetSpec(id, "switch", EntityRef.One(entity), 0, 0, 1, 1, mapOf("label" to de.tillmaessen.fernanzeiger.template.JsonTree.Str("Hall")))
    }

    private fun entity(id: String, state: String, brightness: Int?): EntityState {
        return EntityState(id, EntityKind.Light, id, state, brightness)
    }
}
