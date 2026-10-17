package de.tillmaessen.fernanzeiger.assistant

import de.tillmaessen.fernanzeiger.Motion
import de.tillmaessen.fernanzeiger.PanelGrid
import de.tillmaessen.fernanzeiger.PanelHit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.security.MessageDigest
import kotlin.math.min

class MotionLoaderTest {
    @Test
    fun bundledFileIsThePinnedAsset() {
        val bytes = File(motionPath()).readBytes()
        val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
        val hex = digest.joinToString("") { "%02x".format(it) }
        assertEquals("6a4c24c5e0d8414603aba3864623f680a7e7fb5075164cee232e304e9d2aaf7a", hex)
    }

    @Test
    fun parsesTheBundledRig() {
        val doc = loadBundled()
        assertFalse(doc.recovered)
        assertEquals(1, doc.version)
        assertEquals("pill", doc.eye.shape)
        assertEquals(34f, doc.eye.w, 0.001f)
        assertEquals(95f, doc.eye.h, 0.001f)
        assertEquals(1f, doc.eye.fill, 0.001f)
        assertEquals("bottom", doc.eye.fillFrom)
        assertEquals(0.5f, doc.pair.pairX, 0.001f)
        assertEquals(0.56f, doc.pair.pairY, 0.001f)
        assertEquals(0.5f, doc.pair.spacing, 0.001f)
        assertEquals(12f, doc.pair.wanderSpeed, 0.001f)
        assertEquals(2.8f, doc.ratioDefault, 0.001f)
        assertEquals(3.2f, doc.ratioExaggerated, 0.001f)
        assertTrue(doc.exaggeratedFor.contains("alarm"))
        assertEquals(19f, doc.sizes.getValue("2x1").w, 0.001f)
        assertEquals(53f, doc.sizes.getValue("2x1").h, 0.001f)
        assertEquals("#b8322a", doc.tile("critical").nightBg)
        assertEquals("#a99e84", doc.tile("offline").dayEyes)
        assertEquals(24, doc.presets.size)
        assertEquals(0.12f, doc.presets.getValue("schlaeft").left.fill!!, 0.001f)
        assertEquals("sleep", doc.presets.getValue("schlaeft").tile)
        assertEquals(0.78f, doc.presets.getValue("schlaeft").pair.pairY!!, 0.001f)
        assertEquals(-22f, doc.presets.getValue("traurig").right.fillCut!!, 0.001f)
        assertEquals(null, doc.presets.getValue("traurig").left.outline)
        assertEquals(89.2f, doc.presets.getValue("wach_neutral").right.h!!, 0.001f)
        assertEquals("spring", doc.defaultTransition.type)
        assertEquals(220f, doc.defaultTransition.stiffness, 0.001f)
        assertEquals(22f, doc.defaultTransition.damping, 0.001f)
        assertEquals(180f, doc.transition("offsetX", null).stiffness, 0.001f)
        assertEquals(220L, doc.transition("fill", null).durationMs)
        assertEquals("linear", doc.transition("fill", null).easing)
        assertEquals(1200L, doc.transition("fill", "schlaeft").durationMs)
        assertEquals(500f, doc.transition("h", "ueberrascht").stiffness, 0.001f)
        assertEquals(14f, doc.transition("h", "ueberrascht").damping, 0.001f)
        assertEquals(0.2f, doc.shapeTransition().viaSquashY, 0.001f)
        assertEquals(80L, doc.shapeTransition().halfMs)
        assertEquals(3000L, doc.blink.intervalMinMs)
        assertEquals(7000L, doc.blink.intervalMaxMs)
        assertEquals(0.15f, doc.blink.doubleChance, 0.001f)
        assertEquals(10f, doc.saccade.amplitudeX, 0.001f)
        assertEquals(6f, doc.saccade.rotationDeg, 0.001f)
        assertEquals(1f, doc.breath.from, 0.001f)
        assertEquals(0.97f, doc.breath.to, 0.001f)
        assertEquals(4000L, doc.breath.periodMs)
        assertEquals(30, doc.fps.loops)
        assertEquals(60, doc.fps.gestures)
        assertEquals(8, doc.sequences.size)
        assertTrue(doc.sequences.getValue("think_loop").loop)
        assertEquals(1200L, doc.sequences.getValue("think_loop").periodMs)
        assertEquals(10000L, doc.sequences.getValue("alarm").maxMs)
        assertEquals("alarm", doc.sequences.getValue("alarm").preset)
        assertFalse(doc.sequences.getValue("blink").loop)
        assertEquals(4, doc.sequences.getValue("blink").keys.size)
    }

