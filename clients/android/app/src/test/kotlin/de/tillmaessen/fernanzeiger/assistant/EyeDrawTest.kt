package de.tillmaessen.fernanzeiger.assistant

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class EyeDrawTest {
    @Test
    fun settledPosesPickTheV6Pass() {
        val idle = pose("wach_neutral")
        assertEquals(EyePass.SOLID, passOf(idle, idle.left, 4_000L))
        assertEquals(EyePass.SOLID, passOf(idle, idle.right, 4_000L))
        assertEquals(0.55f, idle.pairX.value, 0.02f)
        assertEquals(0.45f, idle.pairY.value, 0.02f)
        assertEquals(1f, idle.clock.scale.value, 0.05f)

        val denkt = pose("denkt_laedt")
        assertEquals(0.55f, denkt.left.fill.value, 0.02f)
        assertEquals(EyePass.ROUNDED_FILL, passOf(denkt, denkt.left, 4_000L))
        assertEquals(EyePass.SOLID, passOf(denkt, denkt.right, 4_000L))
        assertEquals(null, denkt.left.channel("outline"))
        assertEquals(0.55f, denkt.pairX.value, 0.02f)
        assertEquals(0.45f, denkt.pairY.value, 0.02f)

        val wartet = pose("wartet_auf_antwort")
        assertEquals("top", wartet.fillFromOf(wartet.left))
        assertEquals(0.5f, wartet.left.fill.value, 0.02f)
        assertEquals(EyePass.ROUNDED_FILL, passOf(wartet, wartet.left, 4_000L))
        assertEquals(EyePass.ROUNDED_FILL, passOf(wartet, wartet.right, 4_000L))
        assertEquals(0.5f, wartet.pairX.value, 0.02f)
        assertEquals(0.5f, wartet.pairY.value, 0.02f)
        assertEquals(0f, wartet.clock.scale.value, 0.05f)

        val sleep = pose("schlaeft")
        assertEquals(0.12f, sleep.left.squashY.value, 0.02f)
        assertTrue(sleep.squashY(sleep.left, 4_000L) < EyeGeometry.SLIT_SQUASH)
        assertEquals(EyePass.SLIT, passOf(sleep, sleep.left, 4_000L))
        assertEquals(EyePass.SLIT, passOf(sleep, sleep.right, 4_000L))
        assertEquals(0.88f, sleep.pairX.value, 0.02f)
        assertEquals(0.2f, sleep.pairY.value, 0.02f)
        assertEquals(0.7f, sleep.pairScale.value, 0.02f)
        assertEquals(4f, sleep.clock.scale.value, 0.05f)
    }

    @Test
    fun nightSleepUsesTransparentCardAndWhiteEyes() {
        val sleep = pose("schlaeft")
        sleep.night = true
        assertEquals("#00000000", sleep.background())
        assertEquals(0, hexToArgb(sleep.background()) ushr 24)
        assertEquals("#ffffff", sleep.eyeColor(sleep.left))
        assertEquals("#ffffff", sleep.eyeColor(sleep.right))
    }
}

private fun pose(name: String): RigRuntime {
    val rig = RigRuntime(MotionLoader.parse(File(motionPath()).readText()), seed = 1L)
    rig.blinkEnabled = false
    rig.saccadeEnabled = false
    rig.wanderEnabled = false
    rig.start(0L)
    if (name != "wach_neutral") {
        rig.applyPreset(name, 0L)
    }
    rig.advanceTo(4_000L)
    return rig
}

private fun motionPath(): String {
    return System.getProperty("fernanzeiger.motion") ?: error("fernanzeiger.motion is not set")
}

private fun passOf(rig: RigRuntime, eye: EyePose, now: Long): EyePass {
    return EyeDraw.pass(eye.swap.shape, rig.squashY(eye, now), rig.fillOf(eye), eye.fillCut.value)
}
