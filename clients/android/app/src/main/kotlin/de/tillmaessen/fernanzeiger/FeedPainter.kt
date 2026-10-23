package de.tillmaessen.fernanzeiger

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.view.View
import de.tillmaessen.fernanzeiger.proto.CalendarEvent
import de.tillmaessen.fernanzeiger.proto.ForecastReport
import de.tillmaessen.fernanzeiger.template.PageSpec
import de.tillmaessen.fernanzeiger.template.WidgetSpec
import java.util.Calendar
import java.util.Locale

/** Weather, calendar, and the heating sheet. The page painter calls into this. */
internal class FeedPainter(view: View) {
    private val fonts = PanelType(view)
    private val display = fonts.display
    private val regular = fonts.regular
    private val semi = fonts.semi
    private val bold = fonts.bold
    private val mono = fonts.mono
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG)
    private val rect = RectF()
    private val iconPaths = HashMap<Icon, android.graphics.Path>()

    fun weather(canvas: Canvas, widget: WidgetSpec, box: Box, feed: PanelFeed, nowMs: Long, alpha: Float) {
        val ink = PanelTheme.tint(widget.optionText("tint") ?: "indigo")
        round(canvas, box, ink.bg, alpha)
        val pad = 16f
        val report = feed.weather.find { it.entityId == widget.entity.single() }
        if (!WeatherText.showsHourlyStrip(widget.h)) {
            drawWeatherRow(canvas, box, report, ink, alpha, nowMs)
            return
        }
        val label = widget.optionText("label") ?: "Wetter"
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, ink.sub, alpha)
        canvas.drawText(label.uppercase(Locale.GERMANY), box.left + pad, box.top + 30f, text)
        val icon = Icons.get(WeatherText.icon(report?.condition.orEmpty()))
        icon(canvas, icon, box.right - pad - 32f, box.top + pad, 32f, ink.fg, alpha)
        val temp = report?.temperature?.let { "${ClimateText.degrees(it)}°" } ?: "—"
        val large = widget.h >= 2
        style(if (large) 56f else 40f, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, alpha)
        canvas.drawText(temp, box.left + pad, box.top + if (large) 110f else box.height * 0.62f, text)
        val climateId = widget.optionText("climate")
        val band = if (climateId != null && widget.h >= 2) PanelHit.climateBand(box) else null
        val lineBottom = band?.top ?: box.bottom
        if (large) {
            val hour = Calendar.getInstance().apply { timeInMillis = nowMs }.get(Calendar.HOUR_OF_DAY)
            val line = WeatherText.line(report?.condition.orEmpty(), report?.hourly.orEmpty(), hour)
            style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, ink.sub, alpha)
            canvas.drawText(fit(line, box.width - pad * 2), box.left + pad, box.top + 140f, text)
        }
        val days = report?.daily.orEmpty().take(if (widget.w >= 2) 3 else 0)
        if (days.isNotEmpty()) {
            val rowTop = (lineBottom - 56f).coerceAtLeast(box.top + 150f)
            val col = (box.width - pad * 2) / days.size
            days.forEachIndexed { index, day ->
                val x = box.left + pad + index * col
                val date = WeatherText.dateOf(day.at).orEmpty()
                style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackButton, ink.sub, alpha)
                canvas.drawText(WeatherText.weekday(date).uppercase(Locale.GERMANY), x, rowTop + 16f, text)
                val value = day.temperature?.let { "${ClimateText.degrees(it)}°" } ?: "—"
                style(PanelTheme.unit, semi, Paint.Align.LEFT, 0f, ink.fg, alpha)
                canvas.drawText(value, x, rowTop + 42f, text)
            }
        }
        if (band != null && climateId != null) {
            climateLine(canvas, band, feed.climates[climateId], alpha)
        }
    }

    fun calendar(
        canvas: Canvas,
        page: PageSpec,
        widget: WidgetSpec,
        box: Box,
        feed: PanelFeed,
        nowMs: Long,
        alpha: Float,
    ) {
        val week = widget.optionText("mode") == "week" || (widget.w >= 6 && widget.h >= 4)
        if (week) {
            drawWeek(canvas, page, widget, box, feed, nowMs, alpha)
        } else {
            drawToday(canvas, widget, box, feed, nowMs, alpha)
        }
    }

    fun climateTile(canvas: Canvas, widget: WidgetSpec, box: Box, climates: Map<String, ClimateFace>, alpha: Float) {
        val face = widget.entity.single()?.let { climates[it] }
        val fade = alpha * if (face?.unavailable == true) 0.5f else 1f
        val heating = ClimateText.heating(face?.action)
        round(canvas, box, PanelTheme.surface, fade)
        val pad = 16f
        val label = (widget.optionText("label") ?: "Heizung").uppercase(Locale.GERMANY)
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, PanelTheme.muted, fade)
        canvas.drawText(fit(label, box.width * 0.46f), box.left + pad, box.top + 30f, text)
        val mode = face?.let { ClimateText.modePill(it.mode) } ?: "—"
        style(12f, bold, Paint.Align.CENTER, PanelTheme.trackLabelCompact, PanelTheme.cream, fade)
        val pillWidth = (text.measureText(mode) + 20f).coerceIn(64f, box.width * 0.48f)
        val pill = Box(box.right - pad - pillWidth, box.top + pad, box.right - pad, box.top + pad + 28f)
        round(canvas, pill, if (heating) PanelTheme.accent else PanelTheme.khaki, fade, radius = 14f)
        style(12f, bold, Paint.Align.CENTER, PanelTheme.trackLabelCompact, if (heating) PanelTheme.ink else PanelTheme.cream, fade)
        canvas.drawText(mode, pill.left + pill.width / 2f, pill.top + 19f, text)
        val current = face?.current?.let { "${ClimateText.degrees(it)}°" } ?: "—"
        val valueSize = if (widget.h >= 2) PanelTheme.valueL else PanelTheme.value
        val valueColor = if (heating) PanelTheme.accent else PanelTheme.text
        style(valueSize, mono, Paint.Align.LEFT, PanelTheme.trackValue, valueColor, fade)
        val valueBaseline = if (widget.h >= 2) box.top + 160f else box.bottom - pad - 28f
        canvas.drawText(current, box.left + pad, valueBaseline, text)
        style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, PanelTheme.muted, fade)
        val sollBaseline = if (widget.h >= 2) valueBaseline + 32f else box.bottom - pad
        canvas.drawText(fit(ClimateText.soll(face?.target), box.width - pad * 2), box.left + pad, sollBaseline, text)
    }

    fun heat(canvas: Canvas, entityId: String, face: ClimateFace?, reveal: Float) {
        if (reveal <= 0.01f) {
            return
        }
        fill.color = PanelTheme.bg
        fill.alpha = (0.82f * reveal * 255f).toInt()
        canvas.drawRect(0f, 0f, 1280f, 800f, fill)
        canvas.save()
        canvas.translate(0f, 16f * (1f - reveal))
        val panel = PanelHit.overlayPanel
        round(canvas, panel, PanelTheme.surface, 1f)
        val close = PanelHit.closeBox(panel)
        fill.color = PanelTheme.surface2
        canvas.drawCircle(close.left + 32f, close.top + 32f, 32f, fill)
        icon(canvas, Icons.x, close.left + 16f, close.top + 16f, 32f, PanelTheme.text, 1f)
        style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
        canvas.drawText("HEIZUNG", panel.left + 32f, panel.top + 48f, text)
        style(40f, display, Paint.Align.LEFT, 0f, PanelTheme.text, 1f)
        canvas.drawText(fit(face?.name ?: "Zuhause", 420f), panel.left + 32f, panel.top + 96f, text)
        val target = face?.target ?: 200
        val slider = PanelHit.heatSlider()
        val fraction = ClimateText.fraction(target)
        round(canvas, slider, PanelTheme.surface2, 1f)
        val fillTop = slider.bottom - slider.height * fraction
        fill.color = PanelTheme.accent
        canvas.save()
        canvas.clipRect(slider.left, fillTop, slider.right, slider.bottom)
        round(canvas, slider, PanelTheme.accent, 1f)
        canvas.restore()
        val column = slider.right + 40f
        style(PanelTheme.label, bold, Paint.Align.LEFT, PanelTheme.trackLabel, PanelTheme.muted, 1f)
        canvas.drawText("SOLL", column, slider.top + 18f, text)
        style(96f, mono, Paint.Align.LEFT, PanelTheme.trackValue, PanelTheme.text, 1f)
        canvas.drawText("${ClimateText.degrees(target)}°", column, slider.top + 120f, text)
        val current = face?.current?.let { "Ist ${ClimateText.degrees(it)}°" } ?: "Ist —"
        style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, PanelTheme.muted, 1f)
        canvas.drawText(current, column, slider.top + 150f, text)
        ClimateText.presets.forEachIndexed { index, (name, value) ->
            val active = ClimateText.snap(target) == value
            pill(canvas, PanelHit.heatPresets()[index], ClimateText.presetLabel(name, value), active, overlay = true)
        }
        ClimateText.modes.forEachIndexed { index, (name, mode) ->
            pill(canvas, PanelHit.heatModes()[index], name, face?.mode == mode, overlay = true)
        }
        canvas.restore()
    }

    private fun drawWeatherRow(
        canvas: Canvas,
        box: Box,
        report: ForecastReport?,
        ink: Ink,
        alpha: Float,
        nowMs: Long,
    ) {
        val pad = 16f
        val glyph = Icons.get(WeatherText.icon(report?.condition.orEmpty()))
        icon(canvas, glyph, box.right - pad - 32f, box.top + pad, 32f, ink.fg, alpha)
        val temp = report?.temperature?.let { "${ClimateText.degrees(it)}°" } ?: "—"
        style(48f, semi, Paint.Align.LEFT, PanelTheme.trackValue, ink.fg, alpha)
        canvas.drawText(temp, box.left + pad, box.top + 96f, text)
        style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, ink.sub, alpha)
        val range = WeatherText.hiLo(report?.daily.orEmpty(), report?.hourly.orEmpty(), WeatherText.today(nowMs))
        canvas.drawText(fit(range, box.width - pad * 2 - 40f), box.left + pad, box.bottom - pad, text)
    }

    private fun climateLine(canvas: Canvas, band: Box, face: ClimateFace?, alpha: Float) {
        style(PanelTheme.body, regular, Paint.Align.LEFT, 0f, PanelTheme.indoorLabel, alpha)
        canvas.drawText(ClimateText.INDOOR, band.left + 16f, band.top + 38f, text)
        style(22f, mono, Paint.Align.LEFT, 0f, ClimateText.indoorValueColor(face?.action), alpha)
        val value = ClimateText.indoorValue(face?.current, face?.mode)
        canvas.drawText(value, band.left + 92f, band.top + 40f, text)
    }

    private fun drawToday(
        canvas: Canvas,
        widget: WidgetSpec,
        box: Box,
        feed: PanelFeed,
        nowMs: Long,
        alpha: Float,
    ) {
        round(canvas, box, PanelTheme.surface, alpha)
        val label = widget.optionText("label") ?: "Heute"
        val labelSize = PanelTheme.labelSize(widget.w, widget.h)
        val labelTrack = PanelTheme.labelTracking(widget.w, widget.h)
        style(labelSize, bold, Paint.Align.LEFT, labelTrack, PanelTheme.muted, alpha)
        canvas.drawText(label.uppercase(Locale.GERMANY), box.left + 16f, box.top + 30f, text)
        icon(canvas, Icons.calendar, box.right - 44f, box.top + 16f, 28f, PanelTheme.muted, alpha)
        val allowed = CalendarPlan.widgetIds(widget.options)
        val day = CalendarPlan.week(nowMs).firstOrNull { it.today } ?: return
        val events = CalendarPlan.todayEvents(feed.events, day).filter { event ->
            val id = CalendarPlan.idFor(event.entityId, feed.calendars)
            CalendarPlan.matches(CalendarPlan.ALL, id, allowed)
        }
        if (widget.h == 1 && widget.w == 1) {
            style(28f, semi, Paint.Align.LEFT, 0f, PanelTheme.text, alpha)
            val word = if (events.size == 1) "Termin" else "Termine"
            canvas.drawText("${events.size} $word", box.left + 16f, box.bottom - 36f, text)
            return
        }
        if (widget.h == 1) {
            val next = CalendarPlan.upcoming(events, nowMs)
            if (next == null) {
                style(PanelTheme.name, semi, Paint.Align.LEFT, 0f, PanelTheme.text, alpha)
                canvas.drawText("Keine Termine", box.left + 16f, box.bottom - 28f, text)
                return
            }
            bar(canvas, box.left + 12f, box.top + 52f, box.bottom - 16f, colorOf(next, feed), alpha)
            style(22f, semi, Paint.Align.LEFT, 0f, PanelTheme.text, alpha)
            canvas.drawText(fit(next.summary, box.width - 48f), box.left + 28f, box.top + 78f, text)
            style(16f, mono, Paint.Align.LEFT, 0f, PanelTheme.muted, alpha)
            canvas.drawText(whenText(next, feed), box.left + 28f, box.bottom - 20f, text)
            return
        }
        var y = box.top + 56f
        val rows = events.take(4)
        if (rows.isEmpty()) {
            style(20f, regular, Paint.Align.LEFT, 0f, PanelTheme.muted, alpha)
            canvas.drawText("Keine Termine", box.left + 16f, y + 28f, text)
            return
        }
        val rowH = ((box.bottom - 16f - y) / rows.size).coerceAtMost(72f)
        for (event in rows) {
            bar(canvas, box.left + 16f, y + 8f, y + rowH - 8f, colorOf(event, feed), alpha)
            style(18f, semi, Paint.Align.LEFT, 0f, PanelTheme.text, alpha)
            canvas.drawText(fit(event.summary, box.width - 48f), box.left + 30f, y + 26f, text)
            style(14f, mono, Paint.Align.LEFT, 0f, PanelTheme.muted, alpha)
            canvas.drawText(whenText(event, feed), box.left + 30f, y + 48f, text)
            y += rowH
        }
    }

    private fun drawWeek(
        canvas: Canvas,
        page: PageSpec,
        widget: WidgetSpec,
        box: Box,
        feed: PanelFeed,
        nowMs: Long,
        alpha: Float,
    ) {
        round(canvas, box, PanelTheme.surface, alpha)
        val chips = listOf(CalChip(CalendarPlan.ALL, "Alle", "", page.title)) + CalendarPlan.chips(page, feed.calendars)
        val selected = feed.weekFilters[page.id] ?: CalendarPlan.defaultFilter(page)
        style(32f, display, Paint.Align.LEFT, 0f, PanelTheme.text, alpha)
        canvas.drawText(fit(CalendarPlan.title(page, selected, chips.drop(1)), box.width * 0.4f), box.left + 20f, box.top + 48f, text)
        val pills = PanelHit.weekPills(box, chips.size)
        chips.forEachIndexed { index, chip ->
            val active = chip.id == selected || (chip.id == CalendarPlan.ALL && selected == CalendarPlan.ALL)
            pill(canvas, pills[index], chip.label, active, dot = chip.color.takeIf { it.isNotEmpty() })
        }
        val days = CalendarPlan.week(nowMs)
        val headers = PanelHit.weekDayBoxes(box)
        days.forEachIndexed { index, day ->
            val header = headers[index]
            if (day.today) {
                round(canvas, header, PanelTheme.accent, alpha, radius = 8f)
            }
            style(PanelTheme.labelCompact, bold, Paint.Align.CENTER, PanelTheme.trackLabelCompact, if (day.today) PanelTheme.ink else PanelTheme.muted, alpha)
            canvas.drawText(day.label.uppercase(Locale.GERMANY), header.left + header.width / 2f, header.top + 22f, text)
        }
        val grid = PanelHit.weekGrid(box)
        val hours = widget.optionInts("hours") ?: listOf(7, 21)
        val startHour = hours.getOrElse(0) { 7 }
        val endHour = hours.getOrElse(1) { 21 }.coerceAtLeast(startHour + 1)
        val px = grid.height / (endHour - startHour)
        stroke.color = PanelTheme.surface2
        stroke.strokeWidth = 1f
        var hour = startHour
        while (hour <= endHour) {
            val y = grid.top + (hour - startHour) * px
            canvas.drawLine(grid.left, y, grid.right, y, stroke)
            if (hour < endHour) {
                style(13f, mono, Paint.Align.LEFT, 0f, PanelTheme.muted, alpha)
                canvas.drawText("%02d".format(hour), box.left + 12f, y + 14f, text)
            }
            hour += 2
        }
        val allowed = CalendarPlan.widgetIds(widget.options)
        days.forEachIndexed { index, day ->
            val column = headers[index]
            val events = feed.events.filter { event ->
                val id = CalendarPlan.idFor(event.entityId, feed.calendars)
                CalendarPlan.onDay(event, day) && CalendarPlan.matches(selected, id, allowed) && !event.allDay
            }
            for (placed in CalendarPlan.place(events)) {
                val eventStart = ((placed.event.startMs - day.startMs) / 3_600_000f).coerceIn(startHour.toFloat(), endHour.toFloat())
                val eventEnd = ((placed.event.endMs - day.startMs) / 3_600_000f).coerceIn(eventStart, endHour.toFloat())
                val top = grid.top + (eventStart - startHour) * px
                val bottom = (grid.top + (eventEnd - startHour) * px).coerceAtLeast(top + 28f)
                val width = column.width / placed.columns
                val left = column.left + placed.column * width
                val eventBox = Box(left + 2f, top + 2f, left + width - 4f, bottom.coerceAtMost(grid.bottom) - 2f)
                val id = CalendarPlan.idFor(placed.event.entityId, feed.calendars)
                val colorName = feed.calendars.find { it.id == id }?.color ?: "khaki"
                round(canvas, eventBox, PanelTheme.calendarColor(colorName), alpha, radius = 8f)
                val fg = if (PanelTheme.calendarInk(colorName)) PanelTheme.ink else PanelTheme.text
                style(PanelTheme.label, semi, Paint.Align.LEFT, 0f, fg, alpha)
                canvas.drawText(fit(placed.event.summary, eventBox.width - 12f), eventBox.left + 6f, eventBox.top + 18f, text)
            }
        }
    }

    private fun whenText(event: CalendarEvent, feed: PanelFeed): String {
        val id = CalendarPlan.idFor(event.entityId, feed.calendars)
        val who = feed.calendars.find { it.id == id }?.label
        val time = if (event.allDay) "Ganztägig" else clock(event.startMs)
        return if (who != null) "$time · $who" else time
    }

    private fun clock(ms: Long): String {
        val calendar = Calendar.getInstance()
        calendar.timeInMillis = ms
        return "%02d:%02d".format(calendar.get(Calendar.HOUR_OF_DAY), calendar.get(Calendar.MINUTE))
    }

    private fun colorOf(event: CalendarEvent, feed: PanelFeed): Int {
        val id = CalendarPlan.idFor(event.entityId, feed.calendars)
        val name = feed.calendars.find { it.id == id }?.color ?: "khaki"
        return PanelTheme.calendarColor(name)
    }

    private fun pill(canvas: Canvas, box: Box, label: String, active: Boolean, dot: String? = null, overlay: Boolean = false) {
        round(canvas, box, if (active) PanelTheme.accent else PanelTheme.surface2, 1f, box.height / 2f)
        val fg = if (active) PanelTheme.ink else PanelTheme.text
        var x = box.left + box.width / 2f
        if (dot != null) {
            val cx = box.left + 22f
            val cy = box.top + box.height / 2f
            fill.color = PanelTheme.calendarColor(dot)
            fill.alpha = 255
            canvas.drawCircle(cx, cy, 6f, fill)
            if (PanelTheme.calendarDotNeedsRing(active, dot)) {
                stroke.style = Paint.Style.STROKE
                stroke.strokeWidth = PanelTheme.DOT_RING
                stroke.color = PanelTheme.ink
                stroke.alpha = 255
                canvas.drawCircle(cx, cy, 6f, stroke)
            }
            x += 8f
        }
        val size = if (overlay) PanelTheme.buttonOverlay else PanelTheme.button
        style(size, bold, Paint.Align.CENTER, PanelTheme.trackButton, fg, 1f)
        canvas.drawText(
            fit(FrameLabels.upper(label), box.width - if (dot != null) 36f else 16f),
            x,
            box.top + box.height / 2f + 6f,
            text,
        )
    }

    private fun bar(canvas: Canvas, x: Float, top: Float, bottom: Float, color: Int, alpha: Float) {
        round(canvas, Box(x, top, x + 6f, bottom), color, alpha, radius = 3f)
    }

    private fun round(canvas: Canvas, box: Box, color: Int, alpha: Float, radius: Float = 16f) {
        fill.color = color
        fill.alpha = (alpha.coerceIn(0f, 1f) * 255f).toInt()
        rect.set(box.left, box.top, box.right, box.bottom)
        canvas.drawRoundRect(rect, radius, radius, fill)
    }

    private fun style(size: Float, face: Typeface, align: Paint.Align, tracking: Float, color: Int, alpha: Float) {
        text.textSize = size
        text.typeface = face
        text.textAlign = align
        text.letterSpacing = tracking
        text.color = color
        text.alpha = (alpha.coerceIn(0f, 1f) * 255f).toInt()
    }

    private fun fit(value: String, maxWidth: Float): String {
        if (text.measureText(value) <= maxWidth) {
            return value
        }
        var end = value.length
        while (end > 1 && text.measureText(value.substring(0, end) + "…") > maxWidth) {
            end--
        }
        return value.substring(0, end) + "…"
    }

    private fun icon(canvas: Canvas, glyph: Icon?, x: Float, y: Float, size: Float, color: Int, alpha: Float) {
        if (glyph == null) {
            return
        }
        val path = iconPaths.getOrPut(glyph) {
            val built = android.graphics.Path()
            for (op in glyph.ops) {
                when (op) {
                    is Op.Move -> built.moveTo(op.x, op.y)
                    is Op.Line -> built.lineTo(op.x, op.y)
                    is Op.Cubic -> built.cubicTo(op.c1x, op.c1y, op.c2x, op.c2y, op.x, op.y)
                    Op.Close -> built.close()
                }
            }
            built
        }
        stroke.strokeWidth = 2f
        stroke.color = color
        stroke.alpha = (alpha.coerceIn(0f, 1f) * 255f).toInt()
        canvas.save()
        canvas.translate(x, y)
        canvas.scale(size / 24f, size / 24f)
        canvas.drawPath(path, stroke)
        canvas.restore()
    }
}

private fun de.tillmaessen.fernanzeiger.template.EntityRef.single(): String? {
    return (this as? de.tillmaessen.fernanzeiger.template.EntityRef.One)?.id
}