    @Test
    fun missingAndInvalidFieldsUseRigDefaults() {
        val doc = MotionLoader.parse(
            """
            {"rig":{"eye":{"w":"wide","h":40,"shape":"blob","fill":2.5},
            "pair":{"pairY":0.4},"tileStates":{"default":{"dayBg":"red","dayEyes":"#ffffff"}}},
            "presets":{"ok":{"left":{"fill":0.25,"shape":"oval"},"right":[]}}}
            """.trimIndent(),
        )
        assertFalse(doc.recovered)
        assertEquals(34f, doc.eye.w, 0.001f)
        assertEquals(40f, doc.eye.h, 0.001f)
        assertEquals("pill", doc.eye.shape)
        assertEquals(2.5f, doc.eye.fill, 0.001f)
        assertEquals(0.4f, doc.pair.pairY, 0.001f)
        assertEquals(0.5f, doc.pair.pairX, 0.001f)
        assertEquals("#f6efd3", doc.tile("default").dayBg)
        assertEquals("#ffffff", doc.tile("default").dayEyes)
        assertEquals("#12151c", doc.tile("default").nightEyes)
        assertEquals(0.25f, doc.presets.getValue("ok").left.fill!!, 0.001f)
        assertEquals("oval", doc.presets.getValue("ok").left.shape)
        assertEquals(null, doc.presets.getValue("ok").right.fill)
        assertEquals(220f, doc.defaultTransition.stiffness, 0.001f)
        assertEquals(180f, doc.transition("offsetX", null).stiffness, 0.001f)
    }

    @Test
    fun invalidDocumentFallsBackToTheWholeRig() {
        val doc = MotionLoader.parse("{")
        assertTrue(doc.recovered)
        assertEquals(34f, doc.eye.w, 0.001f)
        assertEquals(95f, doc.eye.h, 0.001f)
        assertEquals("pill", doc.eye.shape)
        assertTrue(doc.presets.isEmpty())
        assertEquals("#f6efd3", doc.tile("default").dayBg)
    }

    @Test
    fun emptyTextFallsBack() {
        val doc = MotionLoader.parse("   ")
        assertTrue(doc.recovered)
        assertEquals(1f, doc.eye.fill, 0.001f)
    }

    @Test
    fun hexColors() {
        assertEquals(0xFFFFB249.toInt(), hexToArgb("#ffb249"))
        assertEquals(0xFF12151C.toInt(), hexToArgb("#12151c"))
        assertEquals(0x80FFB249.toInt(), hexToArgb("#80ffb249"))
        assertEquals(7, hexToArgb("red", 7))
        assertEquals(7, hexToArgb("#abc", 7))
        assertEquals(7, hexToArgb("#gg0000", 7))
    }
}

class MotionInterpTest {
    @Test
    fun cubicBezierMatchesThePanelEase() {
        val ease = CubicBezier.parse("cubic-bezier(0.2, 0, 0, 1)")
        requireNotNull(ease)
        assertEquals(0f, ease.ease(0f), 0.0001f)
        assertEquals(1f, ease.ease(1f), 0.0001f)
        assertEquals(Motion.ease(0.25f), ease.ease(0.25f), 0.01f)
        assertEquals(Motion.ease(0.5f), ease.ease(0.5f), 0.01f)
        assertEquals(Motion.ease(0.75f), ease.ease(0.75f), 0.01f)
        assertEquals(0.5f, Easing.parse("linear").ease(0.5f), 0.0001f)
        assertEquals(0f, Easing.parse("step").ease(0.5f), 0.0001f)
        assertEquals(1f, Easing.parse("step").ease(1f), 0.0001f)
        assertEquals(0.4f, Easing.parse("nope").ease(0.4f), 0.0001f)
    }

    @Test
    fun springKeepsVelocityWhenTheTargetChanges() {
        val channel = FloatChannel(0f)
        val spring = TransitionSpec(type = "spring", stiffness = 220f, damping = 22f)
        channel.retarget(10f, spring, 0L)
        channel.integrate(1f / 60f)
        assertTrue(channel.value > 0f)
        assertTrue(channel.velocity > 0f)
        val mid = channel.value
        val velocity = channel.velocity
        channel.retarget(-5f, spring, 16L)
        assertEquals(mid, channel.value, 0.0001f)
        assertEquals(velocity, channel.velocity, 0.0001f)
        assertEquals(-5f, channel.target, 0.0001f)
        repeat(400) { channel.integrate(1f / 60f) }
        assertEquals(-5f, channel.value, 0.05f)
        assertTrue(channel.settled())
    }

