package de.tillmaessen.fernanzeiger.assistant

/** Authored eye, in dp / degrees. Presets store only the fields they change. */
data class EyeSpec(
    val shape: String = "pill",
    val w: Float = 34f,
    val h: Float = 95f,
    val radius: Float = 1f,
    val rotation: Float = 0f,
    val offsetX: Float = 0f,
    val offsetY: Float = 0f,
    val fill: Float = 1f,
    val fillFrom: String = "bottom",
    val fillCut: Float = 0f,
    val outline: Float = 0f,
    val squashX: Float = 1f,
    val squashY: Float = 1f,
    val color: String = "#12151c",
)

data class EyeOverride(
    val shape: String? = null,
    val w: Float? = null,
    val h: Float? = null,
    val radius: Float? = null,
    val rotation: Float? = null,
    val offsetX: Float? = null,
    val offsetY: Float? = null,
    val fill: Float? = null,
    val fillFrom: String? = null,
    val fillCut: Float? = null,
    val outline: Float? = null,
    val squashX: Float? = null,
    val squashY: Float? = null,
    val color: String? = null,
)

data class PairSpec(
    val pairX: Float = 0.5f,
    val pairY: Float = 0.56f,
    val spacing: Float = 0.5f,
    val boundsInset: Float = 16f,
    val peekOverflow: Float = 0.6f,
    val wanderSpeed: Float = 12f,
)

data class PairOverride(
    val pairX: Float? = null,
    val pairY: Float? = null,
    val spacing: Float? = null,
) {
    val locksPosition: Boolean get() = pairX != null || pairY != null
}

data class SizeSpec(val w: Float, val h: Float)

data class TileStateSpec(
    val label: String,
    val dayBg: String,
    val dayEyes: String,
    val nightBg: String,
    val nightEyes: String,
)

data class TransitionSpec(
    val type: String,
    val stiffness: Float = 220f,
    val damping: Float = 22f,
    val durationMs: Long = 0L,
    val easing: String = "linear",
    val ease: Ease = Easing.linear,
    val viaSquashY: Float = 0.2f,
    val halfMs: Long = 80L,
)

data class PresetSpec(
    val left: EyeOverride = EyeOverride(),
    val right: EyeOverride = EyeOverride(),
    val pair: PairOverride = PairOverride(),
    val tile: String? = null,
    val companion: String? = null,
)

data class Keyframe(
    val tMs: Long,
    val preset: String? = null,
    val params: Map<String, Float> = emptyMap(),
    val left: EyeOverride = EyeOverride(),
    val right: EyeOverride = EyeOverride(),
)

data class SequenceSpec(
    val keys: List<Keyframe>,
    val loop: Boolean = false,
    val periodMs: Long = 0L,
    val maxMs: Long = 0L,
    val preset: String? = null,
)

data class BlinkSpec(
    val intervalMinMs: Long = 3_000L,
    val intervalMaxMs: Long = 7_000L,
    val durationMs: Long = 180L,
    val closeMs: Long = 60L,
    val holdMs: Long = 40L,
    val openMs: Long = 80L,
    val doubleChance: Float = 0.15f,
    val easing: String = "linear",
)

data class SaccadeSpec(
    val intervalMinMs: Long = 1_500L,
    val intervalMaxMs: Long = 4_000L,
    val amplitudeX: Float = 10f,
    val amplitudeY: Float = 5f,
    val rotationDeg: Float = 6f,
)

data class WanderSpec(
    val retargetMinMs: Long = 4_000L,
    val retargetMaxMs: Long = 8_000L,
    val pauseMinMs: Long = 2_000L,
    val pauseMaxMs: Long = 5_000L,
)

data class BreathSpec(
    val from: Float = 1f,
    val to: Float = 0.97f,
    val periodMs: Long = 4_000L,
)

data class FpsSpec(
    val loops: Int = 30,
    val gestures: Int = 60,
)

data class AssistantMotion(
    val version: Int = 1,
    val eye: EyeSpec = EyeSpec(),
    val shapes: List<String> = MotionDefaults.SHAPES,
    val ratioDefault: Float = 2.8f,
    val ratioExaggerated: Float = 3.2f,
    val exaggeratedFor: List<String> = listOf("ueberrascht", "aufgeregt", "alarm"),
    val pair: PairSpec = PairSpec(),
    val sizes: Map<String, SizeSpec> = MotionDefaults.SIZES,
    val tileStates: Map<String, TileStateSpec> = MotionDefaults.TILES,
    val presets: Map<String, PresetSpec> = emptyMap(),
    val defaultTransition: TransitionSpec = MotionDefaults.SPRING,
    val paramTransitions: Map<String, TransitionSpec> = MotionDefaults.PARAMS,
    val presetTransitions: Map<String, Map<String, TransitionSpec>> = emptyMap(),
    val blink: BlinkSpec = BlinkSpec(),
    val saccade: SaccadeSpec = SaccadeSpec(),
    val wander: WanderSpec = WanderSpec(),
    val breath: BreathSpec = BreathSpec(),
    val fps: FpsSpec = FpsSpec(),
    val sequences: Map<String, SequenceSpec> = emptyMap(),
    val recovered: Boolean = false,
) {
    fun transition(param: String, preset: String?): TransitionSpec {
        if (preset != null) {
            val override = presetTransitions[preset]?.get(param)
            if (override != null) {
                return override
            }
        }
        return paramTransitions[param] ?: defaultTransition
    }

    fun shapeTransition(): TransitionSpec {
        return paramTransitions["shape"] ?: MotionDefaults.SWAP
    }

    fun tile(name: String): TileStateSpec {
        return tileStates[name] ?: tileStates["default"] ?: MotionDefaults.TILES.getValue("default")
    }
}

