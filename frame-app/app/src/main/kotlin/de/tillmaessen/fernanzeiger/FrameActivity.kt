package de.tillmaessen.fernanzeiger

import android.app.Activity
import android.app.AlertDialog
import android.net.nsd.NsdManager
import android.net.wifi.WifiManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.View
import android.view.WindowManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.Toast
import de.tillmaessen.fernanzeiger.assistant.AssistantDebugActivity
import de.tillmaessen.fernanzeiger.assistant.AssistantView
import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.proto.Screen
import de.tillmaessen.fernanzeiger.template.EntityRef
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.WidgetSpec

/** Landscape panel. The frame discovers the hub, or dials a saved URL. */
class FrameActivity : Activity() {
    private val board = TileBoard()
    private val climate = ClimateBoard()
    private val scenes = SceneBoard()
    private val covers = CoverBoard()
    private val filters = CalendarFilters()
    private val nav = PanelNav()
    private var weather = emptyList<de.tillmaessen.fernanzeiger.proto.ForecastReport>()
    private var events = emptyList<de.tillmaessen.fernanzeiger.proto.CalendarEvent>()
    private val throttle = SliderThrottle()
    private val handler = Handler(Looper.getMainLooper())
    private val refresh = Runnable { show() }
    private var hub: HubSocket? = null
    private var discovery: HubDiscovery? = null
    private var frame: FrameView? = null
    private var assistant: AssistantView? = null
    private var takeover: MessageTakeover? = null
    private var takeoverId: String? = null
    private         val idle = Runnable {
        filters.idle(nav.template?.pages.orEmpty())
        if (nav.goIdle()) {
            show()
        }
        scheduleIdle()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        enterImmersiveMode()
        val view = FrameView(this)
        view.onToggle = { widget ->
            noteTouch()
            send(board.toggle(widget))
            show()
        }
        view.onPreset = preset@{ widget, percent ->
            noteTouch()
            val id = widget.entityId() ?: return@preset
            send(board.commitBrightness(id, TileBoard.fromPercent(percent)))
            show()
        }
        view.onScene = { id ->
            noteTouch()
            send(scenes.activate(id, android.os.SystemClock.uptimeMillis()))
            handler.postDelayed(refresh, SceneBoard.FLASH_MS + 50L)
            show()
        }
        view.onCover = { op, ids ->
            noteTouch()
            ids.forEach { id -> send(covers.command(op, id)) }
            show()
        }
        view.onOpenOverlay = { key ->
            noteTouch()
            nav.openOverlay(key)
            show()
        }
        view.onCloseOverlay = {
            noteTouch()
            nav.closeOverlay()
            show()
        }
        view.onOpenDetails = { key ->
            noteTouch()
            nav.openDetails(key)
            show()
        }
        view.onCloseDetails = {
            noteTouch()
            nav.closeDetails()
            show()
        }
        view.onPage = { id ->
            noteTouch()
            filters.leave(nav.template?.page(nav.pageId))
            nav.openPage(id)
            show()
        }
        view.onOverview = {
            noteTouch()
            filters.leave(nav.template?.page(nav.pageId))
            nav.openOverview()
            show()
        }
        view.onOpenHeat = { id ->
            noteTouch()
            nav.openHeat(id)
            show()
        }
        view.onHeatDragStart = { id ->
            noteTouch()
            throttle.reset()
            climate.beginDrag(id)
            show()
        }
        view.onHeatDragCancel = { id ->
            climate.endDrag(id)
            throttle.reset()
            show()
        }
        view.onHeatTarget = { id, value, release ->
            noteTouch()
            val now = android.os.SystemClock.uptimeMillis()
            if (!release) {
                climate.preview(id, value)
                val sample = throttle.onMove(now, value)
                if (sample != null) {
                    send(climate.setTarget(id, sample))
                }
            } else {
                climate.endDrag(id)
                send(climate.setTarget(id, throttle.onRelease(now, value)))
                throttle.reset()
            }
            show()
        }
        view.onHeatMode = { id, mode ->
            noteTouch()
            send(climate.setMode(id, mode))
            show()
        }
        view.onWeekFilter = { pageId, filterId ->
            noteTouch()
            filters.select(pageId, filterId)
            show()
        }
        view.onDragStart = { id ->
            noteTouch()
            throttle.reset()
            board.beginDrag(id)
            show()
        }
        view.onDragCancel = { id ->
            board.endDrag(id)
            throttle.reset()
            show()
        }
        view.onBrightness = { id, value, release ->
            noteTouch()
            val now = android.os.SystemClock.uptimeMillis()
            if (!release) {
                board.preview(id, value)
                val sample = throttle.onMove(now, value)
                if (sample != null) {
                    send(board.commitBrightness(id, sample))
                }
            } else {
                board.endDrag(id)
                send(board.commitBrightness(id, throttle.onRelease(now, value)))
                throttle.reset()
            }
            show()
        }
        view.onConfigureHub = { showHubDialog() }
        view.onUserTouch = { noteTouch() }
        view.onOpenAssistant = { openAssistantDebug() }
        frame = view
        val eyes = AssistantView(this)
        eyes.visibility = View.GONE
        eyes.onOpenDebug = { openAssistantDebug() }
        assistant = eyes
        val cover = MessageTakeover(this)
        cover.visibility = View.GONE
        takeover = cover
        val root = FrameLayout(this)
        root.addView(view, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        root.addView(eyes, FrameLayout.LayoutParams(0, 0))
        root.addView(cover, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        view.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ -> placeAssistant() }
        setContentView(root)
        TemplateCache.read(this)?.let { applyTemplate(it) }
        openLink()
    }

    private fun openLink() {
        discovery?.stop()
        discovery = null
        hub?.close()
        val view = frame ?: return
        val socket = newHub("")
        hub = socket
        socket.onUpdate = { status, _ ->
            if (status != LinkStatus.Connected) {
                board.dropPending()
                scenes.dropPending()
            }
            view.linkStatus = status
            show()
        }
        socket.onConfig = config@{ config ->
            val template = config.template ?: return@config
            TemplateCache.write(this, template)
            applyTemplate(template)
        }
        socket.onSnapshot = { entities ->
            board.applySnapshot(entities)
            climate.applySnapshot(entities)
            scenes.applySnapshot(entities)
            covers.applySnapshot(entities)
            show()
        }
        socket.onDelta = { entities ->
            board.applyDelta(entities)
            climate.applyDelta(entities)
            scenes.applyDelta(entities)
            covers.applyDelta(entities)
            show()
        }
        socket.onAssistant = { cue ->
            assistant?.applyAssistant(cue.preset, cue.sequence, cue.look?.x?.toFloat(), cue.look?.y?.toFloat(), cue.clock?.wire)
        }
        socket.onMessageShow = { message ->
            assistant?.showMessage(message)
            if (message.surface == de.tillmaessen.fernanzeiger.proto.MessageSurface.Takeover) {
                takeoverId = message.id
                takeover?.title = message.title.orEmpty()
                takeover?.text = message.text
                takeover?.onAck = {
                    hub?.sendMessageAck(message.id)
                    hideTakeover(message.id)
                    assistant?.clearMessage(message.id)
                }
                takeover?.visibility = View.VISIBLE
                takeover?.invalidate()
            }
        }
        socket.onMessageClear = { clear ->
            assistant?.clearMessage(clear.id)
            hideTakeover(clear.id)
        }
        assistant?.onMessageAck = { id ->
            hub?.sendMessageAck(id)
            assistant?.clearMessage(id)
            hideTakeover(id)
        }
        assistant?.onTakeover = { message ->
            takeoverId = message.id
        }
        socket.onAck = { ack ->
            board.onAck(ack.requestId, ack.ok)
            climate.onAck(ack.requestId, ack.ok)
            scenes.onAck(ack.requestId, ack.ok)
            show()
        }
        socket.onForecast = { reports ->
            weather = reports
            show()
        }
        socket.onCalendar = { rows ->
            events = rows
            show()
        }
        val manual = HubPrefs.read(this).trim()
        if (manual.isNotEmpty()) {
            socket.retarget(manual)
            return
        }
        socket.showConnecting()
        val nsd = getSystemService(NSD_SERVICE) as? NsdManager ?: return
        val wifi = applicationContext.getSystemService(WIFI_SERVICE) as? WifiManager
        val found = HubDiscovery(nsd, wifi, { runnable -> runOnUiThread(runnable); Unit }) { url ->
            if (HubPrefs.read(this).trim().isEmpty()) {
                socket.retarget(url)
            }
        }
        discovery = found
        found.start()
    }

    private fun showHubDialog() {
        val input = EditText(this)
        val pad = (16 * resources.displayMetrics.density).toInt()
        input.setPadding(pad, pad, pad, pad)
        input.setSingleLine(true)
        input.hint = getString(R.string.hub_address_hint)
        input.setText(HubPrefs.read(this))
        val dialog = AlertDialog.Builder(this)
            .setTitle(R.string.hub_address_title)
            .setMessage(R.string.hub_address_message)
            .setView(input)
            .setPositiveButton(R.string.hub_address_save, null)
            .setNegativeButton(R.string.hub_address_cancel, null)
            .create()
        dialog.show()
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            val text = input.text?.toString().orEmpty()
            if (!HubAddress.isManualUrl(text)) {
                Toast.makeText(this, R.string.hub_address_invalid, Toast.LENGTH_SHORT).show()
                return@setOnClickListener
            }
            HubPrefs.write(this, text)
            dialog.dismiss()
            openLink()
        }
    }

