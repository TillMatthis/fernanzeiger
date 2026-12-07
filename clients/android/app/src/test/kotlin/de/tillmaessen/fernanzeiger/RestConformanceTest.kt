package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.NightMode
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.File
import java.time.Instant
import java.util.TimeZone

/**
 * Runs `design/rest/conformance/rest.json` against [Rest]. The ESP32 runs the same file
 * (`host/tests/test_rest.cpp`); `design/rest/conformance/README.md` defines the vocabulary.
 */
class RestConformanceTest {
    private val dir = File(requireNotNull(System.getProperty("fernanzeiger.rest")) { "fernanzeiger.rest" })

    private fun JSONArray.objects(): List<JSONObject> = (0 until length()).map { getJSONObject(it) }

    private fun minutes(text: String): Int = text.substring(0, 2).toInt() * 60 + text.substring(3, 5).toInt()

    private fun mode(text: String): NightMode = when (text) {
        "on" -> NightMode.On
        "off" -> NightMode.Off
        else -> NightMode.Auto
    }

    private fun name(event: Rest.Event): String = when (event) {
        Rest.Event.NONE -> "none"
        Rest.Event.DOZE -> "doze"
        Rest.Event.NAP -> "nap"
        Rest.Event.SLEEP -> "sleep"
        Rest.Event.SLEEP_NOW -> "sleepNow"
        Rest.Event.WAKE -> "wake"
        Rest.Event.ROUSE -> "rouse"
    }

    private fun name(state: Rest.State): String = when (state) {
        Rest.State.AWAKE -> "awake"
        Rest.State.DOZING -> "dozing"
        Rest.State.DAY_SLEEP -> "daySleep"
        Rest.State.ASLEEP -> "asleep"
        Rest.State.AWAKE_AT_NIGHT -> "awakeAtNight"
    }

    @Test
    fun everyScenario() {
        val scenarios = JSONObject(File(dir, "rest.json").readText()).getJSONArray("scenarios").objects()
        assertTrue(scenarios.size >= 10)
        for (scenario in scenarios) {
            run(scenario)
        }
    }

    private fun run(scenario: JSONObject) {
        val title = scenario.getString("name")
        val s = scenario.optJSONObject("settings")
        var settings = Rest.Settings()
        if (s != null) {
            settings = settings.copy(
                dozeS = s.optInt("doze_s", settings.dozeS),
                sleepS = s.optInt("sleep_s", settings.sleepS),
                dayBrightness = s.optInt("sleep_brightness", settings.dayBrightness),
                idleS = s.optInt("idle_s", settings.idleS),
                quietFromMin = if (s.has("quiet_from")) minutes(s.getString("quiet_from")) else settings.quietFromMin,
                quietToMin = if (s.has("quiet_to")) minutes(s.getString("quiet_to")) else settings.quietToMin,
                brightness = s.optInt("brightness", settings.brightness),
                wakeBrightness = s.optInt("wake_brightness", settings.wakeBrightness),
            )
        }
        var nightMode = mode(scenario.optString("night_mode", "auto"))
        val berlin = TimeZone.getTimeZone("Europe/Berlin")
        val offset: (Long) -> Int = if (scenario.optString("zone", "utc") == "central_europe") {
            { instant -> berlin.getOffset(instant) / 60_000 }
        } else {
            { _ -> 0 }
        }
        val rest = Rest()
        rest.configure(settings, nightMode)
        for ((index, step) in scenario.getJSONArray("steps").objects().withIndex()) {
            val where = "$title / step $index"
            val now = step.getLong("now_ms")
            val wall = Instant.parse(step.getString("wall")).toEpochMilli()
            var event = Rest.Event.NONE
            var swallow = false
            when (val op = step.getString("op")) {
                "tick" -> event = rest.tick(now, wall, offset)
                "touch" -> {
                    val touch = rest.touch(now, wall, offset)
                    event = touch.event
                    swallow = touch.swallow
                }
                "activity" -> event = rest.activity(now)
                "mode" -> {
                    nightMode = mode(step.getString("night_mode"))
                    rest.configure(settings, nightMode)
                }
                else -> fail("$where: unknown op $op")
            }
            val expect = step.optJSONObject("expect") ?: continue
            if (expect.has("event")) assertEquals("$where: event", expect.getString("event"), name(event))
            if (expect.has("swallow")) assertEquals("$where: swallow", expect.getBoolean("swallow"), swallow)
            if (expect.has("state")) assertEquals("$where: state", expect.getString("state"), name(rest.state))
            if (expect.has("backlight")) assertEquals("$where: backlight", expect.getInt("backlight"), rest.backlightPercent())
            if (expect.has("nightFace")) assertEquals("$where: night face", expect.getBoolean("nightFace"), rest.nightFace)
            if (expect.has("deadline_ms")) assertEquals("$where: deadline", expect.getLong("deadline_ms"), rest.nextDeadlineMs())
        }
    }
}
