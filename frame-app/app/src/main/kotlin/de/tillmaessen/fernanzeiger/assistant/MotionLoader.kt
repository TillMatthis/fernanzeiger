package de.tillmaessen.fernanzeiger.assistant

import org.json.JSONArray
import org.json.JSONObject

/**
 * Reads `assistant-motion.json`. A missing or nonsense field keeps the rig default.
 * A document that is not JSON at all returns the full default rig.
 */
object MotionLoader {
    fun parse(text: String): AssistantMotion {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) {
            return MotionDefaults.document(recovered = true)
        }
        return try {
            read(JSONObject(trimmed))
        } catch (_: Exception) {
            MotionDefaults.document(recovered = true)
        }
    }

    private fun read(root: JSONObject): AssistantMotion {
        val base = MotionDefaults.document()
        val rig = root.optJSONObject("rig")
        val eye = rig?.optJSONObject("eye")?.let { readEye(it, base.eye) } ?: base.eye
        val pair = rig?.optJSONObject("pair")?.let { readPair(it, base.pair) } ?: base.pair
        val ratio = rig?.optJSONObject("ratio")
        val transitions = root.optJSONObject("transitions")
        val idle = root.optJSONObject("idle")
        val defaultTransition = transitions?.optJSONObject("default")?.let { readTransition(it, base.defaultTransition) }
            ?: base.defaultTransition
        val paramTransitions = readParamTransitions(transitions?.optJSONObject("params"), base.paramTransitions)
        return AssistantMotion(
            version = intNum(root, "version", base.version),
            eye = eye,
            shapes = readShapes(rig?.optJSONArray("shapes")) ?: base.shapes,
            ratioDefault = ratio?.let { finite(it, "default", base.ratioDefault) } ?: base.ratioDefault,
            ratioExaggerated = ratio?.let { finite(it, "exaggerated", base.ratioExaggerated) } ?: base.ratioExaggerated,
            exaggeratedFor = readNames(ratio?.optJSONArray("exaggeratedFor")) ?: base.exaggeratedFor,
            pair = pair,
            sizes = readSizes(rig?.optJSONObject("sizes"), base.sizes),
            tileStates = readTiles(rig?.optJSONObject("tileStates"), base.tileStates),
            presets = readPresets(root.optJSONObject("presets")),
            defaultTransition = defaultTransition,
            paramTransitions = paramTransitions,
            presetTransitions = readPresetTransitions(
                transitions?.optJSONObject("presets"),
                paramTransitions,
                defaultTransition,
            ),
            blink = idle?.optJSONObject("blink")?.let { readBlink(it, base.blink) } ?: base.blink,
            saccade = idle?.optJSONObject("saccade")?.let { readSaccade(it, base.saccade) } ?: base.saccade,
            wander = idle?.optJSONObject("wander")?.let { readWander(it, base.wander) } ?: base.wander,
            breath = idle?.optJSONObject("breathNight")?.let { readBreath(it, base.breath) } ?: base.breath,
            fps = idle?.optJSONObject("fps")?.let { readFps(it, base.fps) } ?: base.fps,
            sequences = readSequences(root.optJSONObject("sequences")),
            recovered = false,
        )
    }

    private fun readEye(obj: JSONObject, base: EyeSpec): EyeSpec {
        return base.copy(
            shape = shapeName(obj.opt("shape")) ?: base.shape,
            w = positive(obj, "w", base.w),
            h = positive(obj, "h", base.h),
            radius = finite(obj, "radius", base.radius),
            rotation = finite(obj, "rotation", base.rotation),
            offsetX = finite(obj, "offsetX", base.offsetX),
            offsetY = finite(obj, "offsetY", base.offsetY),
            fill = finite(obj, "fill", base.fill),
            fillFrom = fillFrom(obj.opt("fillFrom")) ?: base.fillFrom,
            fillCut = finite(obj, "fillCut", base.fillCut),
            outline = finite(obj, "outline", base.outline).let { if (it < 0f) base.outline else it },
            squashX = positive(obj, "squashX", base.squashX),
            squashY = positive(obj, "squashY", base.squashY),
            color = hex(obj.opt("color")) ?: base.color,
        )
    }

    private fun readPair(obj: JSONObject, base: PairSpec): PairSpec {
        return base.copy(
            pairX = finite(obj, "pairX", base.pairX),
            pairY = finite(obj, "pairY", base.pairY),
            spacing = finite(obj, "spacing", base.spacing).let { if (it < 0f) base.spacing else it },
            boundsInset = finite(obj, "boundsInset", base.boundsInset).let { if (it < 0f) base.boundsInset else it },
            peekOverflow = finite(obj, "peekOverflow", base.peekOverflow).let { if (it < 0f) base.peekOverflow else it },
            wanderSpeed = finite(obj, "wanderSpeed", base.wanderSpeed).let { if (it < 0f) base.wanderSpeed else it },
        )
    }

    private fun readOverride(obj: JSONObject): EyeOverride {
        return EyeOverride(
            shape = shapeName(obj.opt("shape")),
            w = positiveOrNull(obj, "w"),
            h = positiveOrNull(obj, "h"),
            radius = obj.finiteOrNull("radius"),
            rotation = obj.finiteOrNull("rotation"),
            offsetX = obj.finiteOrNull("offsetX"),
            offsetY = obj.finiteOrNull("offsetY"),
            fill = obj.finiteOrNull("fill"),
            fillFrom = fillFrom(obj.opt("fillFrom")),
            fillCut = obj.finiteOrNull("fillCut"),
            outline = obj.finiteOrNull("outline")?.let { if (it < 0f) null else it },
            squashX = positiveOrNull(obj, "squashX"),
            squashY = positiveOrNull(obj, "squashY"),
            color = hex(obj.opt("color")),
        )
    }

    private fun readPresets(obj: JSONObject?): Map<String, PresetSpec> {
        if (obj == null) {
            return emptyMap()
        }
        val out = LinkedHashMap<String, PresetSpec>()
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val value = obj.opt(name)
            if (value is JSONObject) {
                out[name] = readPreset(value)
            }
        }
        return out
    }

    private fun readPreset(obj: JSONObject): PresetSpec {
        val pair = obj.optJSONObject("pair")
        return PresetSpec(
            left = obj.optJSONObject("left")?.let { readOverride(it) } ?: EyeOverride(),
            right = obj.optJSONObject("right")?.let { readOverride(it) } ?: EyeOverride(),
            pair = PairOverride(
                pairX = pair?.finiteOrNull("pairX"),
                pairY = pair?.finiteOrNull("pairY"),
                spacing = pair?.finiteOrNull("spacing")?.let { if (it < 0f) null else it },
            ),
            tile = textOrNull(obj, "tile"),
            companion = textOrNull(obj, "companion"),
        )
    }

    private fun readTransition(obj: JSONObject, fallback: TransitionSpec): TransitionSpec {
        val type = obj.optString("type", "").trim()
        return when (type) {
            "tween" -> {
                val easing = obj.optString("easing", fallback.easing).ifBlank { "linear" }
                TransitionSpec(
                    type = "tween",
                    stiffness = fallback.stiffness,
                    damping = fallback.damping,
                    durationMs = longNum(obj, "durationMs", fallback.durationMs).coerceAtLeast(0L),
                    easing = easing,
                    ease = Easing.parse(easing),
                )
            }
            "swap" -> TransitionSpec(
                type = "swap",
                viaSquashY = finite(obj, "viaSquashY", fallback.viaSquashY),
                halfMs = longNum(obj, "halfMs", fallback.halfMs).coerceAtLeast(1L),
                ease = Easing.linear,
                easing = "linear",
            )
            "spring" -> TransitionSpec(
                type = "spring",
                stiffness = positive(obj, "stiffness", fallback.stiffness),
                damping = positive(obj, "damping", fallback.damping),
                ease = Easing.linear,
                easing = "linear",
            )
            else -> fallback
        }
    }

    private fun readParamTransitions(
        obj: JSONObject?,
        base: Map<String, TransitionSpec>,
    ): Map<String, TransitionSpec> {
        if (obj == null) {
            return base
        }
        val out = LinkedHashMap(base)
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val value = obj.opt(name)
            if (value is JSONObject) {
                val fallback = base[name] ?: MotionDefaults.SPRING
                out[name] = readTransition(value, fallback)
            }
        }
        return out
    }

    private fun readPresetTransitions(
        obj: JSONObject?,
        params: Map<String, TransitionSpec>,
        fallback: TransitionSpec,
    ): Map<String, Map<String, TransitionSpec>> {
        if (obj == null) {
            return emptyMap()
        }
        val out = LinkedHashMap<String, Map<String, TransitionSpec>>()
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val value = obj.opt(name)
            if (value is JSONObject) {
                out[name] = readNamedTransitions(value, params, fallback)
            }
        }
        return out
    }

    private fun readNamedTransitions(
        obj: JSONObject,
        params: Map<String, TransitionSpec>,
        fallback: TransitionSpec,
    ): Map<String, TransitionSpec> {
        val out = LinkedHashMap<String, TransitionSpec>()
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val value = obj.opt(name)
            if (value is JSONObject) {
                out[name] = readTransition(value, params[name] ?: fallback)
            }
        }
        return out
    }

    private fun readSequences(obj: JSONObject?): Map<String, SequenceSpec> {
        if (obj == null) {
            return emptyMap()
        }
        val out = LinkedHashMap<String, SequenceSpec>()
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val spec = readSequence(obj.opt(name))
            if (spec != null) {
                out[name] = spec
            }
        }
        return out
    }

    private fun readSequence(value: Any?): SequenceSpec? {
        return when (value) {
            is JSONArray -> SequenceSpec(keys = readKeys(value))
            is JSONObject -> SequenceSpec(
                keys = value.optJSONArray("keys")?.let { readKeys(it) } ?: emptyList(),
                loop = value.opt("loop") == true,
                periodMs = longNum(value, "periodMs", 0L).coerceAtLeast(0L),
                maxMs = longNum(value, "maxMs", 0L).coerceAtLeast(0L),
                preset = textOrNull(value, "preset"),
            )
            else -> null
        }
    }

    private fun readKeys(array: JSONArray): List<Keyframe> {
        val keys = ArrayList<Keyframe>(array.length())
        for (i in 0 until array.length()) {
            val obj = array.optJSONObject(i) ?: continue
            keys.add(
                Keyframe(
                    tMs = longNum(obj, "t_ms", 0L).coerceAtLeast(0L),
                    preset = textOrNull(obj, "preset"),
                    params = readParams(obj.optJSONObject("params")),
                    left = obj.optJSONObject("left")?.let { readOverride(it) } ?: EyeOverride(),
                    right = obj.optJSONObject("right")?.let { readOverride(it) } ?: EyeOverride(),
                ),
            )
        }
        return keys.sortedWith(compareBy { it.tMs })
    }

    private fun readParams(obj: JSONObject?): Map<String, Float> {
        if (obj == null) {
            return emptyMap()
        }
        val out = LinkedHashMap<String, Float>()
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val number = obj.finiteOrNull(name) ?: continue
            out[name] = number
        }
        return out
    }

    private fun readBlink(obj: JSONObject, base: BlinkSpec): BlinkSpec {
        return base.copy(
            intervalMinMs = longNum(obj, "intervalMinMs", base.intervalMinMs).coerceAtLeast(0L),
            intervalMaxMs = longNum(obj, "intervalMaxMs", base.intervalMaxMs).coerceAtLeast(0L),
            durationMs = longNum(obj, "durationMs", base.durationMs).coerceAtLeast(0L),
            closeMs = longNum(obj, "closeMs", base.closeMs).coerceAtLeast(0L),
            holdMs = longNum(obj, "holdMs", base.holdMs).coerceAtLeast(0L),
            openMs = longNum(obj, "openMs", base.openMs).coerceAtLeast(0L),
            doubleChance = finite(obj, "doubleChance", base.doubleChance).coerceIn(0f, 1f),
            easing = obj.optString("easing", base.easing).ifBlank { base.easing },
        )
    }

    private fun readSaccade(obj: JSONObject, base: SaccadeSpec): SaccadeSpec {
        return base.copy(
            intervalMinMs = longNum(obj, "intervalMinMs", base.intervalMinMs).coerceAtLeast(0L),
            intervalMaxMs = longNum(obj, "intervalMaxMs", base.intervalMaxMs).coerceAtLeast(0L),
            amplitudeX = finite(obj, "amplitudeX", base.amplitudeX).let { if (it < 0f) base.amplitudeX else it },
            amplitudeY = finite(obj, "amplitudeY", base.amplitudeY).let { if (it < 0f) base.amplitudeY else it },
            rotationDeg = finite(obj, "rotationDeg", base.rotationDeg),
        )
    }

    private fun readWander(obj: JSONObject, base: WanderSpec): WanderSpec {
        return base.copy(
            retargetMinMs = longNum(obj, "retargetMinMs", base.retargetMinMs).coerceAtLeast(0L),
            retargetMaxMs = longNum(obj, "retargetMaxMs", base.retargetMaxMs).coerceAtLeast(0L),
            pauseMinMs = longNum(obj, "pauseMinMs", base.pauseMinMs).coerceAtLeast(0L),
            pauseMaxMs = longNum(obj, "pauseMaxMs", base.pauseMaxMs).coerceAtLeast(0L),
        )
    }

    private fun readBreath(obj: JSONObject, base: BreathSpec): BreathSpec {
        val values = obj.optJSONArray("squashY")
        val from = values?.finiteAt(0) ?: base.from
        val to = values?.finiteAt(1) ?: base.to
        return base.copy(
            from = from,
            to = to,
            periodMs = longNum(obj, "periodMs", base.periodMs).coerceAtLeast(1L),
        )
    }

    private fun readFps(obj: JSONObject, base: FpsSpec): FpsSpec {
        return base.copy(
            loops = intNum(obj, "loops", base.loops).coerceAtLeast(1),
            gestures = intNum(obj, "gestures", base.gestures).coerceAtLeast(1),
        )
    }

    private fun readSizes(obj: JSONObject?, base: Map<String, SizeSpec>): Map<String, SizeSpec> {
        if (obj == null) {
            return base
        }
        val out = LinkedHashMap(base)
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val value = obj.opt(name)
            if (value is JSONObject) {
                val fallback = base[name] ?: SizeSpec(34f, 95f)
                val w = positive(value, "w", fallback.w)
                val h = positive(value, "h", fallback.h)
                out[name] = SizeSpec(w, h)
            }
        }
        return out
    }

    private fun readTiles(
        obj: JSONObject?,
        base: Map<String, TileStateSpec>,
    ): Map<String, TileStateSpec> {
        if (obj == null) {
            return base
        }
        val out = LinkedHashMap(base)
        val names = obj.keys()
        while (names.hasNext()) {
            val name = names.next()
            val value = obj.opt(name)
            if (value is JSONObject) {
                val fallback = base[name] ?: base.getValue("default")
                out[name] = TileStateSpec(
                    label = value.optString("label", fallback.label).ifBlank { fallback.label },
                    dayBg = hex(value.opt("dayBg")) ?: fallback.dayBg,
                    dayEyes = hex(value.opt("dayEyes")) ?: fallback.dayEyes,
                    nightBg = hex(value.opt("nightBg")) ?: fallback.nightBg,
                    nightEyes = hex(value.opt("nightEyes")) ?: fallback.nightEyes,
                )
            }
        }
        return out
    }

    private fun readShapes(array: JSONArray?): List<String>? {
        if (array == null) {
            return null
        }
        val names = ArrayList<String>()
        for (i in 0 until array.length()) {
            val name = shapeName(array.opt(i)) ?: continue
            if (name !in names) {
                names.add(name)
            }
        }
        return names.ifEmpty { null }
    }

    private fun readNames(array: JSONArray?): List<String>? {
        if (array == null) {
            return null
        }
        val names = ArrayList<String>()
        for (i in 0 until array.length()) {
            val name = array.opt(i) as? String ?: continue
            if (name.isNotBlank()) {
                names.add(name)
            }
        }
        return names
    }

    private fun shapeName(value: Any?): String? {
        val text = value as? String ?: return null
        return if (text in KNOWN_SHAPES) text else null
    }

    private fun fillFrom(value: Any?): String? {
        return if (value == "top" || value == "bottom") value as String else null
    }

    private fun hex(value: Any?): String? {
        val text = value as? String ?: return null
        return if (hexToArgb(text, Int.MIN_VALUE) != Int.MIN_VALUE || isClearHex(text)) text else null
    }

    private fun isClearHex(text: String): Boolean {
        return hexToArgb(text, 0) == hexToArgb(text, 1)
    }

    private fun textOrNull(obj: JSONObject, key: String): String? {
        val value = obj.opt(key)
        val text = value as? String ?: return null
        return text.ifBlank { null }
    }

    private fun finite(obj: JSONObject, key: String, fallback: Float): Float {
        return obj.finiteOrNull(key) ?: fallback
    }

    private fun positive(obj: JSONObject, key: String, fallback: Float): Float {
        val value = obj.finiteOrNull(key) ?: return fallback
        return if (value > 0f) value else fallback
    }

    private fun positiveOrNull(obj: JSONObject, key: String): Float? {
        val value = obj.finiteOrNull(key) ?: return null
        return if (value > 0f) value else null
    }

    private fun JSONObject.finiteOrNull(key: String): Float? {
        if (!has(key) || isNull(key)) {
            return null
        }
        val value = opt(key)
        if (value !is Number) {
            return null
        }
        val number = value.toDouble()
        if (!number.isFinite()) {
            return null
        }
        return number.toFloat()
    }

    private fun JSONArray.finiteAt(index: Int): Float? {
        if (index < 0 || index >= length()) {
            return null
        }
        val value = opt(index)
        if (value !is Number) {
            return null
        }
        val number = value.toDouble()
        return if (number.isFinite()) number.toFloat() else null
    }

    private fun intNum(obj: JSONObject, key: String, fallback: Int): Int {
        val value = obj.opt(key)
        if (value !is Number) {
            return fallback
        }
        val number = value.toDouble()
        if (!number.isFinite()) {
            return fallback
        }
        return number.toInt()
    }

    private fun longNum(obj: JSONObject, key: String, fallback: Long): Long {
        val value = obj.opt(key)
        if (value !is Number) {
            return fallback
        }
        val number = value.toDouble()
        if (!number.isFinite()) {
            return fallback
        }
        return number.toLong()
    }

    private val KNOWN_SHAPES = setOf("pill", "oval", "circle", "half", "bowl", "crescent", "tri")
}
