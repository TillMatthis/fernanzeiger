package de.tillmaessen.fernanzeiger.assistant

import kotlin.math.cos
import kotlin.math.min

/**
 * Rig simulation with no Android types: springs, tweens, shape swaps, idle, sequences.
 * [step] takes a millisecond clock. The first call only arms idle timers.
 */
class RigRuntime(
    document: AssistantMotion,
    seed: Long = 1L,
) {
    var doc: AssistantMotion = document
        private set

    val left = EyePose(document.eye)
    val right = EyePose(document.eye)
    val pairX = FloatChannel(document.pair.pairX)
    val pairY = FloatChannel(document.pair.pairY)
    val spacing = FloatChannel(document.pair.spacing)
    val pairScale = FloatChannel(document.pair.pairScale)
    val clock = HabitatClock(document)
    val saccadeX = FloatChannel(0f)
    val saccadeY = FloatChannel(0f)
    val saccadeR = FloatChannel(0f)

    /** Inner tile size in dp, used to turn [PairSpec.wanderSpeed] into a fraction. */
    var spanXDp: Float = 336f
    var spanYDp: Float = 336f

    var tileState: String = "default"
    var night: Boolean = false
    var boardEyes: Boolean = false
    var blinkEnabled: Boolean = true
    var saccadeEnabled: Boolean = true
    var wanderEnabled: Boolean = true
    /** After sleep_close: hold the pose, drop the z, skip breath. Cleared on wake. */
    var frozen: Boolean = false
        private set
    var activePreset: String? = null
        private set
    var lockPair: Boolean = false
        private set
    var zzSince: Long = -1L
        private set
    var manualUntil: Long = 0L
        private set
    var blinkClosed: Float = 0.15f
        private set

    private val rng = Rng(seed)
    private var residualMs = 0.0
    private var squashBackAt = Long.MAX_VALUE
    private var squashBack = 1f
    val blink = BlinkPlayer(rng)
    val saccade = SaccadePlayer(rng)
    val wander = WanderPlayer(rng, WANDER_EASE)
    val sequence = SequencePlayer()

    private var lastNow = -1L
    var started: Boolean = false
        private set

    init {
        refreshBlinkClosed()
    }

    fun start(now: Long) {
        if (started) {
            return
        }
        started = true
        lastNow = now
        if (activePreset == null && doc.presets.containsKey("wach_neutral")) {
            applyPreset("wach_neutral", now)
            snapAll()
        }
        blink.arm(now, doc.blink)
        saccade.arm(now, doc.saccade)
        wander.arm(now, doc.wander)
    }

    fun setFrozen(on: Boolean) {
        if (frozen == on) {
            return
        }
        frozen = on
        if (on) {
            snapAll()
            zzSince = -1L
        }
    }

    fun step(now: Long) {
        if (!started) {
            start(now)
            return
        }
        if (frozen) {
            lastNow = now
            return
        }
        val from = lastNow
        lastNow = now
        blink.step(now, blinkEnabled && !night, doc.blink, blinkClosed)
        val saccadeSpring = doc.transition("offsetX", null)
        saccade.step(now, saccadeEnabled && !night, doc.saccade, saccadeX, saccadeY, saccadeR, saccadeSpring)
        if (canWander()) {
            val box = clock.wanderBox()
            wander.launch(
                now,
                doc.wander,
                doc.pair.wanderSpeed,
                spanXDp,
                spanYDp,
                pairX,
                pairY,
                doc.transition("pairX", null),
                doc.transition("pairY", null),
                x0 = box?.get(0) ?: WanderPlayer.WANDER_X0,
                x1 = box?.get(1) ?: WanderPlayer.WANDER_X1,
                y0 = box?.get(2) ?: WanderPlayer.WANDER_Y0,
                y1 = box?.get(3) ?: WanderPlayer.WANDER_Y1,
            )
        }
        applyClockCommands(clock.pump(now), now)
        if (now >= squashBackAt) {
            left.retarget("squashY", squashBack, activePreset, now, doc)
            right.retarget("squashY", squashBack, activePreset, now, doc)
            squashBackAt = Long.MAX_VALUE
        }
        sequence.pump(now)
        left.sync(now)
        right.sync(now)
        pairX.sync(now)
        pairY.sync(now)
        spacing.sync(now)
        pairScale.sync(now)
        clock.sync(now)
        saccadeX.sync(now)
        saccadeY.sync(now)
        saccadeR.sync(now)
        if (from < 0L) {
            return
        }
        var budget = (now - from).toDouble().coerceIn(0.0, RigTiming.DT_CAP_MS.toDouble()) + residualMs
        while (budget + 1e-9 >= RigTiming.SUBSTEP_MS) {
            integrateAll(RigTiming.SUBSTEP_SEC)
            budget -= RigTiming.SUBSTEP_MS
        }
        residualMs = budget
    }

    /** Substeps at 1/120 s. A single call integrates at most [RigTiming.DT_CAP_MS]. */
    fun advanceTo(now: Long) {
        if (!started) {
            start(0L)
        }
        var t = lastNow
        if (now < t) {
            return
        }
        while (t + RigTiming.DT_CAP_MS < now) {
            t += RigTiming.DT_CAP_MS
            step(t)
        }
        if (t < now) {
            step(now)
        }
    }

    fun applyPreset(name: String, now: Long, fromSequence: Boolean = false) {
        val preset = doc.presets[name] ?: return
        if (!fromSequence) {
            sequence.stop()
        }
        activePreset = name
        lockPair = preset.pair.locksPosition
        left.applyFull(doc.eye, preset.left, name, now, doc)
        right.applyFull(doc.eye, preset.right, name, now, doc)
        spacing.retarget(preset.pair.spacing ?: doc.pair.spacing, doc.transition("spacing", name), now)
        updateTile(name, preset)
        val staged = clock.followPreset(preset.clockMode, tileState, now)
        applyClockCommands(staged, now)
        if (preset.companion == "z" || preset.tile == "sleep") {
            if (zzSince < 0L) {
                zzSince = now
            }
        } else {
            zzSince = -1L // any other pose ends the z, also one a sequence ends on (wake)
        }
        if (preset.pair.pairX != null) {
            pairX.retarget(preset.pair.pairX, doc.transition("pairX", name), now)
        }
        if (preset.pair.pairY != null) {
            pairY.retarget(preset.pair.pairY, doc.transition("pairY", name), now)
        }
    }

    private fun canWander(): Boolean {
        return wanderEnabled && !night && !lockPair && !clock.locksPair && !sequence.playing
    }

    private fun integrateAll(dt: Float) {
        left.integrate(dt)
        right.integrate(dt)
        pairX.integrate(dt)
        pairY.integrate(dt)
        spacing.integrate(dt)
        pairScale.integrate(dt)
        clock.integrate(dt)
        saccadeX.integrate(dt)
        saccadeY.integrate(dt)
        saccadeR.integrate(dt)
    }

    private fun applyClockCommands(commands: List<ClockCommand>, now: Long) {
        for (command in commands) {
            pairX.retarget(command.x, command.transition, now)
            pairY.retarget(command.y, doc.transition("pairY", activePreset), now)
            pairScale.retarget(command.scale, doc.transition("pairScale", activePreset), now)
        }
    }

    fun showZz(now: Long) {
        if (zzSince < 0L) {
            zzSince = now
        }
    }

    fun lookAt(x: Float, y: Float, now: Long) {
        if (!x.isFinite() || !y.isFinite()) {
            return
        }
        sequence.stop()
        lockPair = true
        manualUntil = now + 600L
        pairX.retarget(x.coerceIn(0f, 1f), doc.transition("pairX", activePreset), now)
        pairY.retarget(y.coerceIn(0f, 1f), doc.transition("pairY", activePreset), now)
    }

    fun setTemplateClock(option: ClockOption, now: Long) {
        val mode = activePreset?.let { doc.presets[it]?.clockMode }
        applyClockCommands(clock.setTemplate(option, mode, tileState, now), now)
    }

    fun setClockOption(option: ClockOption?, now: Long) {
        val mode = activePreset?.let { doc.presets[it]?.clockMode }
        applyClockCommands(clock.setOverride(option, mode, tileState, now), now)
    }

    fun clockLayout(): String = clock.layoutName

    fun playSequence(name: String, now: Long) {
        sequence.play(name, now)
    }

    fun setRigParam(name: String, value: Float, now: Long) {
        sequence.stop()
        manualUntil = now + 600L
        when (name) {
            "pairX" -> pairX.retarget(value, doc.transition("pairX", activePreset), now)
            "pairY" -> pairY.retarget(value, doc.transition("pairY", activePreset), now)
            "spacing" -> spacing.retarget(value, doc.transition("spacing", activePreset), now)
            "pairScale" -> pairScale.retarget(value, doc.transition("pairScale", activePreset), now)
            else -> {
                left.retarget(name, value, activePreset, now, doc)
                val mirrored = if (name in MIRRORED) -value else value
                right.retarget(name, mirrored, activePreset, now, doc)
            }
        }
    }

    fun rigParam(name: String): Float {
        return when (name) {
            "pairX" -> pairX.target
            "pairY" -> pairY.target
            "spacing" -> spacing.target
            "pairScale" -> pairScale.target
            else -> left.channel(name)?.target ?: 0f
        }
    }

    fun setShape(shape: String, now: Long) {
        if (shape !in MotionDefaults.SHAPES) {
            return
        }
        sequence.stop()
        manualUntil = now + 600L
        val spec = doc.shapeTransition()
        left.swap.request(shape, now, spec.viaSquashY, spec.halfMs)
        right.swap.request(shape, now, spec.viaSquashY, spec.halfMs)
    }

    fun setFillFrom(from: String) {
        if (from != "top" && from != "bottom") {
            return
        }
        sequence.stop()
        left.fillFrom = from
        right.fillFrom = from
    }

    fun setTile(name: String) {
        if (doc.tileStates.containsKey(name)) {
            tileState = name
        }
    }

    fun squashY(eye: EyePose, now: Long): Float {
        return eye.squashY.value * eye.swap.scale * blink.scale * breathScale(now)
    }

    fun fillOf(eye: EyePose): Float = (eye.fill.value * blink.fill).coerceIn(0f, 1f)

    fun fillFromOf(eye: EyePose): String = if (blink.active) "top" else eye.fillFrom

    fun eyeColor(eye: EyePose): String {
        if (boardEyes) {
            return eye.color
        }
        val tile = doc.tile(tileState)
        return if (night) tile.nightEyes else tile.dayEyes
    }

    fun background(): String {
        val tile = doc.tile(tileState)
        return if (night) tile.nightBg else tile.dayBg
    }

    fun breathScale(now: Long): Float {
        if (!night || frozen) {
            return 1f
        }
        val period = doc.breath.periodMs.coerceAtLeast(1L)
        val phase = (now.mod(period)).toFloat() / period.toFloat()
        val swing = (0.5 - 0.5 * cos(Math.PI * 2.0 * phase)).toFloat()
        return doc.breath.from + (doc.breath.to - doc.breath.from) * swing
    }

    fun needsFrames(now: Long): Boolean {
        if (frozen) {
            return false
        }
        // Night breath (and any z) keep the loop alive; once frozen for sleep, neither runs.
        if (night || sequence.playing || blink.active) {
            return true
        }
        if (left.swap.active || right.swap.active || now < manualUntil) {
            return true
        }
        return !settled()
    }

    fun gesture(now: Long): Boolean {
        if (blink.active || left.swap.active || right.swap.active || now < manualUntil) {
            return true
        }
        val spec = sequence.spec
        return sequence.playing && spec != null && !spec.loop
    }

    fun frameIntervalMs(now: Long): Long {
        val fps = if (gesture(now)) doc.fps.gestures else doc.fps.loops
        return (1000L / fps.coerceAtLeast(1)).coerceAtLeast(1L)
    }

    fun nextDeadline(now: Long): Long {
        var whenMs = Long.MAX_VALUE
        if (blinkEnabled && !night) {
            whenMs = minOf(whenMs, blink.nextAt)
            if (blink.doubleAt >= 0L) {
                whenMs = minOf(whenMs, blink.doubleAt)
            }
        }
        if (saccadeEnabled && !night) {
            whenMs = minOf(whenMs, saccade.nextAt)
        }
        if (canWander()) {
            whenMs = minOf(whenMs, wander.nextAt)
        }
        whenMs = minOf(whenMs, clock.nextDeadline(now))
        if (squashBackAt != Long.MAX_VALUE) {
            whenMs = minOf(whenMs, squashBackAt)
        }
        if (manualUntil > now) {
            whenMs = minOf(whenMs, manualUntil)
        }
        return whenMs
    }

    fun settled(): Boolean {
        return left.settled() && right.settled() &&
            pairX.settled() && pairY.settled() && spacing.settled() && pairScale.settled() &&
            saccadeX.settled() && saccadeY.settled() && saccadeR.settled() &&
            clock.settled()
    }

    fun snapAll() {
        left.snap()
        right.snap()
        pairX.snap()
        pairY.snap()
        spacing.snap()
        pairScale.snap()
        clock.snap()
        saccadeX.snap()
        saccadeY.snap()
        saccadeR.snap()
    }

    private fun updateTile(name: String, preset: PresetSpec) {
        val named = preset.tile
        if (named != null && doc.tileStates.containsKey(named)) {
            tileState = named
            return
        }
        if (name == "hat_nachricht" || name == "alarm") {
            return
        }
        if (tileState == "calendar") {
            return
        }
        tileState = if (name.startsWith("schlaef")) "sleep" else "default"
    }

    private fun applyShared(params: Map<String, Float>, preset: String?, now: Long, mirrorRotation: Boolean) {
        left.applyMap(params, preset, now, doc, mirrorRotation = false)
        right.applyMap(params, preset, now, doc, mirrorRotation = mirrorRotation)
        params["pairX"]?.let { pairX.retarget(it, doc.transition("pairX", preset), now) }
        params["pairY"]?.let { pairY.retarget(it, doc.transition("pairY", preset), now) }
        params["spacing"]?.let { spacing.retarget(it, doc.transition("spacing", preset), now) }
        params["pairScale"]?.let { pairScale.retarget(it, doc.transition("pairScale", preset), now) }
    }

    private fun applyKey(key: Keyframe, now: Long, sequenceName: String) {
        if (key.tile != null) {
            setTile(key.tile)
        }
        if (key.zz) {
            showZz(now)
        }
        if (key.clockMode != null) {
            applyClockCommands(clock.applyNamed(key.clockMode, tileState, now), now)
        }
        if (key.preset != null) {
            applyPreset(key.preset, now, fromSequence = true)
        }
        if (key.params.isNotEmpty()) {
            applyShared(key.params, sequenceName, now, mirrorRotation = sequenceName !in SAME_TURN)
        }
        left.applyPartial(key.left, sequenceName, now, doc)
        right.applyPartial(key.right, sequenceName, now, doc)
    }

    private fun refreshBlinkClosed() {
        var dip = 0.15f
        var found = false
        val keys = doc.sequences["blink"]?.keys ?: return
        for (key in keys) {
            val value = key.params["squashY"] ?: continue
            if (value < 0.999f && (!found || value < dip)) {
                dip = value
                found = true
            }
        }
        if (found) {
            blinkClosed = dip
        }
    }

    inner class SequencePlayer {
        var playing: Boolean = false
            private set
        var name: String? = null
            private set
        var spec: SequenceSpec? = null
            private set
        private var startedAt = 0L
        private var cursor = 0
        private var cycle = 0L

        fun play(seqName: String, now: Long) {
            val next = doc.sequences[seqName] ?: return
            name = seqName
            spec = next
            startedAt = now
            cursor = 0
            cycle = 0L
            playing = true
            if (next.clockMode != null) {
                applyClockCommands(clock.applyNamed(next.clockMode, tileState, now), now)
            }
            if (next.preset != null) {
                applyPreset(next.preset, now, fromSequence = true)
            }
            pump(now)
        }

        fun stop() {
            playing = false
            name = null
            spec = null
        }

        fun pump(now: Long) {
            val current = spec ?: return
            if (!playing) {
                return
            }
            val elapsed = (now - startedAt).coerceAtLeast(0L)
            if (current.loop && current.maxMs > 0L && elapsed >= current.maxMs) {
                playing = false
                return
            }
            val looping = current.loop && current.periodMs > 0L
            val local = if (looping) {
                val cycleNow = elapsed / current.periodMs
                if (cycleNow != cycle) {
                    cycle = cycleNow
                    cursor = 0
                }
                elapsed % current.periodMs
            } else {
                elapsed
            }
            val keys = current.keys
            while (cursor < keys.size && keys[cursor].tMs <= local) {
                applyKey(keys[cursor], now, name ?: "")
                cursor++
            }
            if (!looping && cursor >= keys.size) {
                playing = false
            }
        }
    }

    companion object {
        const val DOUBLE_GAP_MS = 120L
        val SAME_TURN = setOf("look_around", "peek_right")
        val MIRRORED = setOf("rotation", "fillCut", "offsetX")
        private val WANDER_EASE: Ease = Easing.parse("cubic-bezier(0.42, 0, 0.58, 1)")
    }
}

