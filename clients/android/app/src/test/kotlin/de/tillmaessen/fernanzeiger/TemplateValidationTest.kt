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
        assertTrue(homePage.widgets.any { it.kind == "room" })
        assertEquals(6, homePage.widgets.count { it.kind == "room" })
        assertTrue(homePage.widgets.any { it.kind == "scene" })
        assertTrue(homePage.widgets.none { it.kind == "scene_bar" })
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
        assertTrue(family.page("raeume")!!.widgets.any { it.kind == "room" })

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

    @Test
    fun theRestSettingsDefaultParseAndAreChecked() {
        val plain = TemplateJson.parse(page(""))
        val defaults = Rest.Settings.from(plain)
        assertEquals(120, defaults.dozeS)
        assertEquals(300, defaults.sleepS)
        assertEquals(30, defaults.dayBrightness)
        assertEquals(22 * 60, defaults.quietFromMin)
        assertEquals(7 * 60, defaults.quietToMin)
        assertEquals(10, defaults.brightness)
        assertEquals(50, defaults.wakeBrightness)

        val raw = """
            {
              "version": 1,
              "frame_id": "demo",
              "pages": [{"id":"home","title":"Home","type":"grid","widgets":[]}],
              "rail": [],
              "idle": {"home_page": "home", "timeout_s": 45, "doze_s": 90, "sleep_s": 240, "sleep_brightness": 25},
              "night": {"lux_on": 3, "lux_off": 12, "delay_s": 30,
                        "quiet": {"from": "23:15", "to": "06:30"}, "brightness": 7, "wake_brightness": 35}
            }
        """.trimIndent()
        val settings = Rest.Settings.from(TemplateJson.parse(raw))
        assertEquals(90, settings.dozeS)
        assertEquals(240, settings.sleepS)
        assertEquals(25, settings.dayBrightness)
        assertEquals(45, settings.idleS)
        assertEquals(23 * 60 + 15, settings.quietFromMin)
        assertEquals(6 * 60 + 30, settings.quietToMin)
        assertEquals(7, settings.brightness)
        assertEquals(35, settings.wakeBrightness)
        // what is written back (the cache) reads again
        val again = Rest.Settings.from(TemplateJson.parse(TemplateJson.toJson(TemplateJson.parse(raw)).toString()))
        assertEquals(settings, again)

        fun night(extra: String) = page("").replace("\"delay_s\": 30", "\"delay_s\": 30$extra")
        assertFails("HH:MM", night(",\"quiet\":{\"from\":\"25:00\",\"to\":\"07:00\"}"))
        assertFails("HH:MM", night(",\"quiet\":{\"from\":\"9:00\",\"to\":\"07:00\"}"))
        assertFails("differ", night(",\"quiet\":{\"from\":\"22:00\",\"to\":\"22:00\"}"))
        assertFails("brightness", night(",\"brightness\":0"))
        assertFails("wake_brightness", night(",\"wake_brightness\":101"))
        assertFails("sparkle", night(",\"sparkle\":1"))
        TemplateJson.parse(night(",\"quiet\":{\"from\":\"22:00\",\"to\":\"07:00\"}"))

        fun idle(settings: String) = page("").replace("\"timeout_s\":60", "\"timeout_s\":60, $settings")
        assertFails("sleep_brightness", idle("\"sleep_brightness\": 0"))
        assertFails("sleep_brightness", idle("\"sleep_brightness\": 101"))
        assertFails("sleep_s", idle("\"sleep_s\": -1"))
        assertFails("above doze_s", idle("\"doze_s\": 90, \"sleep_s\": 90"))
        TemplateJson.parse(idle("\"doze_s\": 0, \"sleep_s\": 60"))
        TemplateJson.parse(idle("\"doze_s\": 60, \"sleep_s\": 0"))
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
