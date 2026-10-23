package de.tillmaessen.fernanzeiger.assistant

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.File

/**
 * Runs `design/motion/conformance/` against the Android runtime. Every client runs the same files;
 * `design/motion/conformance/README.md` defines the vocabulary.
 */
class MotionConformanceTest {
    private val dir = File(requireNotNull(System.getProperty("fernanzeiger.conformance")) { "fernanzeiger.conformance" })

    private fun read(name: String) = JSONObject(File(dir, name).readText())

    private fun JSONArray.objects(): List<JSONObject> = (0 until length()).map { getJSONObject(it) }

    private fun near(label: String, expected: Double, actual: Float, tol: Double) {
        assertEquals(label, expected, actual.toDouble(), tol)
    }

    @Test
    fun primitives() {
        val cases = read("primitives.json").getJSONArray("cases").objects()
        assertTrue(cases.isNotEmpty())
        for (case in cases) {
            val name = case.getString("name")
            when (val kind = case.getString("kind")) {
                "easing" -> easing(name, case)
                "channel" -> channel(name, case)
                "swap" -> swap(name, case)
                "blink" -> blink(name, case)
                "rng" -> rng(name, case)
                else -> fail("$name: unknown kind $kind")
            }
        }
    }

    private fun easing(name: String, case: JSONObject) {
        val ease = Easing.parse(case.getString("spec"))
        val tol = case.getDouble("tol")
        for (sample in case.getJSONArray("samples").objects()) {
            near("$name @ ${sample.getDouble("t")}", sample.getDouble("v"), ease.ease(sample.getDouble("t").toFloat()), tol)
        }
    }

    private fun transition(spec: JSONObject): TransitionSpec {
        val easing = spec.optString("easing", "linear")
        return TransitionSpec(
            type = spec.getString("type"),
            stiffness = spec.optDouble("stiffness", 220.0).toFloat(),
            damping = spec.optDouble("damping", 22.0).toFloat(),
            durationMs = spec.optLong("durationMs", 0L),
            easing = easing,
            ease = Easing.parse(easing),
        )
    }

    private fun channel(name: String, case: JSONObject) {
        val channel = FloatChannel(case.getDouble("initial").toFloat())
        for ((index, op) in case.getJSONArray("ops").objects().withIndex()) {
            val label = "$name, op $index (${op.getString("op")})"
            when (op.getString("op")) {
                "retarget" -> channel.retarget(op.getDouble("to").toFloat(), transition(op.getJSONObject("transition")), op.getLong("t"))
                "sync" -> channel.sync(op.getLong("t"))
                "integrate" -> repeat(op.getInt("substeps")) { channel.integrate(RigTiming.SUBSTEP_SEC) }
                else -> fail("$label: unknown op")
            }
            val expect = op.optJSONObject("expect") ?: continue
            val tol = expect.getDouble("tol")
            if (expect.has("value")) near("$label value", expect.getDouble("value"), channel.value, tol)
            if (expect.has("velocity")) near("$label velocity", expect.getDouble("velocity"), channel.velocity, tol)
            if (expect.has("target")) near("$label target", expect.getDouble("target"), channel.target, tol)
            if (expect.has("tweenActive")) assertEquals("$label tweenActive", expect.getBoolean("tweenActive"), channel.tweenActive)
            if (expect.has("settled")) assertEquals("$label settled", expect.getBoolean("settled"), channel.settled())
        }
    }

    private fun checkNumber(label: String, actual: Float, spec: Any) {
        if (spec is JSONObject) {
            if (spec.has("approx")) near(label, spec.getDouble("approx"), actual, spec.getDouble("tol"))
            if (spec.has("lt")) assertTrue("$label $actual < ${spec.getDouble("lt")}", actual < spec.getDouble("lt"))
            if (spec.has("gt")) assertTrue("$label $actual > ${spec.getDouble("gt")}", actual > spec.getDouble("gt"))
        } else {
            fail("$label: bad expectation")
        }
    }

    private fun swap(name: String, case: JSONObject) {
        val swap = ShapeSwap(case.getString("initial"))
        for ((index, op) in case.getJSONArray("ops").objects().withIndex()) {
            val label = "$name, op $index"
            when (op.getString("op")) {
                "request" -> swap.request(op.getString("shape"), op.getLong("t"), op.getDouble("viaSquashY").toFloat(), op.getLong("halfMs"))
                "step" -> swap.step(op.getLong("t"))
                else -> fail("$label: unknown op")
            }
            val expect = op.optJSONObject("expect") ?: continue
            assertEquals("$label shape", expect.getString("shape"), swap.shape)
            checkNumber("$label scale", swap.scale, expect.getJSONObject("scale"))
            assertEquals("$label active", expect.getBoolean("active"), swap.active)
        }
    }

    private fun blink(name: String, case: JSONObject) {
        for (sample in case.getJSONArray("samples").objects()) {
            val actual = BlinkCurve.sample(
                sample.getLong("elapsedMs"),
                case.getLong("closeMs"),
                case.getLong("holdMs"),
                case.getLong("openMs"),
                case.getDouble("closed").toFloat(),
            )
            near("$name @ ${sample.getLong("elapsedMs")}", sample.getDouble("v"), actual, case.getDouble("tol"))
        }
    }

    private fun rng(name: String, case: JSONObject) {
        val unit = case.getJSONArray("unit")
        val rng = Rng(case.getLong("seed"))
        for (i in 0 until unit.length()) {
            near("$name unit $i", unit.getDouble(i), rng.nextUnit(), case.getDouble("unitTol"))
        }
        val between = case.getJSONObject("between")
        val values = between.getJSONArray("values")
        val second = Rng(between.getLong("seed"))
        for (i in 0 until values.length()) {
            assertEquals("$name between $i", values.getLong(i), second.between(between.getLong("min"), between.getLong("max")))
        }
    }