class EyePose(spec: EyeSpec) {
    val w = FloatChannel(spec.w)
    val h = FloatChannel(spec.h)
    val radius = FloatChannel(spec.radius)
    val rotation = FloatChannel(spec.rotation)
    val offsetX = FloatChannel(spec.offsetX)
    val offsetY = FloatChannel(spec.offsetY)
    val fill = FloatChannel(spec.fill)
    val fillCut = FloatChannel(spec.fillCut)
    val outline = FloatChannel(spec.outline)
    val squashX = FloatChannel(spec.squashX)
    val squashY = FloatChannel(spec.squashY)
    var fillFrom: String = spec.fillFrom
    var color: String = spec.color
    val swap = ShapeSwap(spec.shape)

    private val channels = arrayOf(
        w, h, radius, rotation, offsetX, offsetY, fill, fillCut, outline, squashX, squashY,
    )

    fun channel(name: String): FloatChannel? {
        return when (name) {
            "w" -> w
            "h" -> h
            "radius" -> radius
            "rotation" -> rotation
            "offsetX" -> offsetX
            "offsetY" -> offsetY
            "fill" -> fill
            "fillCut" -> fillCut
            "outline" -> outline
            "squashX" -> squashX
            "squashY" -> squashY
            else -> null
        }
    }