    @Test
    fun tweenRetargetsFromTheCurrentValue() {
        val channel = FloatChannel(0f)
        val tween = TransitionSpec(type = "tween", durationMs = 1000L, easing = "linear", ease = Easing.linear)
        channel.retarget(10f, tween, 0L)
        channel.sync(500L)
        assertEquals(5f, channel.value, 0.01f)
        channel.retarget(0f, tween, 500L)
        assertEquals(5f, channel.value, 0.01f)
        channel.sync(1000L)
        assertEquals(2.5f, channel.value, 0.01f)
        channel.sync(1500L)
        assertEquals(0f, channel.value, 0.01f)
        assertFalse(channel.tweenActive)
    }

    @Test
    fun zeroDurationTweenSnaps() {
        val channel = FloatChannel(1f)
        val step = TransitionSpec(type = "tween", durationMs = 0L, easing = "step", ease = Easing.step)
        channel.retarget(4f, step, 10L)
        assertEquals(4f, channel.value, 0.0001f)
        assertFalse(channel.tweenActive)
    }

    @Test
    fun bezierTweenIsNotLinear() {
        val channel = FloatChannel(0f)
        val easing = Easing.parse("cubic-bezier(0.2,0,0,1)")
        val tween = TransitionSpec(type = "tween", durationMs = 1000L, easing = "cubic-bezier(0.2,0,0,1)", ease = easing)
        channel.retarget(1f, tween, 0L)
        channel.sync(500L)
        assertNotEquals(0.5f, channel.value, 0.02f)
        assertEquals(easing.ease(0.5f), channel.value, 0.001f)
    }

    @Test
    fun blinkCurveClosesHoldsAndOpens() {
        assertEquals(1f, BlinkCurve.sample(0, 60, 40, 80, 0.15f), 0.001f)
        assertEquals(0.15f, BlinkCurve.sample(60, 60, 40, 80, 0.15f), 0.001f)
        assertEquals(0.15f, BlinkCurve.sample(100, 60, 40, 80, 0.15f), 0.001f)
        assertEquals(0.575f, BlinkCurve.sample(140, 60, 40, 80, 0.15f), 0.001f)
        assertEquals(1f, BlinkCurve.sample(180, 60, 40, 80, 0.15f), 0.001f)
        assertEquals(0f, BlinkCurve.sample(60, 60, 40, 80, 0f), 0.001f)
    }

    @Test
    fun shapeSwapExchangesAtTheBottomAndRetargets() {
        val swap = ShapeSwap("pill")
        swap.request("half", 0L, 0.2f, 80L)
        swap.step(0L)
        assertEquals("pill", swap.shape)
        assertEquals(1f, swap.scale, 0.001f)
        swap.step(79L)
        assertEquals("pill", swap.shape)
        assertTrue(swap.scale < 0.4f)
        swap.request("circle", 79L, 0.2f, 80L)
        swap.step(80L)
        assertEquals("circle", swap.shape)
        assertEquals(0.2f, swap.scale, 0.02f)
        swap.step(160L)
        assertEquals(1f, swap.scale, 0.02f)
        assertFalse(swap.active)
        assertEquals("circle", swap.shape)
    }

    @Test
    fun wanderGapUsesMovePauseAndRetarget() {
        assertEquals(7000L, WanderMath.gap(4000L, 3000L, 6000L))
        assertEquals(8000L, WanderMath.gap(3000L, 2000L, 8000L))
        assertEquals(14000L, WanderMath.moveMs(0.5f, 0f, 336f, 336f, 12f))
    }

    @Test
    fun fillEdgeIsRoundedAndClipped() {
        assertEquals(4.5f, EyeGeometry.fillRadius(6f, 20f, 34f, 10f), 0.001f)
        assertEquals(0.22f * 34f, EyeGeometry.fillRadius(0f, 34f, 34f, 40f), 0.001f)
        val xs = floatArrayOf(-1f, 1f, 1f, -1f)
        val ys = floatArrayOf(-1f, -1f, 1f, 1f)
        val outX = FloatArray(8)
        val outY = FloatArray(8)
        val n = EyeGeometry.clip(xs, ys, 4, 0f, 1f, 0f, outX, outY)
        assertEquals(4, n)
        for (i in 0 until n) {
            assertTrue(outY[i] >= -0.001f)
        }
    }

