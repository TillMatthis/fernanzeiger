package de.tillmaessen.fernanzeiger.assistant

import android.app.Activity
import android.graphics.Typeface
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import de.tillmaessen.fernanzeiger.R
import kotlin.math.roundToInt

/**
 * Hidden rig bench. Presets, sequences, tile colours, and one slider per numeric param.
 * The eyes keep an FPS readout. Reach it with a long-press on an assistant tile, or on
 * the link dot at the top of the rail when no such tile is on the page.
 */
class AssistantDebugActivity : Activity() {
    private lateinit var eyes: AssistantView
    private var writing = false
    private val presetButtons = LinkedHashMap<String, Button>()
    private val tileButtons = LinkedHashMap<String, Button>()
    private val shapeButtons = LinkedHashMap<String, Button>()
    private val sliders = ArrayList<Slider>()
    private lateinit var nightButton: Button
    private lateinit var boardButton: Button
    private lateinit var blinkButton: Button
    private lateinit var saccadeButton: Button
    private lateinit var wanderButton: Button
    private lateinit var fillFromButton: Button

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enterImmersive()
        val density = resources.displayMetrics.density
        val side = minOf(dp(368), (resources.displayMetrics.heightPixels * 0.92f).toInt())

        eyes = AssistantView(this)
        eyes.showFps = true