    fun retarget(name: String, value: Float, preset: String?, now: Long, doc: AssistantMotion) {
        channel(name)?.retarget(value, doc.transition(name, preset), now)
    }

    fun applyFull(base: EyeSpec, over: EyeOverride, preset: String?, now: Long, doc: AssistantMotion) {
        retarget("w", over.w ?: base.w, preset, now, doc)
        retarget("h", over.h ?: base.h, preset, now, doc)
        retarget("radius", over.radius ?: base.radius, preset, now, doc)
        retarget("rotation", over.rotation ?: base.rotation, preset, now, doc)
        retarget("offsetX", over.offsetX ?: base.offsetX, preset, now, doc)
        retarget("offsetY", over.offsetY ?: base.offsetY, preset, now, doc)
        retarget("fill", over.fill ?: base.fill, preset, now, doc)
        retarget("fillCut", over.fillCut ?: base.fillCut, preset, now, doc)
        retarget("outline", over.outline ?: base.outline, preset, now, doc)
        retarget("squashX", over.squashX ?: base.squashX, preset, now, doc)
        retarget("squashY", over.squashY ?: base.squashY, preset, now, doc)
        val spec = doc.shapeTransition()
        swap.request(over.shape ?: base.shape, now, spec.viaSquashY, spec.halfMs)
        fillFrom = over.fillFrom ?: base.fillFrom
        color = over.color ?: base.color
    }