    private fun send(command: Message.Command?) {
        val message = command ?: return
        if (hub?.sendCommand(message) != true) {
            board.onAck(message.requestId, ok = false)
            climate.onAck(message.requestId, ok = false)
            scenes.onAck(message.requestId, ok = false)
        }
    }

    private fun applyTemplate(template: FrameTemplate) {
        nav.applyTemplate(template)
        board.applyTemplate(template)
        nav.touch(android.os.SystemClock.uptimeMillis())
        scheduleIdle()
        show()
    }

    private fun noteTouch() {
        nav.touch(android.os.SystemClock.uptimeMillis())
        scheduleIdle()
    }

    private fun scheduleIdle() {
        handler.removeCallbacks(idle)
        val timeout = nav.timeoutMs()
        if (timeout > 0L) {
            handler.postDelayed(idle, timeout)
        }
    }

    private fun show() {
        val view = frame ?: return
        val template = nav.template
        val filtersNow = template?.pages?.associate { page -> page.id to filters.current(page) }.orEmpty()
        view.picture = PanelPicture(
            template = template,
            pageId = nav.pageId,
            overview = nav.overview,
            overlayKey = nav.overlayKey,
            detailsKey = nav.detailsKey,
            faces = board.faces(template),
            feed = PanelFeed(
                weather = weather,
                events = events,
                climates = climate.faces(),
                covers = covers.faces(),
                sceneNames = scenes.names(),
                flashing = scenes.flashing(android.os.SystemClock.uptimeMillis()),
                weekFilters = filtersNow,
                calendars = template?.calendars.orEmpty(),
            ),
        )
        placeAssistant()
    }