    @Test
    fun pillSamplesAStadiumInBothOrientations() {
        val xs = FloatArray(EyeGeometry.CAPACITY)
        val ys = FloatArray(EyeGeometry.CAPACITY)
        val tall = EyeGeometry.sample("pill", 34f, 95f, 1f, xs, ys)
        var minY = Float.MAX_VALUE
        var maxY = -Float.MAX_VALUE
        var minX = Float.MAX_VALUE
        var maxX = -Float.MAX_VALUE
        for (i in 0 until tall) {
            minY = min(minY, ys[i])
            maxY = kotlin.math.max(maxY, ys[i])
            minX = min(minX, xs[i])
            maxX = kotlin.math.max(maxX, xs[i])
        }
        assertEquals(-47.5f, minY, 0.8f)
        assertEquals(47.5f, maxY, 0.8f)
        assertEquals(-17f, minX, 0.8f)
        assertEquals(17f, maxX, 0.8f)
        val wide = EyeGeometry.sample("pill", 57.8f, 17f, 1f, xs, ys)
        minX = Float.MAX_VALUE
        maxX = -Float.MAX_VALUE
        minY = Float.MAX_VALUE
        maxY = -Float.MAX_VALUE
        for (i in 0 until wide) {
            minX = min(minX, xs[i])
            maxX = kotlin.math.max(maxX, xs[i])
            minY = min(minY, ys[i])
            maxY = kotlin.math.max(maxY, ys[i])
        }
        assertEquals(28.9f, maxX, 0.8f)
        assertEquals(-28.9f, minX, 0.8f)
        assertEquals(8.5f, maxY, 0.8f)
        assertTrue(maxX > maxY)
    }

    @Test
    fun tileBucketsFollowThePanelSpans() {
        assertEquals("2x2", TileMetrics.bucket(368, 368, 1f))
        assertEquals("2x1", TileMetrics.bucket(368, 176, 1f))
        assertEquals("2x2", TileMetrics.bucket(752, 368, 1f))
        assertEquals("fullscreen", TileMetrics.bucket(1280, 800, 1f))
    }
}

class RigRuntimeTest {
    @Test
    fun neutralPoseSnapsUnevenPills() {
        val rig = runtime()
        rig.start(0L)
        assertEquals("wach_neutral", rig.activePreset)
        assertEquals(95f, rig.left.h.value, 0.01f)
        assertEquals(89.2f, rig.right.h.value, 0.01f)
        assertEquals("pill", rig.left.swap.shape)
        assertEquals("default", rig.tileState)
    }

    @Test
    fun laughSwapsThroughASquash() {
        val rig = runtime()
        rig.start(0L)
        rig.applyPreset("lacht", 0L)
        rig.advanceTo(79L)
        assertEquals("pill", rig.left.swap.shape)
        assertTrue(rig.left.swap.scale < 0.35f)
        rig.advanceTo(80L)
        assertEquals("half", rig.left.swap.shape)
        assertEquals(0.2f, rig.left.swap.scale, 0.03f)
        rig.advanceTo(160L)
        assertEquals("half", rig.left.swap.shape)
        assertEquals(1f, rig.left.swap.scale, 0.03f)
        assertFalse(rig.left.swap.active)
    }

    @Test
    fun sleepUsesTheSlowFillAndSinks() {
        val rig = runtime()
        rig.start(0L)
        rig.applyPreset("schlaeft", 0L)
        assertEquals("sleep", rig.tileState)
        assertEquals(0.12f, rig.left.fill.target, 0.001f)
        assertEquals(0.78f, rig.pairY.target, 0.001f)
        assertTrue(rig.lockPair)
        rig.advanceTo(1200L)
        assertEquals(0.12f, rig.left.fill.value, 0.02f)
        assertEquals(0.78f, rig.pairY.value, 0.02f)
    }

    @Test
    fun lookAroundTurnsBothEyesTheSameWay() {
        val rig = runtime()
        rig.start(0L)
        rig.playSequence("look_around", 0L)
        rig.advanceTo(300L)
        assertEquals(-16f, rig.left.offsetX.target, 0.001f)
        assertEquals(-16f, rig.right.offsetX.target, 0.001f)
        assertEquals(-8f, rig.left.rotation.target, 0.001f)
        assertEquals(-8f, rig.right.rotation.target, 0.001f)
    }

    @Test
    fun sharedRotationMirrorsTheRightEye() {
        val doc = AssistantMotion(
            sequences = mapOf(
                "spin" to SequenceSpec(
                    keys = listOf(Keyframe(tMs = 0L, params = mapOf("rotation" to 10f))),
                ),
            ),
        )
        val rig = RigRuntime(doc, seed = 1L)
        rig.start(0L)
        rig.playSequence("spin", 0L)
        assertEquals(10f, rig.left.rotation.target, 0.001f)
        assertEquals(-10f, rig.right.rotation.target, 0.001f)
    }

