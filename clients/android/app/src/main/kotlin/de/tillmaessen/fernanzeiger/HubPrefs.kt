package de.tillmaessen.fernanzeiger

import android.content.Context

/** Manual hub URL. Empty means discover `_fernanzeiger._tcp` on the LAN. */
object HubPrefs {
    fun read(context: Context): String {
        return context
            .getSharedPreferences(HubAddress.PREF_NAME, Context.MODE_PRIVATE)
            .getString(HubAddress.PREF_HUB_URL, "")
            .orEmpty()
    }

    fun write(context: Context, url: String) {
        context
            .getSharedPreferences(HubAddress.PREF_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(HubAddress.PREF_HUB_URL, url.trim())
            .apply()
    }
}