    @Test
    fun rigScenarios() {
        val file = read("rig.json")
        val motion = File(dir, file.getString("motion")).readText()
        val cases = file.getJSONArray("cases").objects()
        assertTrue(cases.isNotEmpty())
        for (case in cases) {
            val rig = RigRuntime(MotionLoader.parse(motion), seed = case.getLong("seed"))
            var now = 0L
            val name = case.getString("name")
            for ((index, step) in case.getJSONArray("steps").objects().withIndex()) {
                val label = "$name, step $index"
                if (step.has("op")) {
                    now = step.optLong("t", now)
                    operate(label, rig, step, now)
                }
                if (step.has("expect")) {
                    val at = if (step.has("t") && !step.has("op")) step.getLong("t") else now
                    for (expectation in step.getJSONArray("expect").objects()) {
                        check("$label, ${expectation.getString("probe")}", rig, at, expectation)
                    }
                }
            }
        }
    }

    private fun operate(label: String, rig: RigRuntime, step: JSONObject, t: Long) {
        when (val op = step.getString("op")) {
            "start" -> rig.start(t)
            "advanceTo" -> rig.advanceTo(t)
            "step" -> rig.step(t)
            "applyPreset" -> rig.applyPreset(step.getString("name"), t)
            "playSequence" -> rig.playSequence(step.getString("name"), t)
            "lookAt" -> rig.lookAt(step.getDouble("x").toFloat(), step.getDouble("y").toFloat(), t)
            "setRigParam" -> rig.setRigParam(step.getString("name"), step.getDouble("value").toFloat(), t)
            "setShape" -> rig.setShape(step.getString("shape"), t)
            "set" -> if (step.has("night")) rig.night = step.getBoolean("night")
            else -> fail("$label: unknown op $op")
        }
    }

    private fun check(label: String, rig: RigRuntime, now: Long, expectation: JSONObject) {
        val probe = expectation.getString("probe")
        val actual = probe(label, rig, now, probe)
        when {
            expectation.has("equals") -> assertEquals(label, expectation.get("equals"), actual)
            expectation.has("approx") -> near(label, expectation.getDouble("approx"), (actual as Number).toFloat(), expectation.getDouble("tol"))
            expectation.has("gt") -> assertTrue("$label $actual > ${expectation.getDouble("gt")}", (actual as Number).toDouble() > expectation.getDouble("gt"))
            expectation.has("lt") -> assertTrue("$label $actual < ${expectation.getDouble("lt")}", (actual as Number).toDouble() < expectation.getDouble("lt"))
            expectation.has("between") -> {
                val range = expectation.getJSONArray("between")
                val value = (actual as Number).toDouble()
                assertTrue("$label $value in ${range.getDouble(0)}..${range.getDouble(1)}", value in range.getDouble(0)..range.getDouble(1))
            }
            else -> fail("$label: no comparison")
        }
    }

    /** Numbers come back as Double, strings as String, booleans as Boolean, so JSON `equals` compares directly. */
    private fun probe(label: String, rig: RigRuntime, now: Long, probe: String): Any {
        return when (probe) {
            "activePreset" -> rig.activePreset ?: ""
            "tileState" -> rig.tileState
            "clockLayout" -> rig.clockLayout()
            "zzOn" -> rig.zzSince >= 0L
            "pairLocked" -> rig.lockPair
            "breathScale" -> rig.breathScale(now).toDouble()
            "needsFrames" -> rig.needsFrames(now)
            "gesture" -> rig.gesture(now)
            "frameIntervalMs" -> rig.frameIntervalMs(now).toInt()
            else -> parts(label, rig, probe)
        }
    }

    private fun parts(label: String, rig: RigRuntime, probe: String): Any {
        val at = probe.substringAfter('@', "")
        val path = probe.substringBefore('@').split('.')
        if (path[0] == "zz") {
            val elapsed = at.toLong()
            val frame = SleepZzMath.frame(rig.doc.sleepZz, rig.zzSince, rig.zzSince + elapsed, path[1].toInt())
            return when (path[2]) {
                "present" -> frame != null
                "dx" -> requireNotNull(frame) { "$label: no frame" }.dx.toDouble()
                "dy" -> requireNotNull(frame) { "$label: no frame" }.dy.toDouble()
                "opacity" -> requireNotNull(frame) { "$label: no frame" }.opacity.toDouble()
                "size" -> requireNotNull(frame) { "$label: no frame" }.size.toDouble()
                else -> error("$label: unknown zz field")
            }
        }
        if (path[0] == "pair" || path[0] == "clock") {
            val channel = when (path[0] to path[1]) {
                "pair" to "x" -> rig.pairX
                "pair" to "y" -> rig.pairY
                "pair" to "scale" -> rig.pairScale
                "pair" to "spacing" -> rig.spacing
                "clock" to "scale" -> rig.clock.scale
                else -> error("$label: unknown channel")
            }
            return if (path[2] == "value") channel.value.toDouble() else channel.target.toDouble()
        }
        val eye = when (path[0]) {
            "left" -> rig.left
            "right" -> rig.right
            else -> error("$label: unknown probe")
        }
        return when (path[1]) {
            "shape" -> eye.swap.shape
            "shapePending" -> eye.swap.pending
            "swapScale" -> eye.swap.scale.toDouble()
            "swapActive" -> eye.swap.active
            else -> {
                val channel = requireNotNull(eye.channel(path[1])) { "$label: unknown channel ${path[1]}" }
                if (path[2] == "value") channel.value.toDouble() else channel.target.toDouble()
            }
        }
    }
}
