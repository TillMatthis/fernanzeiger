package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.ProtocolException
import de.tillmaessen.fernanzeiger.template.TemplateJson
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class TemplateValidationTest {
    @Test
    fun theFamilyTemplateAndTheSampleHomeValidate() {
        val family = TemplateJson.parse(template("kueche-flur.json"))
        assertEquals("kueche-flur", family.frameId)
        assertEquals(5, family.pages.size)
        assertTrue(family.pages.any { it.hidden && it.id == "diagnose" })
        assertEquals(60, family.idle.timeoutS)
        val habitat = family.page("home")!!.widgets.first { it.id == "assistent" }
        assertEquals("assistant", habitat.kind)
        assertEquals(0, habitat.col)
        assertEquals(0, habitat.row)
        assertEquals(4, habitat.w)
        assertEquals(2, habitat.h)
        assertTrue(habitat.optionBool("wander", true))
        assertEquals("auto", habitat.optionText("clock"))
        val homePage = family.page("home")!!
        assertTrue(homePage.widgets.any { it.kind == "light" })
        val weather = homePage.widgets.first { it.id == "wetter" }
        assertEquals(4, weather.col)
        assertEquals(0, weather.row)
        assertEquals(2, weather.w)
        assertEquals(2, weather.h)
        assertEquals(
            "climate.zuhause_zone_1_circuit_0_climate",
            weather.optionText("climate"),
        )
        assertTrue(family.pages.flatMap { it.widgets }.none { it.kind == "climate" })
        assertEquals("Guten Morgen", homePage.widgets.first { it.id == "sz_morgen" }.optionText("label"))
        assertEquals("martina", family.calendars.first { it.id == "martina" }.color)
        assertTrue(family.page("licht")!!.widgets.any { it.kind == "not-used" || it.kind == "switch" })

        val home = TemplateJson.parse(template("home.json"))
        assertEquals("fernanzeiger-flur-eg", home.frameId)
        assertTrue(home.pages.any { it.widgets.isEmpty() })
    }

    @Test
    fun unknownKindsAreKept() {
        val raw = page(
            """{"id":"a","kind":"not-a-real-widget","entity_id":null,"col":0,"row":0,"w":1,"h":1}""",
        )
        val template = TemplateJson.parse(raw)
        assertEquals("not-a-real-widget", template.page("home")!!.widgets.single().kind)
    }

    @Test
    fun overlapOutOfBoundsAndBadSizeFail() {
        assertFails("overlap", page(
            """{"id":"a","kind":"light","entity_id":"light.a","col":0,"row":0,"w":2,"h":1},
               {"id":"b","kind":"light","entity_id":"light.b","col":1,"row":0,"w":1,"h":1}""",
        ))
        assertFails("outside", page(
            """{"id":"a","kind":"light","entity_id":"light.a","col":5,"row":0,"w":2,"h":1}""",
        ))
        assertFails("size", page(
            """{"id":"a","kind":"light","entity_id":"light.a","col":0,"row":0,"w":3,"h":1}""",
        ))
    }

    @Test
    fun aMissingIdleTimeoutDefaultsTo60() {
        val raw = """
            {
              "version": 1,
              "frame_id": "demo",
              "pages": [{"id":"home","title":"Home","type":"grid","widgets":[]}],
              "rail": [],
              "idle": {"home_page": "home"},
              "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
            }
        """.trimIndent()
        assertEquals(60, TemplateJson.parse(raw).idle.timeoutS)
    }

    private fun assertFails(needle: String, raw: String) {
        val error = runCatching { TemplateJson.parse(raw) }.exceptionOrNull()
        assertTrue(error is ProtocolException)
        assertTrue(error?.message?.contains(needle) == true)
    }

    private fun page(widgets: String): String {
        return """
            {
              "version": 1,
              "frame_id": "demo",
              "pages": [{"id":"home","title":"Home","type":"grid","widgets":[$widgets]}],
              "rail": [{"page":"home","icon":"house","label":"Home"}],
              "idle": {"home_page":"home","timeout_s":60},
              "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30}
            }
        """.trimIndent()
    }

    private fun template(name: String): String {
        val dir = File(System.getProperty("fernanzeiger.templates") ?: error("fernanzeiger.templates is unset"))
        return File(dir, name).readText()
    }
}
