package de.tillmaessen.fernanzeiger

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class IconPathTest {
    @Test
    fun linesAndImplicitPairsAreAbsolute() {
        val ops = IconPath.parse("M10 10 h-5 v5")
        assertEquals(Op.Move(10f, 10f), ops[0])
        assertEquals(Op.Line(5f, 10f), ops[1])
        assertEquals(Op.Line(5f, 15f), ops[2])
        val pair = IconPath.parse("M1 2 3 4")
        assertEquals(Op.Move(1f, 2f), pair[0])
        assertEquals(Op.Line(3f, 4f), pair[1])
    }

    @Test
    fun everyBundledIconStaysInTheViewBox() {
        for ((name, icon) in Icons.byName) {
            assertTrue(name, icon.ops.isNotEmpty())
            for (op in icon.ops) {
                for ((x, y) in points(op)) {
                    assertTrue("$name $x,$y", x in -2f..26f && y in -2f..26f)
                }
            }
        }
    }

    @Test
    fun anArcEndsOnItsTarget() {
        val ops = IconPath.parse("M10 10 A6 6 0 0 0 6 8")
        val last = ops.last() as Op.Cubic
        assertEquals(6f, last.x)
        assertEquals(8f, last.y)
    }

    private fun points(op: Op): List<Pair<Float, Float>> {
        return when (op) {
            is Op.Move -> listOf(op.x to op.y)
            is Op.Line -> listOf(op.x to op.y)
            is Op.Cubic -> listOf(op.c1x to op.c1y, op.c2x to op.c2y, op.x to op.y)
            Op.Close -> emptyList()
        }
    }
}
