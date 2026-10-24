package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.CalendarEvent
import de.tillmaessen.fernanzeiger.proto.EntityState
import de.tillmaessen.fernanzeiger.proto.ForecastReport
import de.tillmaessen.fernanzeiger.proto.Envelope
import de.tillmaessen.fernanzeiger.proto.ErrorCode
import de.tillmaessen.fernanzeiger.proto.FEATURE_ENTITY_UNITS
import de.tillmaessen.fernanzeiger.proto.FEATURE_REST
import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.proto.PROTOCOL_VERSION
import de.tillmaessen.fernanzeiger.proto.ProtocolException
import de.tillmaessen.fernanzeiger.proto.ProtocolJson
import de.tillmaessen.fernanzeiger.proto.Screen
import de.tillmaessen.fernanzeiger.proto.SeqGate
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener

/**
 * Outbound WebSocket to the hub.
 *
 * OkHttp callbacks are handed to [post] and ignored when a newer [connect]
 * has started. [schedule] is the reconnect timer. Both are the main thread
 * in the activity.
 */
class HubSocket(
    url: String,
    private val client: OkHttpClient = HubSettings.newClient(),
    private val frameId: String = HubSettings.FRAME_ID,
    private val appVersion: String = HubSettings.APP_VERSION,
    private val screen: Screen = Screen(HubSettings.SCREEN_WIDTH, HubSettings.SCREEN_HEIGHT),
    private val post: (Runnable) -> Unit,
    private val schedule: (Long, Runnable) -> Unit,
    private val backoff: ReconnectBackoff = ReconnectBackoff(),
) {
    var onUpdate: ((LinkStatus, Int) -> Unit)? = null
    var onConfig: ((Message.Config) -> Unit)? = null
    var onSnapshot: ((List<EntityState>) -> Unit)? = null
    var onForecast: ((List<ForecastReport>) -> Unit)? = null
    var onCalendar: ((List<CalendarEvent>) -> Unit)? = null
    var onDelta: ((List<EntityState>) -> Unit)? = null
    var onAck: ((Message.Ack) -> Unit)? = null
    var onAssistant: ((Message.Assistant) -> Unit)? = null
    var onMessageShow: ((Message.MessageShow) -> Unit)? = null
    var onMessageClear: ((Message.MessageClear) -> Unit)? = null

    var status: LinkStatus = LinkStatus.Disconnected
        private set

    var entityCount: Int = 0
        private set

    private var endpoint = url
    private val entityIds = linkedSetOf<String>()
    private var generation = 0
    private var socket: WebSocket? = null
    private var userClosed = false
    private var hold = false
    private var inbound = SeqGate()
    private var outbound = SeqGate()

    /** Dial [next]. A socket that is already connected to that URL stays up. */
    fun retarget(next: String) {
        val steady = next == endpoint && socket != null && status == LinkStatus.Connected
        endpoint = next
        if (steady) {
            return
        }
        connect()
    }

    /** Discovery has started and no hub URL is known yet. */
    fun showConnecting() {
        entityIds.clear()
        publish(LinkStatus.Connecting, 0)
    }

    fun connect() {
        val previous = socket
        val gen = ++generation
        userClosed = false
        hold = false
        inbound = SeqGate()
        outbound = SeqGate()
        entityIds.clear()
        socket = null
        previous?.close(NORMAL_CLOSE, null)
        publish(LinkStatus.Connecting, 0)
        val request = Request.Builder().url(endpoint).build()
        socket = client.newWebSocket(request, listener(gen))
    }

    fun close() {
        userClosed = true
        hold = true
        generation += 1
        val current = socket
        socket = null
        current?.close(NORMAL_CLOSE, "bye")
        publish(LinkStatus.Disconnected, 0)
    }

    fun isIdle(): Boolean = socket == null && client.connectionPool.connectionCount() == 0

    /**
     * Send a command on the open socket. Call this on the same thread as [post].
     * Returns false when there is no socket, and the caller should revert.
     */
    fun sendCommand(command: Message.Command): Boolean = send(command)

    /** A frame-local gesture the hub should publish on the event stream. */
    fun sendEvent(event: Message.Event): Boolean = send(event)

    fun sendMessageAck(id: String): Boolean = send(Message.MessageAck(id))

    private fun send(message: Message): Boolean {
        val current = socket ?: return false
        val envelope = Envelope(
            v = PROTOCOL_VERSION,
            seq = outbound.issue(),
            message = message,
        )
        return current.send(ProtocolJson.toJson(envelope).toString())
    }

    private fun listener(gen: Int): WebSocketListener {
        var settled = false
        return object : WebSocketListener() {
            override fun onOpen(webSocket: WebSocket, response: Response) {
                dispatch(gen) {
                    backoff.reset()
                    val hello = Envelope(
                        v = PROTOCOL_VERSION,
                        seq = outbound.issue(),
                        message = Message.Hello(
                            frameId = frameId,
                            appVersion = appVersion,
                            protocolVersion = PROTOCOL_VERSION,
                            screen = screen,
                            features = listOf(FEATURE_REST, FEATURE_ENTITY_UNITS),
                        ),
                    )
                    val sent = webSocket.send(ProtocolJson.toJson(hello).toString())
                    if (!sent) {
                        settle(webSocket, reconnect = true)
                        return@dispatch
                    }
                    socket = webSocket
                    publish(LinkStatus.Connected, 0)
                }
            }

            override fun onMessage(webSocket: WebSocket, text: String) {
                dispatch(gen) { onText(webSocket, text) }
            }

            override fun onClosing(webSocket: WebSocket, code: Int, reason: String) {
                webSocket.close(code, null)
                dispatch(gen) { settle(webSocket, reconnect = !hold && !userClosed) }
            }

            override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
                dispatch(gen) { settle(webSocket, reconnect = !hold && !userClosed) }
            }

            override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                dispatch(gen) { settle(webSocket, reconnect = !hold && !userClosed) }
            }

            private fun onText(webSocket: WebSocket, text: String) {
                val envelope = try {
                    ProtocolJson.parseFromHub(text)
                } catch (err: ProtocolException) {
                    when {
                        err.message?.contains("unsupported protocol version") == true -> {
                            hold = true
                            webSocket.close(NORMAL_CLOSE, "version")
                            settle(webSocket, reconnect = false)
                        }
                        err.message == "wrong_direction" -> {
                            webSocket.close(NORMAL_CLOSE, "wrong_direction")
                            settle(webSocket, reconnect = true)
                        }
                    }
                    return
                }
                if (!inbound.observe(envelope.seq)) {
                    webSocket.close(NORMAL_CLOSE, "seq_gap")
                    settle(webSocket, reconnect = true)
                    return
                }
                when (val message = envelope.message) {
                    is Message.Snapshot -> {
                        entityIds.clear()
                        message.entities.forEach { entityIds.add(it.id) }
                        publish(LinkStatus.Connected, entityIds.size)
                        onSnapshot?.invoke(message.entities)
                    }
                    is Message.EntityDelta -> {
                        message.entities.forEach { entityIds.add(it.id) }
                        publish(LinkStatus.Connected, entityIds.size)
                        onDelta?.invoke(message.entities)
                    }
                    is Message.Config -> onConfig?.invoke(message)
                    is Message.Forecast -> onForecast?.invoke(message.reports)
                    is Message.Calendar -> onCalendar?.invoke(message.events)
                    is Message.Ack -> onAck?.invoke(message)
                    is Message.Assistant -> onAssistant?.invoke(message)
                    is Message.MessageShow -> onMessageShow?.invoke(message)
                    is Message.MessageClear -> onMessageClear?.invoke(message)
                    is Message.Error -> if (
                        message.code == ErrorCode.VersionMismatch ||
                        message.code == ErrorCode.InconsistentVersion
                    ) {
                        hold = true
                        webSocket.close(NORMAL_CLOSE, message.code.wire)
                        settle(webSocket, reconnect = false)
                    }
                    else -> Unit
                }
            }

            private fun settle(webSocket: WebSocket, reconnect: Boolean) {
                if (settled || gen != generation) {
                    return
                }
                settled = true
                if (socket === webSocket || socket == null) {
                    socket = null
                }
                publish(LinkStatus.Disconnected, 0)
                if (!reconnect) {
                    return
                }
                val delay = backoff.nextDelayMs()
                schedule(delay, Runnable {
                    if (generation == gen && !userClosed && !hold) {
                        connect()
                    }
                })
            }
        }
    }

    private fun dispatch(gen: Int, block: () -> Unit) {
        post(Runnable {
            if (gen != generation) {
                return@Runnable
            }
            block()
        })
    }

    private fun publish(next: LinkStatus, count: Int) {
        status = next
        entityCount = count
        onUpdate?.invoke(next, count)
    }

    private companion object {
        const val NORMAL_CLOSE = 1000
    }
}