    private fun placeAssistant() {
        val eyes = assistant ?: return
        val view = frame ?: return
        val template = nav.template
        val page = if (nav.overview || nav.overlayKey != null || nav.detailsKey != null) {
            null
        } else {
            template?.page(nav.pageId)
        }
        val widget = page?.widgets?.firstOrNull { PanelHit.opensAssistant(it.kind) }
        if (widget == null || view.width == 0 || view.height == 0) {
            if (eyes.visibility != View.GONE) {
                eyes.visibility = View.GONE
            }
            return
        }
        val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
        val space = PanelSpace.of(view.width, view.height)
        val width = (box.width * space.scale).toInt().coerceAtLeast(1)
        val height = (box.height * space.scale).toInt().coerceAtLeast(1)
        val left = (space.dx + box.left * space.scale).toInt()
        val top = (space.dy + box.top * space.scale).toInt()
        val params = eyes.layoutParams as? FrameLayout.LayoutParams
            ?: FrameLayout.LayoutParams(width, height)
        if (params.width != width || params.height != height || params.leftMargin != left || params.topMargin != top) {
            params.width = width
            params.height = height
            params.leftMargin = left
            params.topMargin = top
            eyes.layoutParams = params
        }
        if (eyes.visibility != View.VISIBLE) {
            eyes.visibility = View.VISIBLE
        }
        eyes.setIdle(wander = widget.optionBool("wander", true))
        eyes.tapWidgetId = widget.id
        eyes.setTemplateClock(widget.optionText("clock"))
        eyes.onShortTap = {
            hub?.sendEvent(Message.Event(name = "tap", widgetId = eyes.tapWidgetId))
        }
    }

    private fun hideTakeover(id: String) {
        if (takeoverId == id) {
            takeoverId = null
            takeover?.visibility = View.GONE
        }
    }

    private fun openAssistantDebug() {
        startActivity(android.content.Intent(this, AssistantDebugActivity::class.java))
    }

    override fun onDestroy() {
        handler.removeCallbacks(idle)
        handler.removeCallbacks(refresh)
        discovery?.stop()
        discovery = null
        hub?.close()
        hub = null
        super.onDestroy()
    }

    private fun newHub(url: String): HubSocket {
        val handler = Handler(Looper.getMainLooper())
        val metrics = resources.displayMetrics
        return HubSocket(
            url = url,
            screen = Screen(
                width = metrics.widthPixels.coerceAtLeast(1),
                height = metrics.heightPixels.coerceAtLeast(1),
            ),
            post = { runnable -> handler.post(runnable); Unit },
            schedule = { delay, task -> handler.postDelayed(task, delay); Unit },
        )
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            enterImmersiveMode()
        }
    }

    @Suppress("DEPRECATION")
    private fun enterImmersiveMode() {
        // WindowInsetsController is API 30. API 23 still uses these flags.
        window.decorView.systemUiVisibility = (
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                or View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                or View.SYSTEM_UI_FLAG_FULLSCREEN
            )
    }
}

private fun WidgetSpec.entityId(): String? = (entity as? EntityRef.One)?.id