    fun applyPartial(over: EyeOverride, preset: String?, now: Long, doc: AssistantMotion) {
        over.w?.let { retarget("w", it, preset, now, doc) }
        over.h?.let { retarget("h", it, preset, now, doc) }
        over.radius?.let { retarget("radius", it, preset, now, doc) }
        over.rotation?.let { retarget("rotation", it, preset, now, doc) }
        over.offsetX?.let { retarget("offsetX", it, preset, now, doc) }
        over.offsetY?.let { retarget("offsetY", it, preset, now, doc) }
        over.fill?.let { retarget("fill", it, preset, now, doc) }
        over.fillCut?.let { retarget("fillCut", it, preset, now, doc) }
        over.outline?.let { retarget("outline", it, preset, now, doc) }
        over.squashX?.let { retarget("squashX", it, preset, now, doc) }
        over.squashY?.let { retarget("squashY", it, preset, now, doc) }
        if (over.shape != null) {
            val spec = doc.shapeTransition()
            swap.request(over.shape, now, spec.viaSquashY, spec.halfMs)
        }
        if (over.fillFrom != null) {
            fillFrom = over.fillFrom
        }
        if (over.color != null) {
            color = over.color
        }
    }

    fun applyMap(
        params: Map<String, Float>,
        preset: String?,
        now: Long,
        doc: AssistantMotion,
        mirrorRotation: Boolean,
    ) {
        for ((key, value) in params) {
            if (key == "pairX" || key == "pairY" || key == "spacing" || key == "pairScale") {
                continue
            }
            val signed = if (mirrorRotation && key == "rotation") -value else value
            retarget(key, signed, preset, now, doc)
        }
    }

