package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CoverBoardTest {
    @Test
    fun aSnapshotAndADeltaGiveTheMotionAndPosition() {
        val board = CoverBoard()
        board.applySnapshot(listOf(cover("cover.kuche", "open", 70), light("light.kitchen")))
        assertEquals(CoverFace("cover.kuche", CoverMotion.Open, 70), board.faces()["cover.kuche"])
        assertEquals(setOf("cover.kuche"), board.faces().keys)

        board.applyDelta(listOf(cover("cover.kuche", "closing", 60)))
        assertEquals(CoverFace("cover.kuche", CoverMotion.Closing, 60), board.faces()["cover.kuche"])
    }

    @Test
    fun aSnapshotReplacesTheCovers() {
        val board = CoverBoard()
        board.applySnapshot(listOf(cover("cover.kuche", "open", null), cover("cover.esstisch", "closed", 0)))
        board.applySnapshot(listOf(cover("cover.esstisch", "closed", 0)))
        assertEquals(setOf("cover.esstisch"), board.faces().keys)
    }

    @Test
    fun anUnknownHomeAssistantStateIsUnavailable() {
        assertEquals(CoverMotion.Unavailable, CoverBoard.motionOf("unavailable"))
        assertEquals(CoverMotion.Unavailable, CoverBoard.motionOf("unknown"))
        assertEquals(CoverMotion.Opening, CoverBoard.motionOf("opening"))
    }

    @Test
    fun aTapStopsAMovingCoverAndOtherwiseFlipsIt() {
        assertEquals(CoverOp.Stop, CoverBoard.tapOp(face(CoverMotion.Opening)))
        assertEquals(CoverOp.Stop, CoverBoard.tapOp(face(CoverMotion.Closing)))
        assertEquals(CoverOp.Open, CoverBoard.tapOp(face(CoverMotion.Closed)))
        assertEquals(CoverOp.Close, CoverBoard.tapOp(face(CoverMotion.Open)))
        assertNull(CoverBoard.tapOp(face(CoverMotion.Unavailable)))
        assertNull(CoverBoard.tapOp(null))
    }

    @Test
    fun aGroupShowsAMovingCoverFirstThenAnOpenOne() {
        val closed = CoverFace("cover.a", CoverMotion.Closed, 0)
        val open = CoverFace("cover.b", CoverMotion.Open, 100)
        val closing = CoverFace("cover.c", CoverMotion.Closing, 40)
        assertEquals(CoverMotion.Closing, CoverBoard.aggregate(listOf(closed, open, closing))?.motion)
        assertEquals(CoverMotion.Open, CoverBoard.aggregate(listOf(closed, open))?.motion)
        assertEquals(CoverMotion.Closed, CoverBoard.aggregate(listOf(closed, closed))?.motion)
        assertEquals(CoverMotion.Opening, CoverBoard.aggregate(listOf(open, CoverFace("cover.d", CoverMotion.Opening, 10)))?.motion)
    }

    @Test
    fun aGroupIgnoresMissingAndUnavailableCoversAndNeedsOneUsable() {
        val open = CoverFace("cover.b", CoverMotion.Open, 100)
        val gone = CoverFace("cover.x", CoverMotion.Unavailable, null)
        assertEquals(CoverMotion.Open, CoverBoard.aggregate(listOf(null, gone, open))?.motion)
        assertNull(CoverBoard.aggregate(listOf(null, gone)))
        assertNull(CoverBoard.aggregate(emptyList()))
    }

    @Test
    fun onlyASingleCoverKeepsItsPosition() {
        val half = CoverFace("cover.a", CoverMotion.Open, 50)
        assertEquals(50, CoverBoard.aggregate(listOf(half))?.position)
        assertNull(CoverBoard.aggregate(listOf(half, CoverFace("cover.b", CoverMotion.Open, 20)))?.position)
    }

    @Test
    fun aCommandCallsTheCoverServiceWithoutDataAndANewRequestId() {
        val board = CoverBoard()
        val first = board.command(CoverOp.Close, "cover.kuche")
        val second = board.command(CoverOp.Stop, "cover.kuche")
        assertEquals("cover.close_cover", first.service)
        assertEquals("cover.stop_cover", second.service)
        assertEquals("cover.kuche", first.entityId)
        assertEquals("call_service", first.name)
        assertTrue(first.data.isEmpty())
        assertNotEquals(first.requestId, second.requestId)
        assertEquals("cover.open_cover", board.command(CoverOp.Open, "cover.kuche").service)
    }

    private fun face(motion: CoverMotion) = CoverFace("cover.kuche", motion, null)

    private fun cover(id: String, state: String, position: Int?): EntityState {
        return EntityState(id, EntityKind.Cover, id, state, position = position)
    }

    private fun light(id: String): EntityState = EntityState(id, EntityKind.Light, id, "on")
}
