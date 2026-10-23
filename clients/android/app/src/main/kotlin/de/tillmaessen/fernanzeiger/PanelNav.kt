package de.tillmaessen.fernanzeiger

import de.tillmaessen.fernanzeiger.template.FrameTemplate

/**
 * Which page is showing, plus the slider overlay and the details sheet.
 * Idle returns to [FrameTemplate.idle] and closes both. Touch time is supplied
 * by the caller so tests do not need a clock.
 */
class PanelNav {
    var template: FrameTemplate? = null
        private set
    var pageId: String = "home"
        private set
    var overview: Boolean = false
        private set
    var overlayKey: String? = null
        private set
    var detailsKey: String? = null
        private set
    private var lastTouchMs: Long = 0L

    fun applyTemplate(next: FrameTemplate) {
        template = next
        if (!overview && next.page(pageId) == null) {
            pageId = next.idle.homePage
        }
        if (overlayKey != null && next.widget(overlayKey!!) == null) {
            overlayKey = null
        }
        if (detailsKey != null && next.widget(detailsKey!!) == null) {
            detailsKey = null
        }
    }

    fun timeoutMs(): Long {
        val seconds = template?.idle?.timeoutS ?: return 0L
        return seconds * 1000L
    }

    fun touch(now: Long) {
        lastTouchMs = now
    }

    fun idleDue(now: Long): Boolean {
        val timeout = timeoutMs()
        if (timeout <= 0L) {
            return false
        }
        return now - lastTouchMs >= timeout
    }

    /** Home, overlay closed, details closed. Returns whether anything changed. */
    fun goIdle(): Boolean {
        val home = template?.idle?.homePage ?: pageId
        val changed = overview || overlayKey != null || detailsKey != null || pageId != home
        overview = false
        overlayKey = null
        detailsKey = null
        pageId = home
        return changed
    }

    fun openPage(id: String) {
        val template = template ?: return
        if (template.page(id) == null) {
            return
        }
        pageId = id
        overview = false
        overlayKey = null
        detailsKey = null
    }

    fun openOverview() {
        if (template == null) {
            return
        }
        overview = true
        overlayKey = null
        detailsKey = null
    }

    fun openHeat(entityId: String) {
        if (template == null || entityId.isEmpty()) {
            return
        }
        overlayKey = "heat/$entityId"
        detailsKey = null
    }

    fun openOverlay(key: String) {
        if (template?.widget(key) == null) {
            return
        }
        overlayKey = key
        detailsKey = null
    }

    fun closeOverlay() {
        overlayKey = null
    }

    fun openDetails(key: String) {
        if (template?.widget(key) == null) {
            return
        }
        detailsKey = key
        overlayKey = null
    }

    fun closeDetails() {
        detailsKey = null
    }
}