    fun sync(now: Long) {
        for (channel in channels) {
            channel.sync(now)
        }
        swap.step(now)
    }

    fun integrate(dt: Float) {
        for (channel in channels) {
            channel.integrate(dt)
        }
    }

    fun snap() {
        for (channel in channels) {
            channel.snap()
        }
        swap.finish()
    }

    fun settled(): Boolean {
        if (swap.active) {
            return false
        }
        for (channel in channels) {
            if (!channel.settled()) {
                return false
            }
        }
        return true
    }
}

class BlinkPlayer(private val rng: Rng) {
    var scale: Float = 1f
        private set
    var fill: Float = 1f
        private set
    var active: Boolean = false
        private set
    var nextAt: Long = Long.MAX_VALUE
        private set
    var doubleAt: Long = -1L
        private set

    private var startedAt = 0L

    fun arm(now: Long, spec: BlinkSpec) {
        nextAt = now + rng.between(spec.intervalMinMs, spec.intervalMaxMs)
        doubleAt = -1L
        active = false
        scale = 1f
        fill = 1f
    }

    fun step(now: Long, enabled: Boolean, spec: BlinkSpec, closedSquash: Float) {
        if (!enabled) {
            active = false
            scale = 1f
            fill = 1f
            doubleAt = -1L
            return
        }
        if (!active && doubleAt >= 0L && now >= doubleAt) {
            doubleAt = -1L
            begin(now, spec, scheduleNext = false)
        } else if (!active && now >= nextAt) {
            val doubled = rng.nextUnit() < spec.doubleChance
            begin(now, spec, scheduleNext = true)
            if (doubled) {
                doubleAt = now + blinkLength(spec) + RigRuntime.DOUBLE_GAP_MS
            }
        }
        if (!active) {
            return
        }
        val elapsed = now - startedAt
        val hold = poseHold(spec.holdMs)
        scale = BlinkCurve.sample(elapsed, spec.closeMs, hold, spec.openMs, closedSquash)
        fill = BlinkCurve.sample(elapsed, spec.closeMs, hold, spec.openMs, 0f)
        if (elapsed >= blinkLength(spec)) {
            active = false
            scale = 1f
            fill = 1f
        }
    }