/** Reference tile sizes the rig was drawn against. Density on the panel is 1. */
object TileMetrics {
    const val REF_TILE_DP = 368f
    const val REF_2X1_H_DP = 176f
    const val FULL_W_DP = 1280f
    const val FULL_H_DP = 800f
    const val CORNER_DP = 16f

    fun bucket(widthPx: Int, heightPx: Int, density: Float): String {
        if (widthPx <= 0 || heightPx <= 0 || density <= 0f) {
            return "2x2"
        }
        val w = widthPx / density
        val h = heightPx / density
        if (w >= 900f || h >= 640f) {
            return "fullscreen"
        }
        // A 2×1 strip is one row tall (~176dp). A 4×2 habitat is two rows tall, so it
        // keeps the 2×2 eye even though it is wider than it is tall.
        if (h < 240f && h < w * 0.65f) {
            return "2x1"
        }
        return "2x2"
    }

    fun referenceDp(bucket: String): Pair<Float, Float> {
        return when (bucket) {
            "2x1" -> REF_TILE_DP to REF_2X1_H_DP
            "fullscreen" -> FULL_W_DP to FULL_H_DP
            else -> REF_TILE_DP to REF_TILE_DP
        }
    }
}

object MotionDefaults {
    val SHAPES = listOf("pill", "oval", "circle", "half", "bowl", "crescent", "tri")

    val SPRING = TransitionSpec(type = "spring", stiffness = 220f, damping = 22f)

    val SWAP = TransitionSpec(type = "swap", viaSquashY = 0.2f, halfMs = 80L)

    val PARAMS: Map<String, TransitionSpec> = mapOf(
        "offsetX" to TransitionSpec(type = "spring", stiffness = 180f, damping = 20f),
        "offsetY" to TransitionSpec(type = "spring", stiffness = 180f, damping = 20f),
        "rotation" to TransitionSpec(type = "spring", stiffness = 160f, damping = 18f),
        "pairX" to TransitionSpec(type = "spring", stiffness = 60f, damping = 14f),
        "pairY" to TransitionSpec(type = "spring", stiffness = 60f, damping = 14f),
        "w" to TransitionSpec(type = "spring", stiffness = 260f, damping = 24f),
        "h" to TransitionSpec(type = "spring", stiffness = 260f, damping = 24f),
        "squashX" to TransitionSpec(type = "spring", stiffness = 400f, damping = 16f),
        "squashY" to TransitionSpec(type = "spring", stiffness = 400f, damping = 16f),
        "fill" to TransitionSpec(type = "tween", durationMs = 220L, easing = "linear", ease = Easing.linear),
        "fillCut" to TransitionSpec(
            type = "tween",
            durationMs = 200L,
            easing = "cubic-bezier(0.2,0,0,1)",
            ease = Easing.parse("cubic-bezier(0.2,0,0,1)"),
        ),
        "outline" to TransitionSpec(type = "tween", durationMs = 150L, easing = "linear", ease = Easing.linear),
        "color" to TransitionSpec(type = "tween", durationMs = 0L, easing = "step", ease = Easing.step),
        "shape" to SWAP,
    )

    val SIZES: Map<String, SizeSpec> = mapOf(
        "2x2" to SizeSpec(34f, 95f),
        "2x1" to SizeSpec(19f, 53f),
        "fullscreen" to SizeSpec(82f, 230f),
    )

    val TILES: Map<String, TileStateSpec> = linkedMapOf(
        "default" to TileStateSpec("Standard", "#f6efd3", "#12151c", "#4a4538", "#12151c"),
        "sleep" to TileStateSpec("Schläft", "#a99e84", "#12151c", "#2b2f38", "#12151c"),
        "notice" to TileStateSpec("Hinweis / Nachricht", "#ffb249", "#12151c", "#7a5520", "#12151c"),
        "calendar" to TileStateSpec("Termin-Erinnerung", "#3f9c95", "#12151c", "#2a6b66", "#12151c"),
        "critical" to TileStateSpec("Kritisch", "#b8322a", "#12151c", "#b8322a", "#12151c"),
        "offline" to TileStateSpec("Offline / Fehler", "#2b2f38", "#a99e84", "#1c2029", "#4a4538"),
    )

    fun document(recovered: Boolean = false): AssistantMotion {
        return AssistantMotion(recovered = recovered)
    }
}

/** `#RRGGBB` or `#AARRGGBB`. Anything else returns [fallback]. */
fun hexToArgb(hex: String, fallback: Int = 0xFF12151C.toInt()): Int {
    val start = if (hex.startsWith('#')) 1 else return fallback
    val n = hex.length - start
    if (n != 6 && n != 8) {
        return fallback
    }
    var acc = 0L
    for (i in start until hex.length) {
        val digit = hexDigit(hex[i])
        if (digit < 0) {
            return fallback
        }
        acc = (acc shl 4) or digit.toLong()
    }
    return if (n == 6) (0xFF000000L or acc).toInt() else acc.toInt()
}

private fun hexDigit(c: Char): Int {
    return when (c) {
        in '0'..'9' -> c - '0'
        in 'a'..'f' -> c - 'a' + 10
        in 'A'..'F' -> c - 'A' + 10
        else -> -1
    }
}
