package de.tillmaessen.fernanzeiger.proto

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ProtocolFixtureTest {
    @Test
    fun everyFixtureParsesAndRoundTrips() {
        val dir = File(System.getProperty("fernanzeiger.fixtures") ?: error("fernanzeiger.fixtures is unset"))
        val found = dir.listFiles { file -> file.isFile && file.extension == "json" }
            ?.map { it.name }
            ?.toSet()
            ?: error("fixtures missing at ${dir.absolutePath}")
        assertEquals(EXPECTED, found)

        for (name in found.sorted()) {
            val raw = File(dir, name).readText()
            val parsed = ProtocolJson.parse(raw)
            val again = ProtocolJson.parse(ProtocolJson.toJson(parsed).toString())
            assertEquals(name, parsed, again)
            assertEquals(1, parsed.v)
            assertTrue(parsed.seq >= 1L)
            val expectedType = if (name == "ack_ok.json") "ack" else name.removeSuffix(".json")
            assertEquals(expectedType, parsed.t)
            if (name == "hello.json" || name == "command.json" || name == "pair.json" || name == "event.json" || name == "message_ack.json") {
                val rejected = runCatching { ProtocolJson.parseFromHub(raw) }.exceptionOrNull()
                assertTrue(rejected is ProtocolException)
                assertEquals("wrong_direction", rejected?.message)
            } else {
                assertEquals(parsed, ProtocolJson.parseFromHub(raw))
            }
            assertFixture(name, parsed)
        }
    }

    @Test
    fun anEntityOfAnUnknownKindIsSkippedAndTheRestOfTheSnapshotSurvives() {
        val raw = """{"t":"snapshot","v":1,"seq":1,"body":{"entities":[
            {"id":"vacuum.hall","kind":"vacuum","name":"Hall","state":"docked","battery":80},
            {"id":"light.kitchen","kind":"light","name":"Kitchen","state":"on"}
        ],"layout":{"id":"default"}}}"""
        val snapshot = ProtocolJson.parseFromHub(raw).message as Message.Snapshot
        assertEquals(listOf("light.kitchen"), snapshot.entities.map { it.id })
    }

    private fun helloWith(extra: String): String =
        """{"t":"hello","v":1,"seq":1,"body":{"frame_id":"a","app_version":"1","protocol_version":1,
            "screen":{"width":1,"height":1}$extra}}"""

    @Test
    fun aHelloWithoutFeaturesHasNoneAndTheFieldIsNotWrittenBack() {
        val hello = ProtocolJson.parse(helloWith("")).message as Message.Hello
        assertEquals(emptyList<String>(), hello.features)
        assertTrue(!ProtocolJson.toJson(ProtocolJson.parse(helloWith(""))).getJSONObject("body").has("features"))
    }

    @Test
    fun aBadFeatureListIsRejected() {
        val bad = listOf(
            ""","features":["a","a"]""",
            ""","features":[""]""",
            ""","features":"layout_profile"""",
            ""","features":null""",
        )
        for (extra in bad) {
            val error = runCatching { ProtocolJson.parse(helloWith(extra)) }.exceptionOrNull()
            assertTrue(extra, error is ProtocolException)
        }
    }

    @Test
    fun aCoverPositionOutsideZeroToOneHundredIsRejected() {
        val raw = """{"t":"entity_delta","v":1,"seq":2,"body":{"entities":[
            {"id":"cover.kuche","kind":"cover","name":"Rollo","state":"open","position":101}
        ]}}"""
        val error = runCatching { ProtocolJson.parseFromHub(raw) }.exceptionOrNull()
        assertTrue(error is ProtocolException)
    }

    @Test
    fun parseFromHubRejectsFrameTrafficBeforeTheBody() {
        val raw = """{"t":"hello","v":1,"seq":1,"body":null}"""
        val error = runCatching { ProtocolJson.parseFromHub(raw) }.exceptionOrNull()
        assertTrue(error is ProtocolException)
        assertEquals("wrong_direction", error?.message)
    }

    @Test
    fun parserRejectsADifferentVersion() {
        val raw = """{"t":"hello","v":2,"seq":1,"body":{}}"""
        val error = runCatching { ProtocolJson.parse(raw) }.exceptionOrNull()
        assertTrue(error is ProtocolException)
        assertTrue(error?.message?.contains("unsupported protocol version") == true)
    }

    private fun assertFixture(name: String, envelope: Envelope) {
        when (name) {
            "hello.json" -> {
                val hello = envelope.message as Message.Hello
                assertEquals("panel-kitchen", hello.frameId)
                assertEquals("0.1.0", hello.appVersion)
                assertEquals(1, hello.protocolVersion)
                assertEquals(Screen(1280, 800), hello.screen)
                assertEquals(listOf("layout_profile"), hello.features)
            }
            "command.json" -> {
                val command = envelope.message as Message.Command
                assertEquals("req-1", command.requestId)
                assertEquals(CALL_SERVICE, command.name)
                assertEquals("light.kitchen", command.entityId)
                assertEquals("light.turn_on", command.service)
                assertEquals(JsonValue.Num(40), command.data["brightness_pct"])
            }
            "snapshot.json" -> {
                val snapshot = envelope.message as Message.Snapshot
                assertEquals("default", snapshot.layout.id)
                assertEquals(4, snapshot.entities.size)
                assertEquals("off", snapshot.entities[0].state)
                assertEquals(EntityKind.Light, snapshot.entities[0].kind)
                assertEquals(EntityKind.Cover, snapshot.entities[1].kind)
                assertEquals("open", snapshot.entities[1].state)
                assertEquals(70, snapshot.entities[1].position)
                assertEquals(EntityKind.Sensor, snapshot.entities[2].kind)
                assertEquals("21.5", snapshot.entities[2].state)
                assertEquals("°C", snapshot.entities[2].unit)
                assertEquals("temperature", snapshot.entities[2].deviceClass)
                assertEquals(EntityKind.BinarySensor, snapshot.entities[3].kind)
                assertEquals(null, snapshot.entities[3].unit)
                assertEquals("door", snapshot.entities[3].deviceClass)
            }
            "entity_delta.json" -> {
                val delta = envelope.message as Message.EntityDelta
                assertEquals("on", delta.entities.single().state)
            }
            "ack.json" -> {
                val ack = envelope.message as Message.Ack
                assertEquals("req-1", ack.requestId)
                assertEquals(false, ack.ok)
                assertEquals("entity unavailable", ack.error)
            }
            "ack_ok.json" -> {
                val ack = envelope.message as Message.Ack
                assertEquals("req-1", ack.requestId)
                assertEquals(true, ack.ok)
                assertEquals(null, ack.error)
            }
            "alert.json" -> {
                val alert = envelope.message as Message.Alert
                assertEquals(AlertLevel.Nudge, alert.level)
                assertEquals("Front door", alert.title)
                assertEquals(15_000L, alert.ttlMs)
            }
            "config.json" -> {
                val config = envelope.message as Message.Config
                assertEquals(NightMode.Auto, config.nightMode)
                assertEquals("wall-1280x800", config.profile)
                val template = config.template!!
                assertEquals("panel-kitchen", template.frameId)
                val widgets = template.page("home")!!.widgets
                assertEquals("light.kitchen", widgets[0].entity.single())
                assertEquals("Kitchen", widgets[0].optionText("label"))
                assertEquals("light", widgets[0].kind)
                assertEquals("light.dining", widgets[1].entity.single())
                assertTrue(widgets[1].wantsDimmer())
            }
            "theme.json" -> {
                val theme = envelope.message as Message.Theme
                assertEquals("default", theme.id)
                assertEquals("#121612", theme.background)
            }
            "forecast.json" -> {
                val forecast = envelope.message as Message.Forecast
                val report = forecast.reports.single()
                assertEquals("weather.forecast_home", report.entityId)
                assertEquals("rainy", report.condition)
                assertEquals(140, report.temperature)
                assertEquals(152, report.daily.single().temperature)
                assertEquals(80, report.daily.single().low)
                assertEquals(80, report.hourly.single().precipitation)
            }
            "calendar.json" -> {
                val calendar = envelope.message as Message.Calendar
                val event = calendar.events.single()
                assertEquals("calendar.familie", event.entityId)
                assertEquals("Schwimmen", event.summary)
                assertEquals(false, event.allDay)
            }
            "assistant.json" -> {
                val assistant = envelope.message as Message.Assistant
                assertEquals("freut_sich", assistant.preset)
                assertEquals("bounce_happy", assistant.sequence)
                assertEquals(0.5, assistant.look!!.x, 0.0001)
                assertEquals(0.25, assistant.look.y, 0.0001)
                assertEquals(ClockMode.Small, assistant.clock)
            }
            "message_show.json" -> {
                val show = envelope.message as Message.MessageShow
                assertEquals("m1", show.id)
                assertEquals("The doorbell rang", show.text)
                assertEquals(MessagePriority.Normal, show.priority)
                assertEquals(MessageSurface.Bubble, show.surface)
                assertEquals(12_000L, show.showMs)
                assertEquals(1, show.unread)
            }
            "message_clear.json" -> {
                val clear = envelope.message as Message.MessageClear
                assertEquals("m1", clear.id)
                assertEquals(ClearReason.Expired, clear.reason)
            }
            "message_ack.json" -> {
                val ack = envelope.message as Message.MessageAck
                assertEquals("m1", ack.id)
            }
            "play_sound.json" -> {
                val sound = envelope.message as Message.PlaySound
                assertEquals("chime", sound.sound)
                assertEquals(MessagePriority.Important, sound.priority)
            }
            "speak_start.json" -> {
                val start = envelope.message as Message.SpeakStart
                assertEquals("In der Speisekammer ist das Licht noch an", start.text)
            }
            "speak_done.json" -> {
                assertTrue(envelope.message is Message.SpeakDone)
            }
            "event.json" -> {
                val event = envelope.message as Message.Event
                assertEquals("tap", event.name)
                assertEquals("assistent", event.widgetId)
            }
            "error.json" -> {
                val error = envelope.message as Message.Error
                assertEquals(ErrorCode.VersionMismatch, error.code)
                assertEquals("unsupported protocol version", error.text)
                assertEquals(2, error.peerV)
            }
            "pair.json" -> {
                val pair = envelope.message as Message.Pair
                assertEquals("123456", pair.code)
            }
            "pairing_pending.json" -> {
                val pending = envelope.message as Message.PairingPending
                assertEquals(600L, pending.expiresInS)
            }
            "pairing_failed.json" -> {
                val failed = envelope.message as Message.PairingFailed
                assertEquals("wrong_code", failed.reason)
                assertEquals(4, failed.attemptsLeft)
            }
            "paired.json" -> {
                val paired = envelope.message as Message.Paired
                assertEquals("0123456789abcdef0123456789abcdef", paired.token)
            }
            "pairing_expired.json" -> {
                assertTrue(envelope.message is Message.PairingExpired)
            }
            else -> error("unexpected fixture $name")
        }
    }

    companion object {
        private val EXPECTED = setOf(
            "ack.json",
            "ack_ok.json",
            "alert.json",
            "assistant.json",
            "calendar.json",
            "command.json",
            "config.json",
            "entity_delta.json",
            "error.json",
            "event.json",
            "forecast.json",
            "hello.json",
            "message_ack.json",
            "message_clear.json",
            "message_show.json",
            "pair.json",
            "paired.json",
            "pairing_expired.json",
            "pairing_failed.json",
            "pairing_pending.json",
            "play_sound.json",
            "snapshot.json",
            "speak_done.json",
            "speak_start.json",
            "theme.json",
        )
    }
}