    @Test
    fun thinkLoopRetargetsFillMidCycle() {
        val rig = runtime()
        rig.start(0L)
        rig.playSequence("think_loop", 0L)
        assertEquals(0.55f, rig.left.fill.target, 0.001f)
        assertEquals(-8f, rig.right.offsetY.target, 0.001f)
        rig.advanceTo(220L)
        assertEquals(0.55f, rig.left.fill.value, 0.03f)
        rig.advanceTo(600L)
        assertEquals(0.7f, rig.left.fill.target, 0.001f)
        rig.advanceTo(820L)
        assertEquals(0.7f, rig.left.fill.value, 0.03f)
    }

    @Test
    fun nightBreathReplacesIdleGestures() {
        val rig = runtime()
        rig.start(0L)
        rig.night = true
        assertEquals(1f, rig.breathScale(0L), 0.001f)
        assertEquals(0.97f, rig.breathScale(2000L), 0.001f)
        assertEquals(1f, rig.breathScale(4000L), 0.02f)
        assertTrue(rig.needsFrames(0L))
        assertFalse(rig.gesture(0L))
        assertEquals(33L, rig.frameIntervalMs(0L))
    }

    @Test
    fun blinkIsAGestureAtSixtyFps() {
        val doc = AssistantMotion(
            blink = BlinkSpec(
                intervalMinMs = 0L,
                intervalMaxMs = 0L,
                closeMs = 60L,
                holdMs = 40L,
                openMs = 80L,
            ),
        )
        val rig = RigRuntime(doc, seed = 1L)
        rig.start(0L)
        rig.step(0L)
        assertTrue(rig.blink.active)
        assertTrue(rig.gesture(0L))
        assertEquals(16L, rig.frameIntervalMs(0L))
        rig.step(60L)
        assertEquals(0.15f, rig.blink.scale, 0.02f)
        assertEquals(0f, rig.blink.fill, 0.02f)
        assertEquals("top", rig.fillFromOf(rig.left))
        rig.step(180L)
        assertFalse(rig.blink.active)
        assertEquals(1f, rig.blink.scale, 0.001f)
    }

    @Test
    fun sliderMirrorsCutAndDoesNotMorphShape() {
        val rig = runtime()
        rig.start(0L)
        rig.setRigParam("fillCut", 22f, 0L)
        assertEquals(22f, rig.left.fillCut.target, 0.001f)
        assertEquals(-22f, rig.right.fillCut.target, 0.001f)
        rig.setShape("tri", 0L)
        assertEquals("pill", rig.left.swap.shape)
        assertEquals("tri", rig.left.swap.pending)
        rig.advanceTo(160L)
        assertEquals("tri", rig.left.swap.shape)
        assertEquals("tri", rig.right.swap.shape)
    }
}

class FramePaceTest {
    @Test
    fun animatingTakesTheNextVsyncAndIdleSleeps() {
        assertEquals(0L, FramePace.delayMs(animating = true, now = 1_000L, deadline = 5_000L))
        assertEquals(4_000L, FramePace.delayMs(animating = false, now = 1_000L, deadline = 5_000L))
        assertEquals(10_000L, FramePace.delayMs(animating = false, now = 1_000L, deadline = Long.MAX_VALUE))
    }
}

class AssistantHitTest {
    @Test
    fun linkDotStripSitsAboveTheRailIcons() {
        assertTrue(PanelHit.assistantDebugStrip(PanelGrid.RAIL_W / 2f, 12f))
        assertFalse(PanelHit.assistantDebugStrip(PanelGrid.RAIL_W / 2f, PanelGrid.RAIL_PAD_Y.toFloat()))
        assertFalse(PanelHit.assistantDebugStrip(PanelGrid.RAIL_W.toFloat(), 12f))
    }

    @Test
    fun assistantAndHabitatAreTiles() {
        assertTrue(PanelHit.opensAssistant("assistant"))
        assertTrue(PanelHit.opensAssistant("habitat"))
        assertFalse(PanelHit.opensAssistant("clock"))
        assertFalse(PanelHit.opensDetails("assistant"))
    }
}

private fun motionPath(): String {
    return System.getProperty("fernanzeiger.motion")
        ?: error("fernanzeiger.motion is not set")
}

private fun loadBundled(): AssistantMotion = MotionLoader.parse(File(motionPath()).readText())

private fun runtime(): RigRuntime = RigRuntime(loadBundled(), seed = 1L)
