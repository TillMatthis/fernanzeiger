package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.proto.ProtocolJson
import de.tillmaessen.fernanzeiger.proto.Screen
import okhttp3.OkHttpClient
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit

class HubSocketTest {
    private val posted = mutableListOf<Runnable>()
    private lateinit var server: MockWebServer
    private var client: OkHttpClient? = null
    private var hub: HubSocket? = null

    @Before
    fun setUp() {
        server = MockWebServer()
        server.start()
    }

    @After
    fun tearDown() {
        hub?.close()
        drain()
        client?.dispatcher?.cancelAll()
        client?.dispatcher?.executorService?.shutdown()
        client?.connectionPool?.evictAll()
        server.shutdown()
    }

    @Test
    fun labelsNameTheLinkAndTheEntityCount() {
        assertEquals("Fernanzeiger", FrameLabels.APP_NAME)
        assertEquals("connecting", LinkStatus.Connecting.label)
        assertEquals("connected", LinkStatus.Connected.label)
        assertEquals("disconnected", LinkStatus.Disconnected.label)
        assertEquals("0 entities", FrameLabels.entities(0))
        assertEquals("1 entity", FrameLabels.entities(1))
        assertEquals("2 entities", FrameLabels.entities(2))
    }

    @Test
    fun helloThenSnapshotUpdatesTheCountWhenThePosterRuns() {
        val inbox = mutableListOf<String>()
        val sockets = enqueue(inbox)
        val delays = mutableListOf<Long>()
        val hub = newHub(delays)
        assertTrue(hub.isIdle())
        hub.connect()
        assertEquals(LinkStatus.Connecting, hub.status)

        val remote = sockets.poll(3, TimeUnit.SECONDS) ?: error("socket did not open")
        await("onOpen posted") { synchronized(posted) { posted.isNotEmpty() } }
        assertEquals(LinkStatus.Connecting, hub.status)
        assertEquals(0, hub.entityCount)
        drain()
        assertEquals(LinkStatus.Connected, hub.status)

        await("hello") { synchronized(inbox) { inbox.isNotEmpty() } }
        val hello = ProtocolJson.parse(synchronized(inbox) { inbox.single() })
        assertEquals("hello", hello.t)
        assertEquals(1L, hello.seq)
        val body = hello.message as Message.Hello
        assertEquals("panel-test", body.frameId)
        assertEquals("0.1.0", body.appVersion)
        assertEquals(1, body.protocolVersion)
        assertEquals(Screen(1280, 800), body.screen)

        remote.send(snapshot(seq = 1, count = 2))
        await("snapshot posted") { synchronized(posted) { posted.isNotEmpty() } }
        assertEquals(0, hub.entityCount)
        drain()
        assertEquals(2, hub.entityCount)
        assertEquals(LinkStatus.Connected, hub.status)
        assertTrue(delays.isEmpty())
    }

    @Test
    fun entityDeltaAddsIdsAndARepeatDoesNot() {
        val inbox = mutableListOf<String>()
        val sockets = enqueue(inbox)
        val hub = newHub()
        hub.connect()
        val remote = sockets.poll(3, TimeUnit.SECONDS) ?: error("socket did not open")
        await("onOpen posted") { synchronized(posted) { posted.isNotEmpty() } }
        drain()

        remote.send(snapshot(seq = 1, count = 1))
        await("snapshot posted") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(1, hub.entityCount)

        remote.send(delta(seq = 2, id = "switch.plug"))
        await("delta posted") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(2, hub.entityCount)

        remote.send(delta(seq = 3, id = "switch.plug"))
        await("repeat posted") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(2, hub.entityCount)
        assertEquals(LinkStatus.Connected, hub.status)
    }

    @Test
    fun eventsFromAStaleSocketAreIgnored() {
        val firstInbox = mutableListOf<String>()
        val secondInbox = mutableListOf<String>()
        val first = enqueue(firstInbox)
        val second = enqueue(secondInbox)
        val hub = newHub()
        hub.connect()
        val remote1 = first.poll(3, TimeUnit.SECONDS) ?: error("first socket")
        await("open1") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        await("hello1") { synchronized(firstInbox) { firstInbox.isNotEmpty() } }

        remote1.send(snapshot(seq = 1, count = 5))
        await("stale snapshot") { synchronized(posted) { posted.isNotEmpty() } }
        hub.connect()
        val remote2 = second.poll(3, TimeUnit.SECONDS) ?: error("second socket")
        val deadline = System.nanoTime() + 3_000_000_000L
        while (synchronized(secondInbox) { secondInbox.isEmpty() } && System.nanoTime() < deadline) {
            assertEquals(0, hub.entityCount)
            drain()
            Thread.sleep(10)
        }
        assertTrue(synchronized(secondInbox) { secondInbox.isNotEmpty() })
        assertEquals(0, hub.entityCount)
        drain()

        remote2.send(snapshot(seq = 1, count = 1))
        await("fresh snapshot") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(1, hub.entityCount)
        assertEquals(LinkStatus.Connected, hub.status)
    }

