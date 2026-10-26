package de.tillmaessen.fernanzeiger

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Test
import java.io.File

/** `Icons` against `design/icons/lucide/icons.json`, the icon data every client draws. */
class IconsContractTest {
    private val doc = JSONObject(
        File(requireNotNull(System.getProperty("fernanzeiger.icons")) { "fernanzeiger.icons" }).readText(),
    )

    private fun numbers(array: JSONArray): List<Float> = List(array.length()) { array.getDouble(it).toFloat() }

    private fun build(parts: JSONArray): Icon {
        val ops = ArrayList<Op>()
        for (index in 0 until parts.length()) {
            val part = parts.get(index)
            when {
                part is String -> ops.addAll(IconPath.parse(part))
                part is JSONObject && part.has("rect") -> {
                    val (x, y, w, h, r) = numbers(part.getJSONArray("rect"))
                    ops.addAll(IconPath.roundRect(x, y, w, h, r))
                }
                part is JSONObject && part.has("circle") -> {
                    val (cx, cy, r) = numbers(part.getJSONArray("circle"))
                    ops.addAll(IconPath.circle(cx, cy, r))
                }
                else -> error("unknown icon part $part")
            }
        }
        return Icon(ops)
    }

    @Test
    fun everyIconMatches() {
        val icons = doc.getJSONObject("icons")
        assertEquals("the same names", Icons.byName.keys, icons.keys().asSequence().toSet())
        for ((name, icon) in Icons.byName) {
            assertEquals(name, icon, build(icons.getJSONArray(name)))
        }
    }

    @Test
    fun kindDefaultsMatch() {
        val defaults = doc.getJSONObject("kind_default")
        for (kind in defaults.keys()) {
            assertEquals(kind, Icons.get(defaults.getString(kind)), Icons.forKind(kind, null))
        }
        for (kind in listOf("light", "switch", "room", "cover", "cover_group", "weather", "calendar", "scene", "scene_bar")) {
            assertEquals(kind, true, defaults.has(kind))
        }
    }
}
