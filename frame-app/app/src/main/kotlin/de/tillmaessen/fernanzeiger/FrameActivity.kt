package de.tillmaessen.fernanzeiger

import android.app.Activity
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.View
import android.view.WindowManager
import de.tillmaessen.fernanzeiger.proto.Screen

/** Landscape panel. The frame dials the hub and shows the link plus entity count. */
class FrameActivity : Activity() {
    private var hub: HubSocket? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        enterImmersiveMode()
        val frame = FrameView(this)
        setContentView(frame)
        val socket = newHub()
        hub = socket
        socket.onUpdate = { status, count ->
            frame.linkStatus = status
            frame.entityCount = count
        }
        socket.connect()
    }

    override fun onDestroy() {
        hub?.close()
        hub = null
        super.onDestroy()
    }

    private fun newHub(): HubSocket {
        val handler = Handler(Looper.getMainLooper())
        val metrics = resources.displayMetrics
        return HubSocket(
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
