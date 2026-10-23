package de.tillmaessen.fernanzeiger.assistant

/**
 * Template and runtime clock choice.
 * `auto` follows the preset `clockMode`. `small`, `large`, and `hidden` force a scale.
 */
enum class ClockOption {
    AUTO,
    LARGE,
    SMALL,
    HIDDEN,
    ;

    companion object {
        fun parse(raw: String?): ClockOption? {
            return when (raw?.trim()?.lowercase()) {
                "auto" -> AUTO
                "large" -> LARGE
                "small" -> SMALL
                "hidden" -> HIDDEN
                else -> null
            }
        }
    }
}

/** A pair move released now or after the clock has started to scale. */
data class ClockCommand(
    val x: Float,
    val y: Float,
    val scale: Float,
    val transition: TransitionSpec,
)

/**
 * The habitat clock scales at a fixed bottom-left anchor.
 * small→hidden finishes in 180 ms, before a message bubble starts.
 */
class HabitatClock(private val doc: AssistantMotion) {
    val scale = FloatChannel(doc.habitat.layout("small").clockScale)
    val opacity = FloatChannel(doc.habitat.layout("small").clockOpacity)
    var layoutName: String = "small"
        private set
    var locksPair: Boolean = false
        private set

    private var template = ClockOption.AUTO
    private var override: ClockOption? = null
    private var placed = false
    private val waiting = ArrayList<Waiting>()

    private data class Waiting(val at: Long, val command: ClockCommand)

    fun templateOption(): ClockOption = template

    fun resolve(presetMode: String?, tile: String): String {
        val forced = forceName(override) ?: forceName(template)
        if (forced != null && doc.habitat.layouts.containsKey(forced)) {
            return forced
        }
        val asked = presetMode?.takeIf { doc.habitat.layouts.containsKey(it) }
            ?: doc.clockModeByState[tile]?.takeIf { doc.habitat.layouts.containsKey(it) }
            ?: "small"
        return asked
    }

    fun wanderBox(): FloatArray? {
        val layout = doc.habitat.layout(layoutName)
        val x0 = layout.wanderX0 ?: return null
        val x1 = layout.wanderX1 ?: return null
        val y0 = layout.wanderY0 ?: return null
        val y1 = layout.wanderY1 ?: return null
        return floatArrayOf(x0, x1, y0, y1)
    }

    fun setTemplate(option: ClockOption, presetMode: String?, tile: String, now: Long): List<ClockCommand> {
        if (template == option && placed) {
            return emptyList()
        }
        template = option
        return retarget(resolve(presetMode, tile), now)
    }

    fun setOverride(option: ClockOption?, presetMode: String?, tile: String, now: Long): List<ClockCommand> {
        override = if (option == null || option == ClockOption.AUTO) null else option
        return retarget(resolve(presetMode, tile), now)
    }

    fun followPreset(presetMode: String?, tile: String, now: Long): List<ClockCommand> {
        override = null
        return retarget(resolve(presetMode, tile), now)
    }

    fun applyNamed(mode: String?, tile: String, now: Long): List<ClockCommand> {
        if (mode.isNullOrBlank()) {
            return emptyList()
        }
        override = null
        return retarget(resolve(mode, tile), now)
    }

    fun pump(now: Long): List<ClockCommand> {
        if (waiting.isEmpty()) {
            return emptyList()
        }
        val due = ArrayList<ClockCommand>()
        val keep = ArrayList<Waiting>()
        for (item in waiting) {
            if (item.at <= now) due.add(item.command) else keep.add(item)
        }
        waiting.clear()
        waiting.addAll(keep)
        return due
    }

    fun sync(now: Long) {
        scale.sync(now)
        opacity.sync(now)
    }

    fun integrate(dt: Float) {
        scale.integrate(dt)
        opacity.integrate(dt)
    }

    fun snap() {
        scale.snap()
        opacity.snap()
        waiting.clear()
    }

    fun settled(): Boolean = waiting.isEmpty() && scale.settled() && opacity.settled()

    fun nextDeadline(now: Long): Long {
        var whenMs = Long.MAX_VALUE
        for (item in waiting) {
            if (item.at > now) whenMs = minOf(whenMs, item.at)
        }
        return whenMs
    }

    private fun retarget(name: String, now: Long): List<ClockCommand> {
        val layout = doc.habitat.layout(name)
        if (!placed) {
            place(layout, name)
            return listOf(pairCommand(layout))
        }
        if (layoutName == name) {
            return emptyList()
        }
        waiting.clear()
        val move = pick(layoutName, name)
        layoutName = name
        locksPair = name == "large"
        val clockAt = now + move.clockDelayMs
        scale.retarget(layout.clockScale, move.scale, clockAt)
        opacity.retarget(layout.clockOpacity, move.opacity, clockAt)
        val pairAt = now + move.pairDelayMs
        val command = pairCommand(layout)
        if (pairAt <= now) {
            return listOf(command)
        }
        waiting.add(Waiting(pairAt, command))
        return emptyList()
    }

    private fun pairCommand(layout: HabitatLayout): ClockCommand {
        return ClockCommand(
            x = layout.pairX,
            y = layout.pairY,
            scale = layout.pairScale,
            transition = doc.transition("pairX", null),
        )
    }

    private fun place(layout: HabitatLayout, name: String) {
        scale.retarget(layout.clockScale, MotionDefaults.SETTLE, 0L)
        opacity.retarget(layout.clockOpacity, MotionDefaults.SETTLE, 0L)
        scale.snap()
        opacity.snap()
        layoutName = name
        locksPair = name == "large"
        placed = true
        waiting.clear()
    }

    private fun pick(from: String, to: String): ClockMove {
        val moves = doc.clockMoves
        return moves["$from->$to"] ?: moves["default"] ?: ClockMove()
    }

    private fun forceName(option: ClockOption?): String? {
        return when (option) {
            null, ClockOption.AUTO -> null
            ClockOption.LARGE -> "large"
            ClockOption.SMALL -> "small"
            ClockOption.HIDDEN -> "hidden"
        }
    }
}
