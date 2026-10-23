package de.tillmaessen.fernanzeiger.assistant

import kotlin.math.abs

/**
 * One rig number. Springs keep their velocity when the target changes.
 * Tweens restart from the current value, so a retarget mid-way does not jump.
 */
class FloatChannel(initial: Float) {
    var value: Float = initial
        private set
    var target: Float = initial
        private set
    var velocity: Float = 0f
        private set

    private var tweening = false
    private var tweenFrom = initial
    private var tweenStart = 0L
    private var tweenDur = 1L
    private var ease: Ease = Easing.linear
    private var stiffness = 220f
    private var damping = 22f

    val tweenActive: Boolean get() = tweening

    fun retarget(to: Float, spec: TransitionSpec, now: Long) {
        if (tweening) {
            sync(now)
        }
        target = to
        if (spec.type == "tween") {
            if (spec.durationMs <= 0L || spec.easing == "step") {
                value = to
                velocity = 0f
                tweening = false
                return
            }
            tweening = true
            tweenFrom = value
            tweenStart = now
            tweenDur = spec.durationMs.coerceAtLeast(1L)
            ease = spec.ease
            velocity = 0f
            return
        }
        tweening = false
        if (spec.stiffness > 0f) {
            stiffness = spec.stiffness
        }
        if (spec.damping > 0f) {
            damping = spec.damping
        }
    }

    fun sync(now: Long) {
        if (!tweening) {
            return
        }
        val progress = ((now - tweenStart).toFloat() / tweenDur.toFloat()).coerceIn(0f, 1f)
        value = tweenFrom + (target - tweenFrom) * ease.ease(progress)
        if (progress >= 1f) {
            value = target
            velocity = 0f
            tweening = false
        }
    }

    /** Semi-implicit spring. Tweens are advanced in [sync]. */
    fun integrate(dt: Float) {
        if (tweening || dt <= 0f) {
            return
        }
        val accel = -stiffness * (value - target) - damping * velocity
        velocity += accel * dt
        value += velocity * dt
        if (abs(value - target) < SETTLE && abs(velocity) < SETTLE) {
            value = target
            velocity = 0f
        }
    }

    fun snap() {
        value = target
        velocity = 0f
        tweening = false
    }

    fun settled(): Boolean = !tweening && value == target && velocity == 0f

    private companion object {
        const val SETTLE = 0.0015f
    }
}

/**
 * Shape changes squash to [via] and back. The silhouette swaps at the bottom.
 * A new shape requested while closing replaces the shape that will open.
 */
class ShapeSwap(initial: String) {
    var shape: String = initial
        private set
    var pending: String = initial
        private set
    var scale: Float = 1f
        private set
    var active: Boolean = false
        private set

    private var phase = 0
    private var started = 0L
    private var fromScale = 1f
    private var via = 0.2f
    private var halfMs = 80L

    fun request(next: String, now: Long, viaSquashY: Float, half: Long) {
        via = viaSquashY
        halfMs = half.coerceAtLeast(1L)
        if (next == shape && phase == 0) {
            pending = next
            return
        }
        if (phase == 1 && next == pending) {
            return
        }
        pending = next
        if (phase == 1) {
            return
        }
        fromScale = scale
        phase = 1
        active = true
        started = now
    }

    fun step(now: Long) {
        if (phase == 0) {
            return
        }
        val t = ((now - started).toFloat() / halfMs.toFloat()).coerceIn(0f, 1f)
        if (phase == 1) {
            scale = fromScale + (via - fromScale) * t
            if (t >= 1f) {
                shape = pending
                phase = 2
                fromScale = scale
                started = now
            }
            return
        }
        scale = fromScale + (1f - fromScale) * t
        if (t >= 1f) {
            scale = 1f
            phase = 0
            active = false
        }
    }

    fun finish() {
        shape = pending
        scale = 1f
        phase = 0
        active = false
    }
}

/** Blink curve: close, hold, open. [closed] is the squash (0.15) or the fill (0). */
object BlinkCurve {
    fun sample(elapsedMs: Long, closeMs: Long, holdMs: Long, openMs: Long, closed: Float): Float {
        if (elapsedMs <= 0L) {
            return 1f
        }
        val openStart = closeMs + holdMs
        val end = openStart + openMs
        if (end <= 0L || elapsedMs >= end) {
            return 1f
        }
        if (elapsedMs < closeMs) {
            val t = elapsedMs.toFloat() / closeMs.coerceAtLeast(1L).toFloat()
            return 1f + (closed - 1f) * t
        }
        if (elapsedMs < openStart) {
            return closed
        }
        val t = (elapsedMs - openStart).toFloat() / openMs.coerceAtLeast(1L).toFloat()
        return closed + (1f - closed) * t
    }
}

/**
 * Gap until the next wander target.
 * The move and the hold both have to finish, and the retarget window is a minimum.
 */
object WanderMath {
    fun gap(moveMs: Long, pauseMs: Long, retargetMs: Long): Long {
        val travel = moveMs.coerceAtLeast(0L) + pauseMs.coerceAtLeast(0L)
        return maxOf(travel, retargetMs.coerceAtLeast(0L))
    }

    fun moveMs(dx: Float, dy: Float, spanX: Float, spanY: Float, speedDpPerSec: Float): Long {
        if (speedDpPerSec <= 0f) {
            return 0L
        }
        val dist = kotlin.math.hypot(dx * spanX, dy * spanY)
        if (dist <= 0.5f) {
            return 1L
        }
        return (dist / speedDpPerSec * 1000f).toLong().coerceAtLeast(1L)
    }
}

/** Deterministic 0..1 source so idle timing can be tested. */
class Rng(seed: Long) {
    private var state = seed

    fun nextUnit(): Float {
        state = state * 6364136223846793005L + 1L
        val bits = (state ushr 33) and 0x7fffffffL
        return bits.toFloat() / 2147483648f
    }

    fun between(min: Long, max: Long): Long {
        if (max <= min) {
            return min
        }
        return min + (nextUnit() * (max - min).toFloat()).toLong()
    }
}