    private fun begin(now: Long, spec: BlinkSpec, scheduleNext: Boolean) {
        active = true
        startedAt = now
        scale = 1f
        fill = 1f
        if (scheduleNext) {
            nextAt = now + rng.between(spec.intervalMinMs, spec.intervalMaxMs)
        }
    }

    private fun blinkLength(spec: BlinkSpec): Long {
        val phases = spec.closeMs + poseHold(spec.holdMs) + spec.openMs
        return if (phases > 0L) phases else spec.durationMs.coerceAtLeast(0L)
    }

    private fun poseHold(holdMs: Long): Long = holdMs.coerceAtLeast(RigTiming.MIN_POSE_HOLD_MS)
}

class SaccadePlayer(private val rng: Rng) {
    var nextAt: Long = Long.MAX_VALUE
        private set

    fun arm(now: Long, spec: SaccadeSpec) {
        nextAt = now + rng.between(spec.intervalMinMs, spec.intervalMaxMs)
    }

    fun step(
        now: Long,
        enabled: Boolean,
        spec: SaccadeSpec,
        x: FloatChannel,
        y: FloatChannel,
        rotation: FloatChannel,
        spring: TransitionSpec,
    ) {
        if (!enabled) {
            if (x.target != 0f) {
                x.retarget(0f, spring, now)
            }
            if (y.target != 0f) {
                y.retarget(0f, spring, now)
            }
            if (rotation.target != 0f) {
                rotation.retarget(0f, spring, now)
            }
            return
        }
        if (now < nextAt) {
            return
        }
        val sx = (rng.nextUnit() * 2f - 1f) * spec.amplitudeX
        val sy = (rng.nextUnit() * 2f - 1f) * spec.amplitudeY
        val sr = if (spec.amplitudeX == 0f) 0f else sx / spec.amplitudeX * spec.rotationDeg
        x.retarget(sx, spring, now)
        y.retarget(sy, spring, now)
        rotation.retarget(sr, spring, now)
        nextAt = now + rng.between(spec.intervalMinMs, spec.intervalMaxMs)
    }
}

