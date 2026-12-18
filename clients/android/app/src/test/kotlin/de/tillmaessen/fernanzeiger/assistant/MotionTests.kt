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
        assertEquals("5c0e48dcfc669eb4449e208f648faa2ce9bbef314f020f80954b9a3c2e2cbfad", hex)
    }

    @Test
    fun parsesTheBundledRig() {
        val doc = loadBundled()
        assertFalse(doc.recovered)
        assertEquals(6, doc.version)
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
        assertEquals(1f, doc.presets.getValue("schlaeft").left.fill!!, 0.001f)
        assertEquals(0.12f, doc.presets.getValue("schlaeft").left.squashY!!, 0.001f)
        assertEquals("sleep", doc.presets.getValue("schlaeft").tile)
        assertEquals(0.2f, doc.presets.getValue("schlaeft").pair.pairY!!, 0.001f)
        assertEquals(-22f, doc.presets.getValue("traurig").right.fillCut!!, 0.001f)
        assertEquals(null, doc.presets.getValue("traurig").left.outline)
        assertEquals(0f, doc.eye.outline, 0.001f)
        assertEquals(0f, doc.presets.getValue("denkt_laedt").left.outline!!, 0.001f)
        assertEquals(0f, doc.presets.getValue("wartet_auf_antwort").left.outline!!, 0.001f)
        assertEquals(0f, doc.presets.getValue("wartet_auf_antwort").right.outline!!, 0.001f)
        assertEquals("top", doc.presets.getValue("wartet_auf_antwort").left.fillFrom)
        assertEquals(0.55f, doc.presets.getValue("denkt_laedt").left.fill!!, 0.001f)
        assertFalse(doc.paramTransitions.containsKey("outline"))
        assertEquals("spring", doc.transition("outline", null).type)
        assertEquals(220f, doc.transition("outline", null).stiffness, 0.001f)
        for ((name, preset) in doc.presets) {
            val left = preset.left.outline
            val right = preset.right.outline
            if (left != null) {
                assertEquals("$name left", 0f, left, 0.001f)
            }
            if (right != null) {
                assertEquals("$name right", 0f, right, 0.001f)
            }
        }
        assertEquals(89.2f, doc.presets.getValue("wach_neutral").right.h!!, 0.001f)
        assertEquals("spring", doc.defaultTransition.type)
        assertEquals(220f, doc.defaultTransition.stiffness, 0.001f)
        assertEquals(22f, doc.defaultTransition.damping, 0.001f)
        assertEquals(200f, doc.transition("offsetX", null).stiffness, 0.001f)
        assertEquals(16f, doc.transition("offsetX", null).damping, 0.001f)
        assertEquals(240L, doc.transition("fill", null).durationMs)
        assertEquals("cubic-bezier(0.45,0,0.55,1)", doc.transition("fill", null).easing)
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
        assertEquals("small", doc.presets.getValue("wach_neutral").clockMode)
        assertEquals("large", doc.presets.getValue("schlaeft").clockMode)
        assertEquals("hidden", doc.presets.getValue("alarm").clockMode)
        assertEquals(24f, doc.habitat.anchorX, 0.001f)
        assertEquals(344f, doc.habitat.anchorY, 0.001f)
        assertEquals(40f, doc.habitat.basePx, 0.001f)
        assertEquals(1f, doc.habitat.layout("small").clockScale, 0.001f)
        assertEquals(4f, doc.habitat.layout("large").clockScale, 0.001f)
        assertEquals(0f, doc.habitat.layout("hidden").clockScale, 0.001f)
        assertEquals(180L, doc.clockMoves.getValue("small->hidden").scale.durationMs)
        assertEquals(3, doc.sleepZz.count)
        assertEquals(800L, doc.sleepZz.staggerMs)
        assertEquals(96f, doc.sleepZz.driftDx, 0.001f)
        assertEquals(-64f, doc.sleepZz.riseDy, 0.001f)
        assertEquals(18f, doc.sleepZz.sizeFrom, 0.001f)
        assertEquals(28f, doc.sleepZz.sizeTo, 0.001f)
        assertEquals(60L, doc.minPoseHoldMs)
        assertEquals(11, doc.sequences.size)
        assertTrue(doc.sequences.containsKey("sleep_close"))
        assertTrue(doc.sequences.getValue("think_loop").loop)
        assertEquals(1200L, doc.sequences.getValue("think_loop").periodMs)
        assertEquals(10000L, doc.sequences.getValue("alarm").maxMs)
        assertEquals("alarm", doc.sequences.getValue("alarm").preset)
        assertFalse(doc.sequences.getValue("blink").loop)
        assertEquals(5, doc.sequences.getValue("blink").keys.size)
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
    fun messagingSectionDoesNotChangeTheRig() {
        val doc = MotionLoader.parse(
            """{"version":3,"messaging":{"queue":{"oneAtATime":true}},"presets":{"ok":{"clockMode":"small"}}}""",
        )
        assertFalse(doc.recovered)
        assertEquals("small", doc.presets.getValue("ok").clockMode)
        assertEquals(3, doc.version)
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
        assertEquals(0, hexToArgb("#00000000"))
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
        assertEquals(0.22f, EyeGeometry.FILL_WIDTH_FACTOR, 0.0001f)
        assertEquals(0.45f, EyeGeometry.FILL_HEIGHT_FACTOR, 0.0001f)
        // Denkt's left eye: 0.22·w is the tighter cap.
        assertEquals(0.22f * 27.2f, EyeGeometry.fillRadius(27.2f, 0.55f * 74.8f), 0.001f)
        // A short fill: 0.45·fillHeight wins.
        assertEquals(0.45f * 8f, EyeGeometry.fillRadius(34f, 8f), 0.001f)
        assertEquals(0.22f * 34f, EyeGeometry.fillRadius(34f, 95f), 0.001f)
        assertEquals(0f, EyeGeometry.fillRadius(34f, 0f), 0.001f)
        assertEquals(0f, EyeGeometry.fillRadius(0f, 10f), 0.001f)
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
    fun partialFillStaysInsideTheFilledPart() {
        val xs = FloatArray(EyeGeometry.CAPACITY)
        val ys = FloatArray(EyeGeometry.CAPACITY)
        val outX = FloatArray(EyeGeometry.CAPACITY + 8)
        val outY = FloatArray(EyeGeometry.CAPACITY + 8)
        val w = 27.2f
        val h = 74.8f
        val fill = 0.55f
        val round = EyeGeometry.fillRadius(w, fill * h)
        val n = EyeGeometry.clipRoundedFill("pill", w, h, 1f, fill, 0f, false, round, xs, ys, outX, outY)
        assertTrue(n > 2)
        var minY = Float.MAX_VALUE
        for (i in 0 until n) {
            minY = min(minY, outY[i])
        }
        // The stroke grows by r. That edge still stays clear of the silhouette top.
        assertTrue(minY - round > -h / 2f + h * 0.2f)
        val waitW = 34f
        val waitH = 95f
        val waitN = EyeGeometry.clipRoundedFill(
            "pill", waitW, waitH, 1f, 0.5f, 0f, true, EyeGeometry.fillRadius(waitW, 0.5f * waitH),
            xs, ys, outX, outY,
        )
        assertTrue(waitN > 2)
        var maxY = -Float.MAX_VALUE
        for (i in 0 until waitN) {
            maxY = kotlin.math.max(maxY, outY[i])
        }
        val waitRound = EyeGeometry.fillRadius(waitW, 0.5f * waitH)
        assertTrue(maxY + waitRound < waitH / 2f - waitH * 0.2f)
    }

    @Test
    fun sleepSlitIsAStraightBar() {
        val out = FloatArray(3)
        EyeGeometry.slitSize(34f, 95f, 1.35f, 0.12f, out)
        assertEquals(34f * 1.35f, out[0], 0.001f)
        assertEquals(95f * 0.12f, out[1], 0.001f)
        assertEquals(out[1] / 2f, out[2], 0.001f)
        assertTrue(out[1] < out[0])
        assertTrue(out[1] < 95f * EyeGeometry.SLIT_SQUASH)
        EyeGeometry.slitSize(34f, 95f, 1f, 0.01f, out)
        assertEquals(2f, out[1], 0.001f)
    }

    @Test
    fun passesHaveNoOutline() {
        assertEquals(EyePass.SLIT, EyeDraw.pass("pill", 0.12f, 1f, 0f))
        assertEquals(EyePass.SLIT, EyeDraw.pass("oval", 0.599f, 0.35f, 0f))
        assertEquals(EyePass.SOLID, EyeDraw.pass("pill", 0.6f, 1f, 0f))
        assertEquals(EyePass.ROUNDED_FILL, EyeDraw.pass("pill", 1f, 0.55f, 0f))
        assertEquals(EyePass.ROUNDED_FILL, EyeDraw.pass("pill", 1f, 0.5f, 0f))
        assertEquals(EyePass.ROUNDED_FILL, EyeDraw.pass("pill", 1f, 1f, 22f))
        assertEquals(EyePass.CRESCENT, EyeDraw.pass("crescent", 0.2f, 1f, 0f))
        assertEquals(EyePass.SOLID, EyeDraw.pass("half", 0.2f, 1f, 0f))
        assertEquals(EyePass.NONE, EyeDraw.pass("pill", 1f, 0f, 0f))
        assertFalse(EyePass.entries.any { it.name == "OUTLINE" })
    }

    @Test
    fun authoredOutlineIsNotAChannelOrATween() {
        val doc = MotionLoader.parse(
            """
            {"transitions":{"params":{"outline":{"type":"tween","durationMs":150,"easing":"linear"},
            "fill":{"type":"tween","durationMs":10,"easing":"linear"}},
            "presets":{"ghost":{"outline":{"type":"tween","durationMs":90,"easing":"linear"}}}},
            "presets":{"ghost":{"left":{"outline":6,"fill":0.4}}}}
            """.trimIndent(),
        )
        assertFalse(doc.paramTransitions.containsKey("outline"))
        assertFalse(doc.presetTransitions["ghost"]?.containsKey("outline") == true)
        assertEquals(10L, doc.transition("fill", null).durationMs)
        assertEquals(6f, doc.presets.getValue("ghost").left.outline!!, 0.001f)
        val rig = RigRuntime(doc, seed = 1L)
        rig.blinkEnabled = false
        rig.start(0L)
        rig.applyPreset("ghost", 0L)
        rig.advanceTo(50L)
        assertEquals(null, rig.left.channel("outline"))
        assertEquals(0.4f, rig.left.fill.value, 0.05f)
        assertEquals(
            EyePass.ROUNDED_FILL,
            EyeDraw.pass(rig.left.swap.shape, rig.squashY(rig.left, 50L), rig.fillOf(rig.left), rig.left.fillCut.value),
        )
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
        assertEquals("4x2", TileMetrics.bucket(752, 368, 1f))
        assertEquals("6x2", TileMetrics.bucket(1136, 368, 1f))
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
        assertEquals(0.12f, rig.left.squashY.target, 0.001f)
        assertEquals(0.2f, rig.pairY.target, 0.001f)
        assertEquals("large", rig.clockLayout())
        assertEquals(4f, rig.clock.scale.target, 0.001f)
        assertTrue(rig.zzSince >= 0L)
        assertTrue(rig.lockPair)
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
        rig.advanceTo(240L)
        assertEquals(0.55f, rig.left.fill.value, 0.03f)
        rig.advanceTo(600L)
        assertEquals(0.7f, rig.left.fill.target, 0.001f)
        rig.advanceTo(840L)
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
        rig.step(119L)
        assertEquals(0.15f, rig.blink.scale, 0.02f)
        rig.step(200L)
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

    @Test
    fun unknownPresetIsIgnored() {
        val rig = runtime()
        rig.start(0L)
        rig.applyPreset("not-a-preset", 0L)
        assertEquals("wach_neutral", rig.activePreset)
    }

    @Test
    fun lookAtClampsAndLocksThePair() {
        val rig = runtime()
        rig.start(0L)
        rig.lookAt(1.4f, -0.2f, 0L)
        assertEquals(1f, rig.pairX.target, 0.001f)
        assertEquals(0f, rig.pairY.target, 0.001f)
        assertTrue(rig.lockPair)
    }

    @Test
    fun clockHidesIn180msBeforeABubble() {
        val rig = runtime()
        rig.start(0L)
        assertEquals("small", rig.clockLayout())
        assertEquals(1f, rig.clock.scale.value, 0.01f)
        rig.playSequence("message", 0L)
        assertEquals("hidden", rig.clockLayout())
        assertEquals(0f, rig.clock.scale.target, 0.001f)
        rig.advanceTo(179L)
        assertTrue(rig.clock.scale.value > 0.02f)
        rig.advanceTo(180L)
        assertEquals(0f, rig.clock.scale.value, 0.05f)
        rig.advanceTo(200L)
        assertEquals(0.08f, rig.pairX.target, 0.02f)
        assertEquals(0.7f, rig.pairScale.target, 0.02f)
    }

    @Test
    fun fixedSubstepWaitsForOneHundredTwentieth() {
        val rig = RigRuntime(AssistantMotion(), seed = 1L)
        rig.start(0L)
        rig.setRigParam("offsetX", 20f, 0L)
        rig.step(8L)
        assertEquals(0f, rig.left.offsetX.value, 0.0001f)
        rig.step(9L)
        assertTrue(rig.left.offsetX.value > 0f)
    }

    @Test
    fun sleepCloseTurnsTheZzzOn() {
        val rig = runtime()
        rig.start(0L)
        rig.playSequence("sleep_close", 0L)
        assertEquals("large", rig.clockLayout())
        assertTrue(rig.zzSince < 0L)
        rig.advanceTo(3600L)
        assertTrue(rig.zzSince >= 0L)
        val first = SleepZzMath.frame(rig.doc.sleepZz, rig.zzSince, rig.zzSince, 0)
        requireNotNull(first)
        assertEquals(0f, first.dx, 0.001f)
        assertEquals(0f, first.opacity, 0.001f)
        assertEquals(null, SleepZzMath.frame(rig.doc.sleepZz, rig.zzSince, rig.zzSince, 1))
        val mid = SleepZzMath.frame(rig.doc.sleepZz, rig.zzSince, rig.zzSince + 1200L, 0)
        requireNotNull(mid)
        assertTrue(mid.dx > 0f)
        assertTrue(mid.dy < 0f)
        assertTrue(mid.size in 18f..28f)
        val late = SleepZzMath.frame(rig.doc.sleepZz, rig.zzSince, rig.zzSince + 2200L, 0)
        requireNotNull(late)
        assertTrue(late.opacity < 0.5f)
    }

    @Test
    fun freezeHoldsSleepPoseAndClearsZz() {
        val rig = runtime()
        rig.start(0L)
        rig.night = true
        rig.playSequence("sleep_close", 0L)
        rig.advanceTo(5000L)
        assertTrue(rig.settled())
        assertTrue(rig.zzSince >= 0L)
        assertTrue(rig.needsFrames(5000L)) // night + z would keep drawing until freeze
        rig.setFrozen(true)
        assertTrue(rig.frozen)
        assertTrue(rig.zzSince < 0L)
        assertFalse(rig.needsFrames(5000L))
        assertEquals(1f, rig.breathScale(5100L), 0.001f)
        val pairY = rig.pairY.value
        val clock = rig.clock.scale.value
        rig.step(5200L)
        rig.step(6000L)
        assertEquals(pairY, rig.pairY.value, 0.0001f)
        assertEquals(clock, rig.clock.scale.value, 0.0001f)
        assertEquals("large", rig.clockLayout())
    }
}

class AssistantTapTest {
    @Test
    fun fifthTapInTheWindowGetsAnnoyedThenCalms() {
        val taps = AssistantTaps()
        val presets = setOf("wuetend", "wach_neutral", "freut_sich")
        val sequences = setOf("bounce_happy")
        repeat(4) { index ->
            val reaction = taps.onTap(index * 1000L, presets, sequences)
            assertEquals("bounce_happy", reaction.sequence)
            assertFalse(reaction.annoyed)
        }
        val annoyed = taps.onTap(4_000L, presets, sequences)
        assertTrue(annoyed.annoyed)
        assertEquals("wuetend", annoyed.preset)
        assertEquals(null, taps.onTap(5_000L, presets, sequences).preset)
        assertEquals(null, taps.calmPreset(7_999L, presets))
        assertEquals("wach_neutral", taps.calmPreset(8_000L, presets))
    }

    @Test
    fun tapsOutsideTheWindowDoNotAccumulate() {
        val taps = AssistantTaps(windowMs = 10_000L, annoyAt = 5)
        val presets = setOf("wuetend")
        repeat(4) { taps.onTap(it * 3_000L, presets, emptySet()) }
        val reaction = taps.onTap(13_001L, presets, emptySet())
        assertFalse(reaction.annoyed)
    }
}

class ClockOptionTest {
    @Test
    fun templateAutoFollowsThePresetAndAForceWins() {
        val clock = HabitatClock(loadBundled())
        assertEquals("small", clock.resolve("small", "default"))
        assertEquals("large", clock.resolve("large", "sleep"))
        assertEquals("hidden", clock.resolve("hidden", "critical"))
        clock.setTemplate(ClockOption.SMALL, "hidden", "critical", 0L)
        assertEquals("small", clock.resolve("hidden", "critical"))
        clock.setTemplate(ClockOption.AUTO, "hidden", "critical", 1L)
        assertEquals("hidden", clock.resolve("hidden", "critical"))
        assertEquals(ClockOption.SMALL, ClockOption.parse("small"))
        assertEquals(null, ClockOption.parse("nope"))
        assertEquals(ClockOption.AUTO, ClockOption.parse(null) ?: ClockOption.AUTO)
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
