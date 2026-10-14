package de.tillmaessen.fernanzeiger

import android.Manifest
import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.net.nsd.NsdManager
import android.net.wifi.WifiManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.View
import android.view.WindowManager
import android.widget.EditText
import android.widget.Toast
import de.tillmaessen.fernanzeiger.proto.Screen
import java.io.File

/** Landscape panel. The frame discovers the hub, or dials a saved URL. */
class FrameActivity : Activity() {
    private var hub: HubSocket? = null
    private var discovery: HubDiscovery? = null
    private var frame: FrameView? = null
    private var micStop = false
    private var micRunning = false
    private var requestedSource = "MIC"
    private var requestedChannels = 1

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        enterImmersiveMode()
        val view = FrameView(this)
        view.setOnLongClickListener {
            showHubDialog()
            true
        }
        view.onDoubleTap = { startMicTest(rawSource = null, rawChannels = 1) }
        frame = view
        setContentView(view)
        openLink()
        maybeStartMicFromIntent(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        maybeStartMicFromIntent(intent)
    }

    override fun onDestroy() {
        micStop = true
        discovery?.stop()
        discovery = null
        hub?.close()
        hub = null
        super.onDestroy()
    }

    @Suppress("DEPRECATION")
    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode != MIC_PERMISSION_REQUEST) {
            return
        }
        if (grantResults.firstOrNull() == PackageManager.PERMISSION_GRANTED) {
            recordMic()
        } else {
            showMic(publishDenied())
        }
    }

    private fun openLink() {
        discovery?.stop()
        discovery = null
        hub?.close()
        val view = frame ?: return
        val socket = newHub("")
        hub = socket
        socket.onUpdate = { status, count ->
            view.linkStatus = status
            view.entityCount = count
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

    private fun maybeStartMicFromIntent(source: Intent?) {
        val incoming = source ?: return
        if (!incoming.getBooleanExtra(MicLevels.EXTRA, false)) {
            return
        }
        val rawSource = if (incoming.hasExtra(MicLevels.EXTRA_SOURCE)) {
            incoming.getStringExtra(MicLevels.EXTRA_SOURCE)
        } else {
            null
        }
        val rawChannels = incoming.getIntExtra(MicLevels.EXTRA_CHANNELS, 1)
        startMicTest(rawSource, rawChannels)
    }

    /**
     * Debug builds only. Double-tap uses the default mic, mono. The intent extras
     * `mic_source` and `mic_channels` select another source. The choice is kept
     * across the permission dialog and is not reused by a later double-tap.
     */
    private fun startMicTest(rawSource: String?, rawChannels: Int) {
        if (!isDebugBuild()) {
            return
        }
        if (micRunning) {
            return
        }
        if (!MicLevels.isKnownSource(rawSource)) {
            Log.i(MicLevels.TAG, "unknown mic_source=$rawSource; using MIC")
        }
        requestedSource = MicLevels.normalizeSource(rawSource)
        requestedChannels = MicLevels.normalizeChannels(rawChannels)
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), MIC_PERMISSION_REQUEST)
            return
        }
        recordMic()
    }

    private fun recordMic() {
        if (micRunning) {
            return
        }
        micRunning = true
        micStop = false
        val source = requestedSource
        val channels = requestedChannels
        showMic("recording")
        Log.i(
            MicLevels.TAG,
            "recording ${MicLevels.DURATION_MS}ms ${MicLevels.SAMPLE_RATE_HZ}Hz $source channels=$channels pcm16",
        )
        val appContext = applicationContext
        val wavFile = getExternalFilesDir(null)?.let { dir -> File(dir, "mic_test.wav") }
        Thread({
            val line = MicRecorder.record(appContext, source, channels, wavFile) { !micStop }
            runOnUiThread {
                micRunning = false
                if (!isDestroyed) {
                    showMic(line)
                }
            }
        }, MicLevels.TAG).start()
    }

    private fun showMic(line: String) {
        frame?.micLine = line
    }

    private fun publishDenied(): String {
        val line = MicLevels.denied(requestedSource, requestedChannels)
        Log.i(MicLevels.TAG, line)
        return line
    }

    private fun isDebugBuild(): Boolean {
        return (applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE) != 0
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

    private companion object {
        const val MIC_PERMISSION_REQUEST = 41
    }
}