    @Test
    fun aSequenceGapDropsTheCountAndSchedulesReconnect() {
        val inbox = mutableListOf<String>()
        val sockets = enqueue(inbox)
        val delays = mutableListOf<Long>()
        val hub = newHub(delays)
        hub.connect()
        val remote = sockets.poll(3, TimeUnit.SECONDS) ?: error("socket")
        await("open") { synchronized(posted) { posted.isNotEmpty() } }
        drain()

        remote.send(snapshot(seq = 1, count = 2))
        await("snapshot") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(2, hub.entityCount)

        remote.send(snapshot(seq = 3, count = 9))
        await("gap") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(LinkStatus.Disconnected, hub.status)
        assertEquals(0, hub.entityCount)
        assertEquals(listOf(1_000L), delays.toList())
    }

    @Test
    fun versionMismatchDoesNotReconnect() {
        val inbox = mutableListOf<String>()
        val sockets = enqueue(inbox)
        val delays = mutableListOf<Long>()
        val hub = newHub(delays)
        hub.connect()
        val remote = sockets.poll(3, TimeUnit.SECONDS) ?: error("socket")
        await("open") { synchronized(posted) { posted.isNotEmpty() } }
        drain()

        remote.send(
            """{"t":"error","v":1,"seq":1,"body":{"code":"version_mismatch","text":"unsupported protocol version","peer_v":2}}""",
        )
        await("error") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(LinkStatus.Disconnected, hub.status)
        assertTrue(delays.isEmpty())
    }

    @Test
    fun aRefusedConnectionSchedulesTheFirstBackoff() {
        val port = java.net.ServerSocket(0).use { it.localPort }
        val delays = mutableListOf<Long>()
        val hub = HubSocket(
            url = "ws://127.0.0.1:$port/frame",
            client = testClient(),
            post = { runnable -> synchronized(posted) { posted.add(runnable) }; Unit },
            schedule = { delay, _ -> delays.add(delay); Unit },
        )
        this.hub = hub
        hub.connect()
        assertEquals(LinkStatus.Connecting, hub.status)
        await("failure") { synchronized(posted) { posted.isNotEmpty() } }
        drain()
        assertEquals(LinkStatus.Disconnected, hub.status)
        assertEquals(listOf(1_000L), delays.toList())
    }

    private fun newHub(delays: MutableList<Long> = mutableListOf()): HubSocket {
        val socket = HubSocket(
            url = server.url("/frame").toString().replaceFirst("http://", "ws://"),
            client = testClient(),
            frameId = "panel-test",
            appVersion = "0.1.0",
            screen = Screen(1280, 800),
            post = { runnable -> synchronized(posted) { posted.add(runnable) }; Unit },
            schedule = { delay, _ -> delays.add(delay); Unit },
        )
        hub = socket
        return socket
    }

    private fun testClient(): OkHttpClient {
        val created = OkHttpClient.Builder()
            .pingInterval(0, TimeUnit.MILLISECONDS)
            .build()
        client = created
        return created
    }

    private fun enqueue(inbox: MutableList<String>): ArrayBlockingQueue<WebSocket> {
        val ready = ArrayBlockingQueue<WebSocket>(1)
        server.enqueue(
            MockResponse().withWebSocketUpgrade(object : WebSocketListener() {
                override fun onOpen(webSocket: WebSocket, response: Response) {
                    ready.add(webSocket)
                }

                override fun onMessage(webSocket: WebSocket, text: String) {
                    synchronized(inbox) { inbox.add(text) }
                }

                override fun onClosing(webSocket: WebSocket, code: Int, reason: String) {
                    webSocket.close(code, null)
                }
            }),
        )
        return ready
    }

    private fun drain() {
        while (true) {
            val next = synchronized(posted) {
                if (posted.isEmpty()) null else posted.removeAt(0)
            } ?: return
            next.run()
        }
    }

    private fun await(what: String, condition: () -> Boolean) {
        val deadline = System.nanoTime() + 3_000_000_000L
        while (!condition() && System.nanoTime() < deadline) {
            Thread.sleep(10)
        }
        assertTrue(what, condition())
    }

    private fun snapshot(seq: Long, count: Int): String {
        val entities = (0 until count).joinToString(",") { index ->
            """{"id":"light.$index","kind":"light","name":"Lamp","state":"off"}"""
        }
        return """{"t":"snapshot","v":1,"seq":$seq,"body":{"entities":[$entities],"layout":{"id":"default"}}}"""
    }

    private fun delta(seq: Long, id: String): String {
        return """{"t":"entity_delta","v":1,"seq":$seq,"body":{"entities":[{"id":"$id","kind":"switch","name":"Plug","state":"on"}]}}"""
    }
}
