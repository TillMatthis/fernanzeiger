package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.EntityKind
import de.tillmaessen.fernanzeiger.proto.EntityState
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/**
 * Runs `design/widgets/conformance/sensor.json` against [Sensors]. The ESP32 runs the same file
 * (`host/tests/test_sensor.cpp`); `design/widgets/sensor.md` says what the cases mean.
 */
class SensorConformanceTest {
    private val doc = JSONObject(
        File(File(requireNotNull(System.getProperty("fernanzeiger.widgets")) { "fernanzeiger.widgets" }), "sensor.json").readText(),
    )

    private fun JSONArray.objects(): List<JSONObject> = (0 until length()).map { getJSONObject(it) }

    private fun JSONObject.optionalInt(key: String): Int? = if (has(key) && !isNull(key)) getInt(key) else null

    private fun JSONObject.optionalText(key: String): String? = if (has(key) && !isNull(key)) getString(key) else null

    @Test
    fun numbers() {
        val cases = doc.getJSONArray("numbers").objects()
        assertTrue(cases.size >= 30)
        for (c in cases) {
            val state = c.getString("state")
            assertEquals("'$state'", c.optionalText("shows"), Sensors.number(state, c.optionalInt("decimals")))
        }
    }

    @Test
    fun readings() {
        val cases = doc.getJSONArray("readings").objects()
        assertTrue(cases.size >= 40)
        for (c in cases) {
            val name = c.getString("name")
            val face = if (c.has("present") && !c.getBoolean("present")) {
                null
            } else {
                SensorFace(
                    entityId = "sensor.test",
                    name = "",
                    state = c.getString("state"),
                    unit = c.optionalText("unit"),
                    deviceClass = c.optionalText("device_class"),
                    binary = c.getString("kind") == "binary_sensor",
                )
            }
            val got = Sensors.reading(face, c.optionalText("option_unit"), c.optionalInt("decimals"))
            assertEquals("$name: value", c.getString("value"), got.value)
            assertEquals("$name: unit", c.getString("unit_shown"), got.unit)
            assertEquals("$name: active", c.getBoolean("active"), got.active)
            assertEquals("$name: unavailable", c.getBoolean("unavailable"), got.unavailable)
        }
    }

    @Test
    fun iconsAndGaps() {
        for (c in doc.getJSONArray("icons").objects()) {
            val face = SensorFace("sensor.test", "", "1", null, c.optionalText("device_class"), false)
            assertEquals(c.optString("device_class"), c.getString("icon"), Sensors.icon(face))
            assertNotNull(c.getString("icon"), Icons.get(c.getString("icon")))
        }
        assertEquals("gauge", Sensors.icon(null))
        for (c in doc.getJSONArray("gaps").objects()) {
            assertEquals(c.getString("unit"), c.getDouble("gap").toFloat(), Sensors.unitGap(c.getString("unit")), 0f)
        }
    }

    @Test
    fun boardReplacesMergesAndIgnoresOtherKinds() {
        fun entity(id: String, kind: EntityKind, state: String, unit: String? = null, deviceClass: String? = null) =
            EntityState(id = id, kind = kind, name = id, state = state, unit = unit, deviceClass = deviceClass)

        val board = SensorBoard()
        board.applySnapshot(
            listOf(
                entity("sensor.hall", EntityKind.Sensor, "21.5", "°C", "temperature"),
                entity("binary_sensor.door", EntityKind.BinarySensor, "off"),
                entity("light.kitchen", EntityKind.Light, "on"),
            ),
        )
        assertEquals(2, board.faces().size)
        assertEquals("°C", board.faces()["sensor.hall"]?.unit)
        assertFalse(board.faces()["sensor.hall"]!!.binary)
        assertTrue(board.faces()["binary_sensor.door"]!!.binary)
        assertNull(board.faces()["light.kitchen"])

        board.applyDelta(listOf(entity("sensor.hall", EntityKind.Sensor, "22.0")))
        assertEquals("22.0", board.faces()["sensor.hall"]?.state)
        assertNull(board.faces()["sensor.hall"]?.unit) // the hub sends the whole entity each time
        assertNotNull(board.faces()["binary_sensor.door"])

        board.applySnapshot(listOf(entity("sensor.other", EntityKind.Sensor, "1")))
        assertEquals(setOf("sensor.other"), board.faces().keys)
    }

    @Test
    fun detailLinesAndHit() {
        val face = SensorFace("sensor.hall", "Flur", "21.5", "°C", "temperature", false)
        val reading = Sensors.reading(face, null, null)
        assertEquals(listOf("Zustand: 21,5 °C", "Klasse: temperature"), Sensors.detailLines(face, reading))
        val bare = SensorFace("sensor.x", "X", "7", null, null, false)
        assertEquals(listOf("Zustand: 7"), Sensors.detailLines(bare, Sensors.reading(bare, null, null)))
        assertTrue(PanelHit.opensDetails("sensor"))
        assertTrue(PanelHit.opensDetails("binary_sensor"))
        assertFalse(PanelHit.opensDetails("scene"))
    }
}
