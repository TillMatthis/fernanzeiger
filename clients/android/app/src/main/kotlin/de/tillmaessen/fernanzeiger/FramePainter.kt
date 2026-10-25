package de.tillmaessen.fernanzeiger

import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.view.View
import de.tillmaessen.fernanzeiger.proto.CalendarEvent
import de.tillmaessen.fernanzeiger.proto.ForecastReport
import de.tillmaessen.fernanzeiger.template.CalendarSource
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.PageSpec
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import de.tillmaessen.fernanzeiger.template.widgetKey
import java.util.Locale
import kotlin.math.min

/** Draws the rail, pages, overview miniatures, and the slider sheet. */
internal class FramePainter(view: View) {
    private val fonts = PanelType(view)
    private val display = fonts.display
    private val regular = fonts.regular
    private val semi = fonts.semi
    private val bold = fonts.bold
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val layer = Paint()
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG)
    private val rect = RectF()
    private val clip = Path()
    private val dash = DashPathEffect(floatArrayOf(8f, 6f), 0f)
    private val iconPaths = HashMap<Icon, Path>()
    private val feeds = FeedPainter(view)

    fun drawRail(
        canvas: Canvas,
        template: FrameTemplate?,
        pageId: String,
        overview: Boolean,
        link: LinkStatus,
    ) {
        fill.ink(PanelTheme.rail, 1f)
        canvas.drawRect(0f, 0f, PanelGrid.RAIL_W.toFloat(), PanelGrid.SCREEN_H.toFloat(), fill)
        val dot = when (link) {
            LinkStatus.Connected -> PanelTheme.accent
            LinkStatus.Connecting -> PanelTheme.muted
            LinkStatus.Disconnected -> PanelTheme.critical
        }
        fill.ink(dot, 1f)
        canvas.drawCircle(PanelGrid.RAIL_W / 2f, 12f, 4f, fill)
        if (template == null) {
            return
        }
        for (slot in PanelHit.rail(template)) {
            val active = if (slot.overview) overview else !overview && slot.page == pageId
            val fg = if (active) PanelTheme.text else PanelTheme.muted
            if (active) {
                round(canvas, slot.box, PanelGrid.RADIUS, PanelTheme.surface2, 1f)
                val markTop = slot.box.top + (PanelGrid.RAIL_ITEM - 48f) / 2f
                round(
                    canvas,
                    Box(0f, markTop, 4f, markTop + 48f),
                    2f,
                    PanelTheme.accent,
                    1f,
                )
            }
            val icon = Icons.get(slot.icon)
            val iconLeft = slot.box.left + (slot.box.width - PanelGrid.ICON) / 2f
            val iconTop = slot.box.top + 16f
            drawIcon(canvas, icon, iconLeft, iconTop, PanelGrid.ICON.toFloat(), fg, 1f)
            style(PanelTheme.railLabel, bold, Paint.Align.CENTER, PanelTheme.trackRail, fg, 1f)
            val label = fit(FrameLabels.upper(slot.label), slot.box.width - 8f)
            canvas.drawText(label, slot.box.left + slot.box.width / 2f, slot.box.top + 64f, text)
        }
    }

    fun drawPage(
        canvas: Canvas,
        page: PageSpec,
        faces: Map<String, ControlFace>,
        pressedKey: String?,
        pressAlpha: Float,
        nowMs: Long,
        feed: PanelFeed,
    ) {
        for (widget in page.widgets) {
            val key = widgetKey(page.id, widget.id)
            val alpha = if (key == pressedKey) pressAlpha else 1f
            val box = PanelGrid.rect(widget.col, widget.row, widget.w, widget.h)
            when (widget.kind) {
                "light", "switch" -> drawControl(canvas, widget, box, faces[key], alpha)
                "room" -> drawRoom(canvas, widget, box, faces[key], roomCoverFace(widget, feed), alpha)
                "clock" -> drawClock(canvas, widget, box, nowMs, alpha)
                "title" -> drawTitle(canvas, widget, box, alpha)
                "weather" -> feeds.weather(canvas, widget, box, feed, nowMs, alpha)
                "calendar" -> feeds.calendar(canvas, page, widget, box, feed, nowMs, alpha)
                "climate" -> feeds.climateTile(canvas, widget, box, feed.climates, alpha)
                "assistant", "habitat" -> round(canvas, box, PanelGrid.RADIUS, PanelTheme.cream, alpha)
                "scene" -> drawScene(canvas, widget, box, widget.entity.single() in feed.flashing, alpha)
                "scene_bar" -> drawSceneBar(canvas, widget, box, feed, alpha)
                "cover", "cover_group" -> drawCover(canvas, widget, box, coverFace(widget, feed), alpha)
                "sensor", "binary_sensor" -> drawSensor(canvas, widget, box, widget.entity.single()?.let { feed.sensors[it] }, alpha)
                else -> drawPlaceholder(canvas, widget, box, alpha)
            }
        }
    }

    fun drawOverview(
        canvas: Canvas,
        template: FrameTemplate,
        faces: Map<String, ControlFace>,
        pressedKey: String?,
        pressAlpha: Float,
        nowMs: Long,
        feed: PanelFeed,
    ) {
        style(PanelTheme.title, display, Paint.Align.LEFT, 0f, PanelTheme.text, 1f)
        canvas.drawText(FrameLabels.OVERVIEW, PanelGrid.CONTENT_X.toFloat(), 72f, text)
        val hidden = template.pages.count { it.hidden }
        style(PanelTheme.body, regular, Paint.Align.RIGHT, 0f, PanelTheme.muted, 1f)
        canvas.drawText(
            FrameLabels.overviewCaption(template.pages.size, hidden),
            (PanelGrid.CONTENT_X + PanelGrid.span(PanelGrid.COLS)).toFloat(),
            68f,
            text,
        )
        for (card in PanelHit.overviewCards(template.pages)) {
            val key = "overview/${card.page.id}"
            val pressed = if (key == pressedKey) pressAlpha else 1f
            val alpha = pressed * if (card.page.hidden) 0.55f else 1f
            layer.alpha = (alpha * 255f).toInt().coerceIn(0, 255)
            rect.set(card.outer.left, card.outer.top, card.outer.right, card.outer.bottom)
            val layerId = canvas.saveLayer(rect, layer)
            round(canvas, card.outer, PanelGrid.RADIUS, PanelTheme.surface, 1f)
            canvas.save()
            clip.rewind()
            rect.set(card.preview.left, card.preview.top, card.preview.right, card.preview.bottom)
            clip.addRoundRect(rect, PanelGrid.RADIUS_SM, PanelGrid.RADIUS_SM, Path.Direction.CW)
            canvas.clipPath(clip)
            fill.ink(PanelTheme.bg, 1f)
            canvas.drawRect(rect, fill)
            val scale = min(
                card.preview.width / PanelGrid.span(PanelGrid.COLS),
                card.preview.height / PanelGrid.span(PanelGrid.ROWS),
            )
            canvas.translate(card.preview.left, card.preview.top)
            canvas.scale(scale, scale)
            canvas.translate(-PanelGrid.CONTENT_X.toFloat(), -PanelGrid.CONTENT_Y.toFloat())
            drawPage(canvas, card.page, faces, pressedKey = null, pressAlpha = 1f, nowMs = nowMs, feed = feed)
            canvas.restore()
            if (card.page.hidden) {
                stroke.ink(PanelTheme.muted, 1f)
                stroke.strokeWidth = 2f
                stroke.pathEffect = dash
                rect.set(card.preview.left, card.preview.top, card.preview.right, card.preview.bottom)
                canvas.drawRoundRect(rect, PanelGrid.RADIUS_SM, PanelGrid.RADIUS_SM, stroke)
                stroke.pathEffect = null
            }
            style(PanelTheme.overviewName, semi, Paint.Align.LEFT, 0f, PanelTheme.text, 1f)
            val nameTop = card.preview.bottom + 8f
            canvas.drawText(fit(card.page.title, card.outer.width * 0.62f), card.outer.left + 12f, nameTop + 18f, text)
            if (card.page.hidden) {
                drawChip(canvas, FrameLabels.upper(FrameLabels.HIDDEN), card.outer.right - 12f, nameTop, alignRight = true)
            }
            canvas.restoreToCount(layerId)
        }
    }

    fun drawHeat(canvas: Canvas, entityId: String, face: ClimateFace?, reveal: Float) {
        feeds.heat(canvas, entityId, face, reveal)
    }

    fun drawEmpty(canvas: Canvas) {
        style(PanelTheme.body, regular, Paint.Align.CENTER, 0f, PanelTheme.muted, 1f)
        canvas.drawText(
            FrameLabels.EMPTY,
            PanelGrid.CONTENT_X + PanelGrid.span(PanelGrid.COLS) / 2f,
            PanelGrid.SCREEN_H / 2f,
            text,
        )
    }

    fun drawOverlay(
        canvas: Canvas,
        template: FrameTemplate,
        key: String,
        faces: Map<String, ControlFace>,
        reveal: Float,
    ) {
        if (reveal <= 0.01f) {
            return
        }
        val (page, widget) = template.widget(key) ?: return
        val face = faces[key]
        fill.color = PanelTheme.bg
        fill.alpha = (0.82f * reveal * 255f).toInt()
        canvas.drawRect(0f, 0f, PanelGrid.SCREEN_W.toFloat(), PanelGrid.SCREEN_H.toFloat(), fill)
        canvas.save()
        canvas.translate(0f, Motion.SLIDE_PX * (1f - reveal))
        val panel = PanelHit.overlayPanel
        round(canvas, panel, PanelGrid.RADIUS, PanelTheme.surface, 1f)
        val close = PanelHit.closeBox(panel)
        fill.ink(PanelTheme.surface2, 1f)
        canvas.drawCircle(close.left + close.width / 2f, close.top + close.height / 2f, 32f, fill)
        drawIcon(canvas, Icons.x, close.left + 16f, close.top + 16f, 32f, PanelTheme.text, 1f)
        style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
        val kindWord = when (widget.kind) {
            "switch" -> FrameLabels.SWITCH
            "room" -> FrameLabels.ROOM
            else -> FrameLabels.LIGHT
        }
        canvas.drawText(
            FrameLabels.upper("${page.title} · $kindWord"),
            panel.left + PanelGrid.OVERLAY_PAD,
            panel.top + 48f,
            text,
        )
        style(PanelTheme.title, display, Paint.Align.LEFT, 0f, PanelTheme.text, 1f)
        canvas.drawText(
            fit(widget.optionText("label") ?: widget.label, close.left - panel.left - 48f),
            panel.left + PanelGrid.OVERLAY_PAD,
            panel.top + 96f,
            text,
        )
        if (widget.kind == "room") {
            drawRoomSheet(canvas, widget, face)
        } else {
            drawDimmerSheet(canvas, widget, face)
        }
        canvas.restore()
    }

    private fun drawDimmerSheet(canvas: Canvas, widget: WidgetSpec, face: ControlFace?) {
        val slider = PanelHit.overlaySlider()
        drawBrightnessSlider(canvas, slider, face)
        val column = slider.right + 40f
        style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
        canvas.drawText(FrameLabels.upper(FrameLabels.BRIGHTNESS), column, slider.top + 18f, text)
        drawBrightnessNumber(canvas, column, slider.top + 140f, face)
        val presets = PanelHit.overlayPresets(widget)
        val boxes = PanelHit.overlayPresetBoxes(presets.size)
        style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
        canvas.drawText(FrameLabels.upper(FrameLabels.PRESETS), column, boxes.first().top - 16f, text)
        presets.forEachIndexed { index, value ->
            drawPill(canvas, boxes[index], presetLabel(value), presetActive(face, value), onAmber = false, overlay = true)
        }
    }

    private fun drawRoomSheet(canvas: Canvas, widget: WidgetSpec, face: ControlFace?) {
        val hasColor = widget.optionBool("color")
        val covers = PanelHit.roomCoverIds(widget).filter { !it.startsWith("TODO") }
        val hasCover = covers.isNotEmpty()
        val dimmer = face?.dimmer == true || widget.wantsDimmer()
        val slider = PanelHit.overlaySlider()
        val column = slider.right + 40f
        if (dimmer) {
            drawBrightnessSlider(canvas, slider, face)
            style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
            canvas.drawText(FrameLabels.upper(FrameLabels.BRIGHTNESS), column, slider.top + 18f, text)
            drawBrightnessNumber(canvas, column, slider.top + 140f, face)
            val presets = PanelHit.overlayPresets(widget)
            val boxes = PanelHit.roomBrightnessPresetBoxes(presets.size, hasColor, hasCover)
            if (boxes.isNotEmpty()) {
                style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
                canvas.drawText(FrameLabels.upper(FrameLabels.PRESETS), column, boxes.first().top - 16f, text)
                presets.forEachIndexed { index, value ->
                    drawPill(canvas, boxes[index], presetLabel(value), presetActive(face, value), onAmber = false, overlay = true)
                }
            }
        } else {
            style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
            canvas.drawText(FrameLabels.upper(FrameLabels.STATE), column, slider.top + 18f, text)
            val state = when {
                face?.unavailable == true -> FrameLabels.UNAVAILABLE
                face?.on == true -> FrameLabels.ON
                else -> FrameLabels.OFF
            }
            style(PanelTheme.valueXl, semi, Paint.Align.LEFT, PanelTheme.trackValue, PanelTheme.text, 1f)
            canvas.drawText(state, column, slider.top + 140f, text)
        }
        if (hasColor) {
            val boxes = PanelHit.roomColorBoxes(hasCover)
            style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
            canvas.drawText(FrameLabels.upper(FrameLabels.COLOR), column, boxes.first().top - 16f, text)
            PanelHit.roomColors.forEachIndexed { index, (label, _) ->
                drawPill(canvas, boxes[index], label, active = false, onAmber = false, overlay = true)
            }
        }
        if (hasCover) {
            val boxes = PanelHit.roomCoverBoxes()
            style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
            canvas.drawText(FrameLabels.upper(FrameLabels.BLINDS), column, boxes.first().top - 16f, text)
            val labels = listOf(FrameLabels.COVER_UP, FrameLabels.COVER_STOP, FrameLabels.COVER_DOWN)
            labels.forEachIndexed { index, label ->
                drawPill(canvas, boxes[index], label, active = false, onAmber = false, overlay = true)
            }
        }
    }

    private fun drawBrightnessSlider(canvas: Canvas, slider: Box, face: ControlFace?) {
        val fraction = ((face?.brightness ?: 0) / TileBoard.FULL.toFloat()).coerceIn(0f, 1f)
        round(canvas, slider, PanelGrid.RADIUS, PanelTheme.surface2, 1f)
        canvas.save()
        clip.rewind()
        rect.set(slider.left, slider.top, slider.right, slider.bottom)
        clip.addRoundRect(rect, PanelGrid.RADIUS, PanelGrid.RADIUS, Path.Direction.CW)
        canvas.clipPath(clip)
        val fillTop = slider.bottom - slider.height * fraction
        fill.ink(PanelTheme.accent, 1f)
        canvas.drawRect(slider.left, fillTop, slider.right, slider.bottom, fill)
        canvas.restore()
        val knobY = fillTop.coerceIn(slider.top + 12f, slider.bottom - 12f)
        round(
            canvas,
            Box(slider.left + 40f, knobY - 4f, slider.right - 40f, knobY + 4f),
            4f,
            PanelTheme.ink,
            1f,
        )
    }

    private fun drawBrightnessNumber(canvas: Canvas, column: Float, baseline: Float, face: ControlFace?) {
        val percent = TileBoard.percent(face?.brightness ?: 0)
        style(PanelTheme.valueXl, semi, Paint.Align.LEFT, PanelTheme.trackValue, PanelTheme.text, 1f)
        val number = if (face?.unavailable == true) FrameLabels.UNAVAILABLE else percent.toString()
        canvas.drawText(number, column, baseline, text)
        if (face?.unavailable != true) {
            val numberWidth = text.measureText(number)
            style(PanelTheme.unitXl, semi, Paint.Align.LEFT, 0f, PanelTheme.muted, 1f)
            canvas.drawText("%", column + numberWidth + 8f, baseline, text)
        }
    }

    fun drawDetails(
        canvas: Canvas,
        template: FrameTemplate,
        key: String,
        faces: Map<String, ControlFace>,
        climates: Map<String, ClimateFace>,
        sensors: Map<String, SensorFace>,
        reveal: Float,
    ) {
        if (reveal <= 0.01f) {
            return
        }
        val (page, widget) = template.widget(key) ?: return
        val face = faces[key]
        val sensor = if (widget.kind == "sensor" || widget.kind == "binary_sensor") widget.entity.single()?.let { sensors[it] } else null
        fill.color = PanelTheme.bg
        fill.alpha = (0.82f * reveal * 255f).toInt()
        canvas.drawRect(0f, 0f, PanelGrid.SCREEN_W.toFloat(), PanelGrid.SCREEN_H.toFloat(), fill)
        canvas.save()
        canvas.translate(0f, Motion.SLIDE_PX * (1f - reveal))
        val panel = PanelHit.detailsPanel
        round(canvas, panel, PanelGrid.RADIUS, PanelTheme.surface, 1f)
        val close = PanelHit.closeBox(panel)
        fill.ink(PanelTheme.surface2, 1f)
        canvas.drawCircle(close.left + 32f, close.top + 32f, 32f, fill)
        drawIcon(canvas, Icons.x, close.left + 16f, close.top + 16f, 32f, PanelTheme.text, 1f)
        style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
        canvas.drawText(FrameLabels.upper(page.title), panel.left + 32f, panel.top + 48f, text)
        style(PanelTheme.title, display, Paint.Align.LEFT, 0f, PanelTheme.text, 1f)
        canvas.drawText(
            widget.optionText("label") ?: sensor?.name?.takeIf { it.isNotEmpty() } ?: widget.label,
            panel.left + 32f,
            panel.top + 100f,
            text,
        )
        val lines = ArrayList<String>()
        lines.add("${FrameLabels.KIND}: ${widget.kind}")
        val entities = widget.entity.all()
        if (entities.isNotEmpty()) {
            lines.add("${FrameLabels.ENTITY}: ${entities.joinToString(", ")}")
        }
        if (face != null) {
            val state = when {
                face.unavailable -> FrameLabels.UNAVAILABLE
                face.on -> FrameLabels.ON
                else -> FrameLabels.OFF
            }
            lines.add("${FrameLabels.STATE}: $state")
            if (face.dimmer) {
                lines.add("${FrameLabels.BRIGHTNESS}: ${TileBoard.percent(face.brightness)} %")
            }
        }
        if (widget.kind == "sensor" || widget.kind == "binary_sensor") {
            val reading = Sensors.reading(sensor, widget.optionText("unit"), widget.optionInt("decimals"))
            lines.addAll(Sensors.detailLines(sensor, reading))
        }
        if (widget.kind == "climate") {
            val climate = widget.entity.single()?.let { climates[it] }
            lines.add("${FrameLabels.MODE}: ${climate?.let { ClimateText.modeLabel(it.mode) } ?: "—"}")
            lines.add("${FrameLabels.TARGET}: ${climate?.target?.let { "${ClimateText.fixed(it)}°" } ?: "—"}")
            lines.add("${FrameLabels.CURRENT}: ${climate?.current?.let { "${ClimateText.degrees(it)}°" } ?: "—"}")
        }
        var y = panel.top + 160f
        style(PanelTheme.name, semi, Paint.Align.LEFT, 0f, PanelTheme.text, 1f)
        for (line in lines) {
            canvas.drawText(fit(line, panel.width - 64f), panel.left + 32f, y, text)
            y += 40f
        }
        canvas.restore()
    }

    private fun drawRoom(
        canvas: Canvas,
        widget: WidgetSpec,
        box: Box,
        face: ControlFace?,
        cover: CoverFace?,
        alpha: Float,
    ) {
        drawControl(canvas, widget, box, face, alpha, coverLine = if (widget.w >= 2) FrameLabels.coverLine(cover?.motion) else null)
    }

    private fun drawControl(
        canvas: Canvas,
        widget: WidgetSpec,
        box: Box,
        face: ControlFace?,
        alpha: Float,
        coverLine: String? = null,
    ) {
        val unavailable = face?.unavailable == true
        val on = face?.on == true && !unavailable
        val dimmer = face?.dimmer == true
        val ink = if (on) PanelTheme.onLight() else PanelTheme.offTile()
        val fade = alpha * if (unavailable) 0.5f else 1f
        round(canvas, box, PanelGrid.RADIUS, ink.bg, fade)
        val pad = PanelGrid.TILE_PAD.toFloat()
        val label = FrameLabels.upper(widget.optionText("label") ?: widget.kind)
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, fade)
        val labelMax = box.width - pad * 2f - PanelGrid.ICON - 8f
        canvas.drawText(tracked(label, labelMax, labelTrack), box.left + pad, box.top + pad + labelSize, text)
        drawIcon(
            canvas,
            Icons.forKind(widget.kind, widget.optionText("icon")),
            box.right - pad - PanelGrid.ICON,
            box.top + pad,
            PanelGrid.ICON.toFloat(),
            if (on) ink.fg else ink.sub,
            fade,
        )
        if (widget.placeholder) {
            drawChip(canvas, FrameLabels.TODO, box.right - pad, box.top + 52f, alignRight = true, alpha = fade)
        }
        val large = widget.w >= 2 && widget.h >= 2
        val medium = widget.w >= 2 && widget.h == 1
        val showPercent = dimmer && on && !unavailable
        val word = when {
            unavailable -> FrameLabels.UNAVAILABLE
            showPercent -> null
            on -> FrameLabels.ON
            else -> FrameLabels.OFF
        }
        val valueSize = if (large) PanelTheme.valueL else PanelTheme.value
        val valueBaseline = when {
            large -> box.top + 150f
            medium && coverLine != null -> box.bottom - pad - 28f
            medium && dimmer -> box.bottom - pad - 28f - (if (on) 16f else 0f)
            else -> box.bottom - pad
        }
        if (word == null) {
            style(valueSize, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, fade)
            val number = TileBoard.percent(face?.brightness ?: 0).toString()
            canvas.drawText(number, box.left + pad, valueBaseline, text)
            val width = text.measureText(number)
            style(if (large) 28f else PanelTheme.unit, semi, Paint.Align.LEFT, 0f, ink.sub, fade)
            canvas.drawText("%", box.left + pad + width + 2f, valueBaseline, text)
        } else {
            style(valueSize, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, fade)
            canvas.drawText(word, box.left + pad, valueBaseline, text)
        }
        if (coverLine != null && (medium || large)) {
            style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, ink.sub, fade)
            canvas.drawText(fit(coverLine, box.width - pad * 2), box.left + pad, box.bottom - pad, text)
        } else if (medium && dimmer) {
            style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, ink.sub, fade)
            canvas.drawText(fit(FrameLabels.DIMMER_HINT, box.width - pad * 2), box.left + pad, box.bottom - pad - (if (on) 16f else 0f), text)
            if (on) {
                drawBar(canvas, box.left + pad, box.right - pad, box.bottom - pad, (face?.brightness ?: 0) / TileBoard.FULL.toFloat(), ink, fade)
            }
        }
        if (large && dimmer) {
            val presets = PanelHit.largePresets(widget)
            val boxes = PanelHit.presetBoxes(box, presets.size)
            presets.forEachIndexed { index, value ->
                drawPill(canvas, boxes[index], presetLabel(value), presetActive(face, value), onAmber = on, alpha = fade)
            }
        }
    }

    /**
     * A sensor or binary sensor: the off tile with its value at the bottom, amber while a binary
     * sensor is on. No tap; `design/widgets/sensor.md`.
     */
    private fun drawSensor(canvas: Canvas, widget: WidgetSpec, box: Box, face: SensorFace?, alpha: Float) {
        val reading = Sensors.reading(face, widget.optionText("unit"), widget.optionInt("decimals"))
        val ink = if (reading.active) PanelTheme.onLight() else PanelTheme.tint(widget.optionText("tint"))
        val fade = alpha * if (reading.unavailable) 0.5f else 1f
        round(canvas, box, PanelGrid.RADIUS, ink.bg, fade)
        val pad = PanelGrid.TILE_PAD.toFloat()
        val name = widget.optionText("label") ?: face?.name?.takeIf { it.isNotEmpty() } ?: FrameLabels.kindTitle(widget.kind)
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, fade)
        val labelMax = box.width - pad * 2f - PanelGrid.ICON - 8f
        canvas.drawText(tracked(FrameLabels.upper(name), labelMax, labelTrack), box.left + pad, box.top + pad + labelSize, text)
        drawIcon(
            canvas,
            Icons.get(widget.optionText("icon") ?: Sensors.icon(face)) ?: Icons.gauge,
            box.right - pad - PanelGrid.ICON,
            box.top + pad,
            PanelGrid.ICON.toFloat(),
            if (reading.active) ink.fg else ink.sub,
            fade,
        )
        if (widget.placeholder) {
            drawChip(canvas, FrameLabels.TODO, box.right - pad, box.top + 52f, alignRight = true, alpha = fade)
        }
        val large = widget.w >= 2 && widget.h >= 2
        val baseline = if (large) box.top + 150f else box.bottom - pad
        val unitSize = if (large) 28f else PanelTheme.unit
        var unitWidth = 0f
        var gap = 0f
        if (reading.unit.isNotEmpty()) {
            style(unitSize, semi, Paint.Align.LEFT, 0f, ink.sub, fade)
            gap = Sensors.unitGap(reading.unit)
            unitWidth = gap + text.measureText(reading.unit)
        }
        style(if (large) PanelTheme.valueL else PanelTheme.value, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, fade)
        val shown = fit(reading.value, box.width - pad * 2f - unitWidth)
        canvas.drawText(shown, box.left + pad, baseline, text)
        if (reading.unit.isNotEmpty()) {
            val valueWidth = text.measureText(shown)
            style(unitSize, semi, Paint.Align.LEFT, 0f, ink.sub, fade)
            canvas.drawText(reading.unit, box.left + pad + valueWidth + gap, baseline, text)
        }
    }

    private fun drawClock(canvas: Canvas, widget: WidgetSpec, box: Box, nowMs: Long, alpha: Float) {
        val ink = PanelTheme.tint(widget.optionText("tint"))
        round(canvas, box, PanelGrid.RADIUS, ink.bg, alpha)
        val face = ClockFormat.face(nowMs)
        val pad = PanelGrid.TILE_PAD.toFloat()
        if (widget.optionBool("show_date", default = true) && widget.h >= 2) {
            style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, ink.sub, alpha)
            canvas.drawText(FrameLabels.upper(face.date), box.left + pad, box.top + pad + PanelTheme.label, text)
        }
        if (widget.optionBool("show_week", default = true) && widget.w >= 2 && widget.h >= 2) {
            style(PanelTheme.label, bold, Paint.Align.RIGHT, PanelTheme.trackLabel, ink.sub, alpha)
            canvas.drawText(FrameLabels.upper(face.week), box.right - pad, box.top + pad + PanelTheme.label, text)
        }
        val gravitas = widget.w >= 2
        val size = when {
            widget.w >= 4 && widget.h >= 2 -> PanelTheme.clock
            widget.h >= 2 && widget.w >= 2 -> PanelTheme.clockL
            widget.w >= 2 -> PanelTheme.clockM
            else -> PanelTheme.value
        }
        val subtitle = widget.optionText("greeting") ?: widget.optionText("subtitle")
        val clockBaseline = if (subtitle != null) box.bottom - pad - 36f else box.bottom - pad - 8f
        style(size, if (gravitas) display else semi, Paint.Align.LEFT, 0f, ink.fg, alpha)
        canvas.drawText(face.time, box.left + pad, clockBaseline, text)
        if (subtitle != null) {
            style(PanelTheme.unit, semi, Paint.Align.LEFT, 0f, ink.sub, alpha)
            canvas.drawText(fit(subtitle, box.width - pad * 2), box.left + pad, box.bottom - pad, text)
        }
    }

    private fun drawTitle(canvas: Canvas, widget: WidgetSpec, box: Box, alpha: Float) {
        round(canvas, box, PanelGrid.RADIUS, PanelTheme.surface, alpha)
        val pad = PanelGrid.TILE_PAD.toFloat()
        style(PanelTheme.title, display, Paint.Align.LEFT, 0f, PanelTheme.text, alpha)
        val title = widget.optionText("text") ?: widget.label
        canvas.drawText(fit(title, box.width - pad * 2), box.left + pad, box.top + pad + 36f, text)
        val subtitle = widget.optionText("subtitle")
        if (subtitle != null) {
            style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, PanelTheme.muted, alpha)
            canvas.drawText(fit(subtitle, box.width - pad * 2), box.left + pad, box.bottom - pad, text)
        }
    }

    private fun drawPlaceholder(canvas: Canvas, widget: WidgetSpec, box: Box, alpha: Float) {
        val ink = PanelTheme.tint(widget.optionText("tint"))
        round(canvas, box, PanelGrid.RADIUS, ink.bg, alpha)
        val pad = PanelGrid.TILE_PAD.toFloat()
        val header = widget.optionText("label") ?: FrameLabels.kindTitle(widget.kind)
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, alpha)
        val headerMax = box.width - pad * 2f - PanelGrid.ICON - 8f
        canvas.drawText(tracked(FrameLabels.upper(header), headerMax, labelTrack), box.left + pad, box.top + pad + labelSize, text)
        drawIcon(
            canvas,
            Icons.forKind(widget.kind, widget.optionText("icon")),
            box.right - pad - PanelGrid.ICON,
            box.top + pad,
            PanelGrid.ICON.toFloat(),
            ink.sub,
            alpha,
        )
        style(PanelTheme.value, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, alpha)
        canvas.drawText(FrameLabels.UNAVAILABLE, box.left + pad, box.bottom - pad, text)
        if (widget.placeholder) {
            drawChip(canvas, FrameLabels.TODO, box.right - pad, box.top + 52f, alignRight = true, alpha = alpha)
        }
    }

    /** A scene tile. It lights up for a moment after a tap, because a scene has no on/off state. */
    private fun drawScene(canvas: Canvas, widget: WidgetSpec, box: Box, flash: Boolean, alpha: Float) {
        val ink = if (flash) PanelTheme.onLight() else PanelTheme.tint(widget.optionText("tint"))
        round(canvas, box, PanelGrid.RADIUS, ink.bg, alpha)
        val pad = PanelGrid.TILE_PAD.toFloat()
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, alpha)
        val headerMax = box.width - pad * 2f - PanelGrid.ICON - 8f
        canvas.drawText(tracked(FrameLabels.upper(FrameLabels.SCENE), headerMax, labelTrack), box.left + pad, box.top + pad + labelSize, text)
        drawIcon(
            canvas,
            Icons.forKind(widget.kind, widget.optionText("icon")),
            box.right - pad - PanelGrid.ICON,
            box.top + pad,
            PanelGrid.ICON.toFloat(),
            ink.sub,
            alpha,
        )
        val name = widget.optionText("label") ?: widget.kind
        val max = box.width - pad * 2
        style(20f, semi, Paint.Align.LEFT, 0f, ink.fg, alpha)
        val lines = FrameLabels.wrapTwo(name) { line -> text.measureText(line) <= max }
        lines.forEachIndexed { index, line ->
            val y = box.bottom - pad - (lines.size - 1 - index) * 22f
            canvas.drawText(fit(line, max), box.left + pad, y, text)
        }
        if (widget.placeholder) {
            drawChip(canvas, FrameLabels.TODO, box.right - pad, box.top + 52f, alignRight = true, alpha = alpha)
        }
    }

    /** One pill per scene along the bottom. A pill with a `TODO` id is dimmed and does nothing. */
    private fun drawSceneBar(canvas: Canvas, widget: WidgetSpec, box: Box, feed: PanelFeed, alpha: Float) {
        val ink = PanelTheme.tint(widget.optionText("tint"))
        round(canvas, box, PanelGrid.RADIUS, ink.bg, alpha)
        val pad = PanelGrid.TILE_PAD.toFloat()
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, alpha)
        val header = widget.optionText("label") ?: FrameLabels.kindTitle(widget.kind)
        val headerMax = box.width - pad * 2f - PanelGrid.ICON - 8f
        canvas.drawText(tracked(FrameLabels.upper(header), headerMax, labelTrack), box.left + pad, box.top + pad + labelSize, text)
        drawIcon(
            canvas,
            Icons.forKind(widget.kind, widget.optionText("icon")),
            box.right - pad - PanelGrid.ICON,
            box.top + pad,
            PanelGrid.ICON.toFloat(),
            ink.sub,
            alpha,
        )
        val ids = widget.entity.all()
        val pills = PanelHit.presetBoxes(box, ids.size)
        ids.forEachIndexed { index, id ->
            val name = feed.sceneNames[id] ?: SceneBoard.fallbackName(id)
            val fade = alpha * if (id.startsWith("TODO")) 0.5f else 1f
            drawPill(canvas, pills[index], name, active = id in feed.flashing, onAmber = false, alpha = fade)
        }
        if (widget.placeholder) {
            drawChip(canvas, FrameLabels.TODO, box.right - pad, box.top + 52f, alignRight = true, alpha = alpha)
        }
    }

    private fun roomCoverFace(widget: WidgetSpec, feed: PanelFeed): CoverFace? {
        val ids = PanelHit.roomCoverIds(widget)
        if (ids.isEmpty()) {
            return null
        }
        return CoverBoard.aggregate(ids.map { feed.covers[it] })
    }

    private fun coverFace(widget: WidgetSpec, feed: PanelFeed): CoverFace? {
        return CoverBoard.aggregate(widget.entity.all().map { id -> feed.covers[id] })
    }

    /**
     * A cover tile in the light-tile style: amber while it is open or moving.
     * Tiles at least two cells wide also get their buttons along the bottom.
     */
    private fun drawCover(canvas: Canvas, widget: WidgetSpec, box: Box, face: CoverFace?, alpha: Float) {
        val motion = face?.motion ?: CoverMotion.Unavailable
        val active = motion == CoverMotion.Open || motion == CoverMotion.Opening || motion == CoverMotion.Closing
        val ink = if (active) PanelTheme.onLight() else PanelTheme.offTile()
        val fade = alpha * if (face == null) 0.5f else 1f
        round(canvas, box, PanelGrid.RADIUS, ink.bg, fade)
        val pad = PanelGrid.TILE_PAD.toFloat()
        val label = FrameLabels.upper(widget.optionText("label") ?: FrameLabels.kindTitle(widget.kind))
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, fade)
        val labelMax = box.width - pad * 2f - PanelGrid.ICON - 8f
        canvas.drawText(tracked(label, labelMax, labelTrack), box.left + pad, box.top + pad + labelSize, text)
        drawIcon(
            canvas,
            Icons.forKind(widget.kind, widget.optionText("icon")),
            box.right - pad - PanelGrid.ICON,
            box.top + pad,
            PanelGrid.ICON.toFloat(),
            if (active) ink.fg else ink.sub,
            fade,
        )
        if (widget.placeholder) {
            drawChip(canvas, FrameLabels.TODO, box.right - pad, box.top + 52f, alignRight = true, alpha = fade)
        }
        val buttons = PanelHit.coverButtons(widget)
        val large = widget.w >= 2 && widget.h >= 2
        val baseline = when {
            buttons.isNotEmpty() -> box.bottom - pad - 48f - 14f
            large -> box.top + 150f
            else -> box.bottom - pad
        }
        val valueSize = if (large) PanelTheme.valueL else PanelTheme.value
        val percent = face?.position?.takeIf { motion == CoverMotion.Open && it in 1..99 }
        style(valueSize, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, fade)
        if (percent != null) {
            canvas.drawText(percent.toString(), box.left + pad, baseline, text)
            val width = text.measureText(percent.toString())
            style(if (large) 28f else PanelTheme.unit, semi, Paint.Align.LEFT, 0f, ink.sub, fade)
            canvas.drawText("%", box.left + pad + width + 2f, baseline, text)
        } else {
            canvas.drawText(coverWord(motion), box.left + pad, baseline, text)
        }
        if (buttons.isNotEmpty()) {
            val pills = PanelHit.presetBoxes(box, buttons.size)
            buttons.forEachIndexed { index, op ->
                val moving = (op == CoverOp.Open && motion == CoverMotion.Opening) ||
                    (op == CoverOp.Close && motion == CoverMotion.Closing)
                drawPill(canvas, pills[index], coverButtonLabel(op), moving, onAmber = active, alpha = fade)
            }
        }
    }

    private fun coverWord(motion: CoverMotion): String {
        return when (motion) {
            CoverMotion.Open -> FrameLabels.COVER_OPEN
            CoverMotion.Closed -> FrameLabels.COVER_CLOSED
            CoverMotion.Opening -> FrameLabels.COVER_OPENING
            CoverMotion.Closing -> FrameLabels.COVER_CLOSING
            CoverMotion.Unavailable -> FrameLabels.UNAVAILABLE
        }
    }

    private fun coverButtonLabel(op: CoverOp): String {
        return when (op) {
            CoverOp.Open -> FrameLabels.COVER_UP
            CoverOp.Stop -> FrameLabels.COVER_STOP
            CoverOp.Close -> FrameLabels.COVER_DOWN
        }
    }

    private fun drawBar(canvas: Canvas, left: Float, right: Float, bottom: Float, fraction: Float, ink: Ink, alpha: Float) {
        val top = bottom - 8f
        round(canvas, Box(left, top, right, bottom), 4f, ink.sub, alpha * 0.35f)
        val fillRight = left + (right - left) * fraction.coerceIn(0f, 1f)
        if (fillRight > left) {
            round(canvas, Box(left, top, fillRight, bottom), 4f, ink.fg, alpha)
        }
    }

    private fun drawPill(
        canvas: Canvas,
        box: Box,
        label: String,
        active: Boolean,
        onAmber: Boolean,
        alpha: Float = 1f,
        overlay: Boolean = false,
    ) {
        val bg = when {
            active && onAmber -> PanelTheme.ink
            active -> PanelTheme.accent
            onAmber -> PanelTheme.onAccent
            else -> PanelTheme.surface2
        }
        val fg = when {
            active && onAmber -> PanelTheme.accent
            active -> PanelTheme.ink
            onAmber -> PanelTheme.cream
            else -> PanelTheme.text
        }
        round(canvas, box, box.height / 2f, bg, alpha)
        val size = if (overlay) PanelTheme.buttonOverlay else PanelTheme.button
        style(size, bold, Paint.Align.CENTER, PanelTheme.trackButton, fg, alpha)
        canvas.drawText(fit(FrameLabels.upper(label), box.width - 12f), box.left + box.width / 2f, box.top + box.height / 2f + 6f, text)
    }

    private fun drawChip(canvas: Canvas, label: String, right: Float, top: Float, alignRight: Boolean, alpha: Float = 1f) {
        style(PanelTheme.railLabel, bold, Paint.Align.LEFT, PanelTheme.trackButton, PanelTheme.muted, alpha)
        val width = text.measureText(label) + 16f
        val left = if (alignRight) right - width else right
        stroke.ink(PanelTheme.muted, alpha)
        stroke.strokeWidth = 1.5f
        stroke.pathEffect = dash
        val box = Box(left, top, left + width, top + 22f)
        rect.set(box.left, box.top, box.right, box.bottom)
        canvas.drawRoundRect(rect, PanelGrid.RADIUS_SM, PanelGrid.RADIUS_SM, stroke)
        stroke.pathEffect = null
        canvas.drawText(label, left + 8f, top + 15f, text)
    }

    private fun presetLabel(percent: Int): String {
        return if (percent <= 0) FrameLabels.OFF else "$percent %"
    }

    private fun presetActive(face: ControlFace?, percent: Int): Boolean {
        if (face == null || face.unavailable) {
            return false
        }
        if (percent <= 0) {
            return !face.on
        }
        return face.on && TileBoard.percent(face.brightness) == percent
    }

    private fun round(canvas: Canvas, box: Box, radius: Float, color: Int, alpha: Float) {
        fill.ink(color, alpha)
        rect.set(box.left, box.top, box.right, box.bottom)
        canvas.drawRoundRect(rect, radius, radius, fill)
    }

    private fun style(size: Float, face: Typeface, align: Paint.Align, tracking: Float, color: Int, alpha: Float) {
        text.textSize = size
        text.typeface = face
        text.textAlign = align
        text.letterSpacing = tracking
        text.ink(color, alpha)
    }

    /** Prefer the token tracking, then a tighter one, then an ellipsis. */
    private fun tracked(value: String, maxWidth: Float, tracking: Float): String {
        text.letterSpacing = tracking
        if (text.measureText(value) <= maxWidth) {
            return value
        }
        text.letterSpacing = tracking * 0.45f
        if (text.measureText(value) <= maxWidth) {
            return value
        }
        text.letterSpacing = 0f
        return fit(value, maxWidth)
    }

    private fun fit(value: String, maxWidth: Float): String {
        if (maxWidth <= 0f || text.measureText(value) <= maxWidth) {
            return value
        }
        val ellipsis = "…"
        var end = value.length
        while (end > 0 && text.measureText(value, 0, end) + text.measureText(ellipsis) > maxWidth) {
            end--
        }
        return if (end == 0) ellipsis else value.substring(0, end) + ellipsis
    }

    private fun drawIcon(canvas: Canvas, icon: Icon?, x: Float, y: Float, size: Float, color: Int, alpha: Float) {
        if (icon == null) {
            return
        }
        val path = iconPaths.getOrPut(icon) {
            val built = Path()
            for (op in icon.ops) {
                when (op) {
                    is Op.Move -> built.moveTo(op.x, op.y)
                    is Op.Line -> built.lineTo(op.x, op.y)
                    is Op.Cubic -> built.cubicTo(op.c1x, op.c1y, op.c2x, op.c2y, op.x, op.y)
                    Op.Close -> built.close()
                }
            }
            built
        }
        stroke.style = Paint.Style.STROKE
        stroke.strokeCap = Paint.Cap.ROUND
        stroke.strokeJoin = Paint.Join.ROUND
        stroke.pathEffect = null
        stroke.strokeWidth = 2f
        stroke.ink(color, alpha)
        canvas.save()
        canvas.translate(x, y)
        canvas.scale(size / 24f, size / 24f)
        canvas.drawPath(path, stroke)
        canvas.restore()
    }

    private fun Paint.ink(color: Int, alpha: Float) {
        this.color = color
        this.alpha = (alpha.coerceIn(0f, 1f) * 255f).toInt()
    }
}