class WanderPlayer(
    private val rng: Rng,
    private val ease: Ease,
) {
    var nextAt: Long = Long.MAX_VALUE
        private set

    fun arm(now: Long, spec: WanderSpec) {
        nextAt = now + rng.between(spec.retargetMinMs, spec.retargetMaxMs)
    }

    fun launch(
        now: Long,
        spec: WanderSpec,
        speed: Float,
        spanX: Float,
        spanY: Float,
        pairX: FloatChannel,
        pairY: FloatChannel,
        springX: TransitionSpec,
        springY: TransitionSpec,
        x0: Float = WANDER_X0,
        x1: Float = WANDER_X1,
        y0: Float = WANDER_Y0,
        y1: Float = WANDER_Y1,
    ) {
        if (now < nextAt) {
            return
        }
        val x = x0 + rng.nextUnit() * (x1 - x0)
        val y = y0 + rng.nextUnit() * (y1 - y0)
        val move = WanderMath.moveMs(x - pairX.value, y - pairY.value, spanX, spanY, speed)
        val pause = rng.between(spec.pauseMinMs, spec.pauseMaxMs)
        val retarget = rng.between(spec.retargetMinMs, spec.retargetMaxMs)
        val glide = if (speed <= 0f) {
            null
        } else {
            TransitionSpec(
                type = "tween",
                durationMs = move,
                easing = "cubic-bezier(0.42, 0, 0.58, 1)",
                ease = ease,
            )
        }
        pairX.retarget(x, glide ?: springX, now)
        pairY.retarget(y, glide ?: springY, now)
        nextAt = now + WanderMath.gap(if (glide == null) 0L else move, pause, retarget)
    }

    companion object {
        const val WANDER_X0 = 0.3f
        const val WANDER_X1 = 0.7f
        const val WANDER_Y0 = 0.4f
        const val WANDER_Y1 = 0.65f
    }
}
