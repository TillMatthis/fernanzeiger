package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.proto.NightMode
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import kotlin.math.max

/**
 * When the panel rests. By day the assistant idles after a while without a touch, a cue or a message
 * (doze: the clock big again), then falls asleep and the backlight dims (day sleep, the page stays);
 * in quiet hours (or when the hub says night) the panel sleeps and shows the night face. The first
 * touch on a sleeping panel, by day or night, only wakes it. No drawing and no clock of its own: the
 * caller passes the time.
 * Port of `fz/rest.h`; `design/rest/conformance/rest.json` runs against both.
 */
class Rest {
    enum class State { AWAKE, DOZING, DAY_SLEEP, ASLEEP, AWAKE_AT_NIGHT }

    /** What the caller does to the assistant when the state changes. */
    enum class Event {
        NONE,
        /** preset doest */
        DOZE,
        /** by day: night look on, sequence sleep_close (the page stays, the backlight dims) */
        NAP,
        /** night on, sequence sleep_close */
        SLEEP,
        /** the same without the animation: the panel started in quiet hours */
        SLEEP_NOW,
        /** night off, sequence wake, then wach_neutral */
        WAKE,
        /** a touch ended a doze: preset wach_neutral */
        ROUSE,
    }

    data class Settings(
        val dozeS: Int = DEFAULT_DOZE_S,
        val sleepS: Int = DEFAULT_SLEEP_S,
        val dayBrightness: Int = DEFAULT_DAY_SLEEP_BRIGHTNESS,
        val idleS: Int = 60,
        val quietFromMin: Int = DEFAULT_QUIET_FROM_MIN,
        val quietToMin: Int = DEFAULT_QUIET_TO_MIN,
        val brightness: Int = DEFAULT_SLEEP_BRIGHTNESS,
        val wakeBrightness: Int = DEFAULT_WAKE_BRIGHTNESS,
    ) {
        companion object {
            fun from(template: FrameTemplate): Settings = Settings(
                dozeS = max(0, template.idle.dozeS ?: DEFAULT_DOZE_S),
                sleepS = max(0, template.idle.sleepS ?: DEFAULT_SLEEP_S),
                dayBrightness = template.idle.sleepBrightness ?: DEFAULT_DAY_SLEEP_BRIGHTNESS,
                idleS = max(1, template.idle.timeoutS),
                quietFromMin = template.night.quiet?.fromMin ?: DEFAULT_QUIET_FROM_MIN,
                quietToMin = template.night.quiet?.toMin ?: DEFAULT_QUIET_TO_MIN,
                brightness = template.night.brightness ?: DEFAULT_SLEEP_BRIGHTNESS,
                wakeBrightness = template.night.wakeBrightness ?: DEFAULT_WAKE_BRIGHTNESS,
            )
        }
    }

    /** [swallow]: the touch only woke the panel, so no tap and no drag. */
    data class Touch(val event: Event = Event.NONE, val swallow: Boolean = false)

    var state: State = State.AWAKE
        private set
    private var settings = Settings()
    private var mode = NightMode.Auto
    private var started = false
    private var lastTouchMs = 0L

    val nightFace: Boolean get() = state == State.ASLEEP

    /** The assistant's eyes are asleep (the night rules for messages apply). */
    val asleep: Boolean get() = state == State.ASLEEP

    fun configure(settings: Settings, mode: NightMode) {
        this.settings = settings
        this.mode = mode
    }

    /** A finger went down. [offsetMinutes] says how far local time is ahead of UTC at an instant. */
    fun touch(nowMs: Long, wallMs: Long, offsetMinutes: (Long) -> Int): Touch {
        started = true
        lastTouchMs = nowMs
        val night = quiet(wallMs, offsetMinutes)
        return when (state) {
            State.ASLEEP, State.DAY_SLEEP -> {
                state = if (night) State.AWAKE_AT_NIGHT else State.AWAKE
                Touch(Event.WAKE, swallow = true)
            }
            State.DOZING -> {
                state = if (night) State.AWAKE_AT_NIGHT else State.AWAKE
                Touch(Event.ROUSE)
            }
            State.AWAKE_AT_NIGHT, State.AWAKE -> Touch()
        }
    }

