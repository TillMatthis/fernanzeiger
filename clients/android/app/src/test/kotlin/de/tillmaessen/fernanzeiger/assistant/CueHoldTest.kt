package de.tillmaessen.fernanzeiger.assistant

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/**
 * Runs `design/motion/conformance/holds.json` against [CueHold]: how long the state of a cue from the hub
 * lasts. The ESP32 runs the same file (`host/tests/test_holds.cpp`).
 */
class CueHoldTest {
    private val motion = MotionLoader.parse(
        File(requireNotNull(System.getProperty("fernanzeiger.motion")) { "fernanzeiger.motion" }).readText(),
    )
    private val table = JSONObject(
        File(
            File(requireNotNull(System.getProperty("fernanzeiger.conformance")) { "fernanzeiger.conformance" }),
            "holds.json",
        ).readText(),
    )

    private fun JSONArray.objects(): List<JSONObject> = (0 until length()).map { getJSONObject(it) }

    @Test
    fun theTableOfHolds() {
        val cases = table.getJSONArray("holds").objects()
        assertTrue(cases.size >= 30)
        for (case in cases) {
            val preset = if (case.has("preset")) case.getString("preset") else null
            val sequence = if (case.has("sequence")) case.getString("sequence") else null
            assertEquals(
                "preset $preset sequence $sequence",
                case.getLong("hold_ms"),
                CueHold.holdMs(motion, preset, sequence),
            )
        }
    }
}