        val controls = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(12), dp(12), dp(12), dp(24))
        }
        controls.addView(header(getString(R.string.assistant_debug_title)))
        controls.addView(chip(getString(R.string.assistant_close)) { finish() })

        controls.addView(header(getString(R.string.assistant_presets)))
        controls.addView(horizontal(eyes.presetNames().map { name ->
            chip(name) {
                eyes.applyPreset(name)
                refresh()
            }.also { presetButtons[name] = it }
        }))

        controls.addView(header(getString(R.string.assistant_sequences)))
        controls.addView(horizontal(eyes.sequenceNames().map { name ->
            chip(name) {
                eyes.playSequence(name)
                refresh()
            }
        }))

        controls.addView(header(getString(R.string.assistant_tile)))
        controls.addView(horizontal(eyes.tileNames().map { name ->
            chip(name) {
                eyes.setTile(name)
                refresh()
            }.also { tileButtons[name] = it }
        }))

        nightButton = chip(getString(R.string.assistant_night)) {
            eyes.setNight(!eyes.runtime.night)
            refresh()
        }
        boardButton = chip(getString(R.string.assistant_board)) {
            eyes.setBoardEyes(!eyes.runtime.boardEyes)
            refresh()
        }
        blinkButton = chip(getString(R.string.assistant_blink)) {
            eyes.setIdle(blink = !eyes.runtime.blinkEnabled)
            refresh()
        }
        saccadeButton = chip(getString(R.string.assistant_saccade)) {
            eyes.setIdle(saccade = !eyes.runtime.saccadeEnabled)
            refresh()
        }
        wanderButton = chip(getString(R.string.assistant_wander)) {
            eyes.setIdle(wander = !eyes.runtime.wanderEnabled)
            refresh()
        }
        controls.addView(header(getString(R.string.assistant_idle)))
        controls.addView(horizontal(listOf(nightButton, boardButton, blinkButton, saccadeButton, wanderButton)))

        controls.addView(header(getString(R.string.assistant_params)))
        controls.addView(horizontal(eyes.shapeNames().map { name ->
            chip(name) {
                eyes.setShape(name)
                refresh()
            }.also { shapeButtons[name] = it }
        }))
        fillFromButton = chip(getString(R.string.assistant_fill_from)) {
            val next = if (eyes.currentFillFrom() == "top") "bottom" else "top"
            eyes.setFillFrom(next)
            refresh()
        }
        controls.addView(fillFromButton)

        for (spec in PARAMS) {
            val label = TextView(this).apply {
                setTextColor(0xFFF6EFD3.toInt())
                textSize = 12f
                typeface = Typeface.MONOSPACE
            }
            val bar = SeekBar(this).apply { max = 1000 }
            val slider = Slider(spec, label, bar)
            bar.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                    if (!fromUser || writing) {
                        return
                    }
                    eyes.setRigParam(spec.key, spec.from(progress))
                    label.text = slider.caption(eyes.rigParam(spec.key))
                }

                override fun onStartTrackingTouch(seekBar: SeekBar?) = Unit

                override fun onStopTrackingTouch(seekBar: SeekBar?) = Unit
            })
            controls.addView(label)
            controls.addView(bar)
            sliders.add(slider)
        }

        val scroll = ScrollView(this).apply {
            isVerticalScrollBarEnabled = false
            addView(controls)
        }
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setBackgroundColor(0xFF12151C.toInt())
            gravity = Gravity.CENTER_VERTICAL
        }
        row.addView(
            eyes,
            LinearLayout.LayoutParams(side, side).apply {
                marginStart = (16 * density).toInt()
                marginEnd = (8 * density).toInt()
            },
        )
        row.addView(scroll, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))
        setContentView(row)
        eyes.postDelayed({ refresh() }, 50)
    }

    private fun refresh() {
        writing = true
        val preset = eyes.runtime.activePreset
        for ((name, button) in presetButtons) {
            mark(button, name == preset)
        }
        val tile = eyes.runtime.tileState
        for ((name, button) in tileButtons) {
            mark(button, name == tile)
        }
        val shape = eyes.currentShape()
        for ((name, button) in shapeButtons) {
            mark(button, name == shape)
        }
        mark(nightButton, eyes.runtime.night)
        mark(boardButton, eyes.runtime.boardEyes)
        mark(blinkButton, eyes.runtime.blinkEnabled)
        mark(saccadeButton, eyes.runtime.saccadeEnabled)
        mark(wanderButton, eyes.runtime.wanderEnabled)
        mark(fillFromButton, eyes.currentFillFrom() == "top")
        fillFromButton.text = if (eyes.currentFillFrom() == "top") {
            getString(R.string.assistant_fill_top)
        } else {
            getString(R.string.assistant_fill_bottom)
        }
        for (slider in sliders) {
            val value = eyes.rigParam(slider.spec.key)
            slider.label.text = slider.caption(value)
            slider.bar.progress = slider.spec.toProgress(value)
        }
        writing = false
    }

    private fun header(text: String): TextView {
        return TextView(this).apply {
            this.text = text
            setTextColor(0xFFA99E84.toInt())
            textSize = 12f
            typeface = Typeface.DEFAULT_BOLD
            setPadding(0, dp(14), 0, dp(6))
        }
    }

    private fun chip(text: String, onClick: () -> Unit): Button {
        return Button(this).apply {
            this.text = text
            transformationMethod = null
            textSize = 12f
            isAllCaps = false
            minimumWidth = 0
            minWidth = 0
            minimumHeight = dp(36)
            minHeight = dp(36)
            setPadding(dp(12), 0, dp(12), 0)
            setOnClickListener { onClick() }
            mark(this, false)
        }
    }

    private fun horizontal(buttons: List<Button>): android.widget.HorizontalScrollView {
        val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        for (button in buttons) {
            row.addView(
                button,
                LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    dp(36),
                ).apply { marginEnd = dp(6) },
            )
        }
        return android.widget.HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(row)
        }
    }

    private fun mark(button: Button, on: Boolean) {
        button.setBackgroundColor(if (on) 0xFFFFB249.toInt() else 0xFF2B2F38.toInt())
        button.setTextColor(if (on) 0xFF12151C.toInt() else 0xFFF6EFD3.toInt())
    }

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).roundToInt()

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            enterImmersive()
        }
    }

    @Suppress("DEPRECATION")
    private fun enterImmersive() {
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

private data class ParamSpec(val key: String, val min: Float, val max: Float) {
    fun toProgress(value: Float): Int {
        val span = (max - min).coerceAtLeast(0.0001f)
        return ((value - min) / span * 1000f).roundToInt().coerceIn(0, 1000)
    }

    fun from(progress: Int): Float = min + (max - min) * (progress / 1000f)
}

private class Slider(val spec: ParamSpec, val label: TextView, val bar: SeekBar) {
    fun caption(value: Float): String {
        val shown = if (spec.max - spec.min > 5f) {
            ((value * 10f).roundToInt() / 10f).toString()
        } else {
            ((value * 100f).roundToInt() / 100f).toString()
        }
        return "${spec.key}  $shown"
    }
}

private val PARAMS = listOf(
    ParamSpec("w", 4f, 140f),
    ParamSpec("h", 4f, 260f),
    ParamSpec("radius", 0.2f, 1f),
    ParamSpec("rotation", -30f, 30f),
    ParamSpec("offsetX", -40f, 40f),
    ParamSpec("offsetY", -40f, 40f),
    ParamSpec("fill", 0f, 1f),
    ParamSpec("fillCut", -30f, 30f),
    ParamSpec("outline", 0f, 24f),
    ParamSpec("squashX", 0.5f, 1.5f),
    ParamSpec("squashY", 0.15f, 1.5f),
    ParamSpec("pairX", 0f, 1f),
    ParamSpec("pairY", 0f, 1f),
    ParamSpec("spacing", 0f, 1.5f),
)