    /**
     * Something other than a touch happened on the panel: a message on the tile, or a cue from the hub.
     * By day it starts the count again and wakes a dozing or sleeping assistant (ROUSE, WAKE). At night
     * it changes nothing but a touched panel's idle time; the caller ignores cues while asleep.
     */
    fun activity(nowMs: Long): Event = when (state) {
        State.ASLEEP -> Event.NONE
        State.DOZING -> {
            lastTouchMs = nowMs
            state = State.AWAKE
            Event.ROUSE
        }
        State.DAY_SLEEP -> {
            lastTouchMs = nowMs
            state = State.AWAKE
            Event.WAKE
        }
        State.AWAKE, State.AWAKE_AT_NIGHT -> {
            lastTouchMs = nowMs
            Event.NONE
        }
    }

    /** Once per tick. */
    fun tick(nowMs: Long, wallMs: Long, offsetMinutes: (Long) -> Int): Event {
        val first = !started
        if (first) {
            started = true
            lastTouchMs = nowMs
        }
        val night = quiet(wallMs, offsetMinutes)
        val since = nowMs - lastTouchMs
        if (night) {
            return when (state) {
                State.AWAKE, State.DOZING, State.DAY_SLEEP -> {
                    state = State.ASLEEP
                    if (first) Event.SLEEP_NOW else Event.SLEEP
                }
                State.AWAKE_AT_NIGHT -> {
                    if (since >= settings.idleS * 1000L) {
                        state = State.ASLEEP
                        Event.SLEEP
                    } else {
                        Event.NONE
                    }
                }
                State.ASLEEP -> Event.NONE
            }
        }
        return when (state) {
            State.ASLEEP, State.AWAKE_AT_NIGHT -> {
                state = State.AWAKE
                lastTouchMs = nowMs
                Event.WAKE
            }
            State.AWAKE -> when {
                sleepDue(since) -> {
                    state = State.DAY_SLEEP
                    Event.NAP
                }
                settings.dozeS > 0 && since >= settings.dozeS * 1000L -> {
                    state = State.DOZING
                    Event.DOZE
                }
                else -> Event.NONE
            }
            State.DOZING -> if (sleepDue(since)) {
                state = State.DAY_SLEEP
                Event.NAP
            } else {
                Event.NONE
            }
            State.DAY_SLEEP -> Event.NONE
        }
    }

    private fun sleepDue(sinceMs: Long): Boolean = settings.sleepS > 0 && sinceMs >= settings.sleepS * 1000L

    /** Backlight percent for the state. */
    fun backlightPercent(): Int = when (state) {
        State.ASLEEP -> settings.brightness
        State.DAY_SLEEP -> settings.dayBrightness
        State.AWAKE_AT_NIGHT -> settings.wakeBrightness
        else -> 100
    }

    /**
     * The next time [tick] could change the state with nobody touching, in the same time base as the
     * touches: the doze, sleep or idle deadline. -1 when only the clock (the quiet window) or a touch can.
     */
    fun nextDeadlineMs(): Long = when (state) {
        State.AWAKE -> {
            val doze = if (settings.dozeS > 0) lastTouchMs + settings.dozeS * 1000L else -1L
            val sleep = if (settings.sleepS > 0) lastTouchMs + settings.sleepS * 1000L else -1L
            when {
                doze < 0 -> sleep
                sleep < 0 -> doze
                else -> minOf(doze, sleep)
            }
        }
        State.DOZING -> if (settings.sleepS > 0) lastTouchMs + settings.sleepS * 1000L else -1L
        State.AWAKE_AT_NIGHT -> lastTouchMs + settings.idleS * 1000L
        else -> -1L
    }

    private fun quiet(wallMs: Long, offsetMinutes: (Long) -> Int): Boolean {
        if (mode == NightMode.On) return true
        if (mode == NightMode.Off) return false
        val local = wallMs + offsetMinutes(wallMs) * 60_000L
        val minute = (Math.floorMod(local, DAY_MS) / 60_000L).toInt()
        val from = settings.quietFromMin
        val to = settings.quietToMin
        if (from == to) return false
        return if (from < to) minute in from until to else minute >= from || minute < to
    }

    companion object {
        const val DEFAULT_DOZE_S = 120
        const val DEFAULT_SLEEP_S = 300
        const val DEFAULT_DAY_SLEEP_BRIGHTNESS = 30
        const val DEFAULT_QUIET_FROM_MIN = 22 * 60
        const val DEFAULT_QUIET_TO_MIN = 7 * 60
        const val DEFAULT_SLEEP_BRIGHTNESS = 10
        const val DEFAULT_WAKE_BRIGHTNESS = 50
        private const val DAY_MS = 86_400_000L
    }
}
