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
import android.widget.Toast
import de.tillmaessen.fernanzeiger.proto.Message
import de.tillmaessen.fernanzeiger.proto.Screen

/** Landscape panel. The frame discovers the hub, or dials a saved URL. */
class FrameActivity : Activity() {
    private val board = TileBoard()
    private val throttle = SliderThrottle()
    private var hub: HubSocket? = null
    private var discovery: HubDiscovery? = null
    private var frame: FrameView? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        enterImmersiveMode()
        val view = FrameView(this)
        view.setOnLongClickListener {
            showHubDialog()
            true
        }
        view.onToggle = { id ->
            send(board.toggle(id))
            showTiles()
        }
        view.onDragStart = { id ->
            throttle.reset()
            board.beginDrag(id)
            showTiles()
        }
        view.onDragCancel = { id ->
            board.endDrag(id)
            throttle.reset()
            showTiles()
        }
        view.onBrightness = { id, value, release ->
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
            showTiles()
        }
        frame = view
        setContentView(view)
        openLink()
    }

    override fun onDestroy() {
        discovery?.stop()
        discovery = null
        hub?.close()
        hub = null
        super.onDestroy()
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
            }
            view.linkStatus = status
            showTiles()
        }
        socket.onConfig = { config ->
            board.applyConfig(config.tiles)
            showTiles()
        }
        socket.onSnapshot = { entities ->
            board.applySnapshot(entities)
            showTiles()
        }
        socket.onDelta = { entities ->
            board.applyDelta(entities)
            showTiles()
        }
        socket.onAck = { ack ->
            board.onAck(ack.requestId, ack.ok)
            showTiles()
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
        }
    }

    private fun showTiles() {
        frame?.tiles = board.tiles()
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
