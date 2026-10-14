package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.JsonValue
import de.tillmaessen.fernanzeiger.proto.Tile
import de.tillmaessen.fernanzeiger.proto.TileKind
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TileBoardTest {
    @Test
    fun aToggleShowsOnBeforeTheHubAgrees() {
        val board = kitchen()
        val command = board.toggle("light.kitchen")!!
        assertEquals("light.turn_on", command.service)
        assertTrue(command.data.isEmpty())
        assertTrue(board.tiles().single().on)
    }

    @Test
    fun anErrorAckRevertsAndASuccessAckDoesNot() {
        val board = kitchen()
        val command = board.toggle("light.kitchen")!!
        board.onAck(command.requestId, ok = true)
        assertTrue(board.tiles().single().on)
        board.onAck(command.requestId, ok = false)
        assertFalse(board.tiles().single().on)
    }

    @Test
    fun anUnrelatedErrorDoesNotRevert() {
        val board = kitchen()
        board.toggle("light.kitchen")
        board.onAck("someone-else", ok = false)
        assertTrue(board.tiles().single().on)
    }

    @Test
    fun aDeltaReconcilesAndClearsTheOptimisticValue() {
        val board = kitchen()
        val command = board.toggle("light.kitchen")!!
        assertTrue(board.tiles().single().on)
        board.applyDelta(listOf(entity("light.kitchen", "off", null)))
        assertFalse(board.tiles().single().on)
        board.onAck(command.requestId, ok = false)
        assertFalse(board.tiles().single().on)
    }

    @Test
    fun aSnapshotReplacesPendingState() {
        val board = kitchen()
        board.toggle("light.kitchen")
        board.applySnapshot(listOf(entity("light.kitchen", "off", null)))
        assertFalse(board.tiles().single().on)
    }

    @Test
    fun aDimmerSendsBrightnessAndShowsItImmediately() {
        val board = dining()
        val command = board.commitBrightness("light.dining", 80)!!
        assertEquals("light.turn_on", command.service)
        assertEquals(JsonValue.Num(80), command.data["brightness"])
        val face = board.tiles().single()
        assertTrue(face.on)
        assertEquals(80, face.brightness)
        assertEquals(31, TileBoard.percent(80))
    }

    @Test
    fun zeroBrightnessTurnsTheDimmerOff() {
        val board = dining()
        board.applySnapshot(listOf(entity("light.dining", "on", 200)))
        val command = board.commitBrightness("light.dining", 0)!!
        assertEquals("light.turn_off", command.service)
        assertTrue(command.data.isEmpty())
        assertFalse(board.tiles().single().on)
        assertEquals(0, board.tiles().single().brightness)
    }

    @Test
    fun aDragHoldsTheFingerAcrossADelta() {
        val board = dining()
        board.applySnapshot(listOf(entity("light.dining", "on", 40)))
        board.beginDrag("light.dining")
        board.preview("light.dining", 180)
        board.applyDelta(listOf(entity("light.dining", "on", 40)))
        assertEquals(180, board.tiles().single().brightness)
        board.endDrag("light.dining")
        assertEquals(40, board.tiles().single().brightness)
    }

    @Test
    fun anErrorDuringADragSnapsBack() {
        val board = dining()
        board.applySnapshot(listOf(entity("light.dining", "on", 40)))
        board.beginDrag("light.dining")
        board.preview("light.dining", 180)
        val command = board.commitBrightness("light.dining", 180)!!
        board.onAck(command.requestId, ok = false)
        val face = board.tiles().single()
        assertEquals(40, face.brightness)
        assertTrue(face.on)
    }

    @Test
    fun togglingADimmerOnRestoresTheLastLevel() {
        val board = dining()
        board.applySnapshot(listOf(entity("light.dining", "off", 90)))
        val command = board.toggle("light.dining")!!
        assertEquals("light.turn_on", command.service)
        assertEquals(JsonValue.Num(90), command.data["brightness"])
        assertEquals(90, board.tiles().single().brightness)
    }

    @Test
    fun anUnknownTileIsNotACommand() {
        val board = kitchen()
        assertNull(board.toggle("light.missing"))
        assertNull(board.commitBrightness("light.kitchen", 10))
    }

    private fun kitchen(): TileBoard {
        return TileBoard().also {
            it.applyConfig(listOf(Tile("light.kitchen", "Kitchen", TileKind.Light)))
        }
    }

    private fun dining(): TileBoard {
        return TileBoard().also {
            it.applyConfig(listOf(Tile("light.dining", "Dining", TileKind.Dimmer)))
        }
    }

    private fun entity(id: String, state: String, brightness: Int?): EntityState {
        return EntityState(id, EntityKind.Light, id, state, brightness)
    }
}
