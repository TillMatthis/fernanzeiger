package de.tillmaessen.fernanzeiger

import android.content.Context
import de.tillmaessen.fernanzeiger.template.FrameTemplate
import de.tillmaessen.fernanzeiger.template.TemplateJson

/** Last template the hub sent, so the panel can draw before the socket connects. */
object TemplateCache {
    private const val PREFS = "fernanzeiger.template"
    private const val KEY = "json"

    fun read(context: Context): FrameTemplate? {
        val raw = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(KEY, null) ?: return null
        return try {
            TemplateJson.parse(raw)
        } catch (_: RuntimeException) {
            null
        }
    }

    fun write(context: Context, template: FrameTemplate) {
        val json = TemplateJson.toJson(template).toString()
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(KEY, json).apply()
    }
}
