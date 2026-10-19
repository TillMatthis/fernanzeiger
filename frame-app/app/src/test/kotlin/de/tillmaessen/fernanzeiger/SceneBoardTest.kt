package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SceneBoardTest {
    @Test
    fun aTapTurnsTheSceneOn() {
        val board = SceneBoard()
        val command = board.activate("scene.film", 1_000L)
        assertEquals("scene.turn_on", command.service)
        assertEquals("scene.film", command.entityId)
        assertEquals("call_service", command.name)
        assertTrue(command.data.isEmpty())
        assertNotEquals(command.requestId, board.activate("scene.film", 1_000L).requestId)
    }

    @Test
    fun theSceneLightsUpForAMomentAndThenGoesOut() {
        val board = SceneBoard()
        board.activate("scene.film", 1_000L)
        assertEquals(setOf("scene.film"), board.flashing(1_000L))
        assertEquals(setOf("scene.film"), board.flashing(1_000L + SceneBoard.FLASH_MS - 1))
        assertTrue(board.flashing(1_000L + SceneBoard.FLASH_MS).isEmpty())
    }

    @Test
    fun anErrorAckPutsTheHighlightOutAndASuccessAckKeepsIt() {
        val board = SceneBoard()
        val ok = board.activate("scene.film", 0L)
        board.onAck(ok.requestId, ok = true)
        assertEquals(setOf("scene.film"), board.flashing(10L))

        val failed = board.activate("scene.essen", 0L)
        board.onAck(failed.requestId, ok = false)
        assertEquals(setOf("scene.film"), board.flashing(10L))
    }

    @Test
    fun anAckForAnotherRequestChangesNothing() {
        val board = SceneBoard()
        board.activate("scene.film", 0L)
        board.onAck("light-1", ok = false)
        assertEquals(setOf("scene.film"), board.flashing(10L))
    }

    @Test
    fun losingTheLinkClearsTheHighlight() {
        val board = SceneBoard()
        board.activate("scene.film", 0L)
        board.dropPending()
        assertTrue(board.flashing(10L).isEmpty())
    }

    @Test
    fun namesComeFromTheHubAndAreReplacedBySnapshots() {
        val board = SceneBoard()
        board.applySnapshot(listOf(scene("scene.film", "Film"), EntityState("light.a", EntityKind.Light, "A", "on")))
        assertEquals(mapOf("scene.film" to "Film"), board.names())
        board.applyDelta(listOf(scene("scene.essen", "Essen")))
        assertEquals(setOf("scene.film", "scene.essen"), board.names().keys)
        board.applySnapshot(listOf(scene("scene.essen", "Essen")))
        assertEquals(setOf("scene.essen"), board.names().keys)
    }

    @Test
    fun aSceneTheHubHasNotReportedGetsAReadableName() {
        assertEquals("Movie night", SceneBoard.fallbackName("scene.movie_night"))
        assertEquals("Scene morgen", SceneBoard.fallbackName("TODO.scene_morgen"))
    }

    private fun scene(id: String, name: String) = EntityState(id, EntityKind.Scene, name, "unknown")
}
