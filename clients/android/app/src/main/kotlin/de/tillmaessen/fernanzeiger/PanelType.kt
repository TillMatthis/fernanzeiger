package de.tillmaessen.fernanzeiger

import android.content.Context
import android.graphics.Typeface
import android.view.View

/**
 * Faces for the panel.
 *
 * minSdk is 23. Framework font resources (`res/font`) and
 * [Typeface.Builder] arrived in API 26, and a variable font's `fvar` axis
 * is not a safe load on Android 6. Each Libre Franklin weight is therefore
 * a static TrueType file from the Google Fonts upstream
 * (googlefonts/libre-franklin) opened with [Typeface.createFromAsset].
 * The files live in `design/fonts` and are packed under the same relative
 * paths by the `syncDesignAssets` Gradle task.
 */
internal class PanelType(context: Context) {
    val display: Typeface = asset(context, DISPLAY, Typeface.SERIF)
    val regular: Typeface = asset(context, REGULAR, Typeface.create("sans-serif", Typeface.NORMAL))
    val semi: Typeface = asset(context, SEMI, Typeface.create("sans-serif", Typeface.BOLD))
    val bold: Typeface = asset(context, BOLD, Typeface.create("sans-serif", Typeface.BOLD))
    val mono: Typeface = asset(context, MONO, Typeface.create(Typeface.MONOSPACE, Typeface.BOLD))

    constructor(view: View) : this(view.context)

    private fun asset(context: Context, path: String, fallback: Typeface): Typeface {
        return try {
            Typeface.createFromAsset(context.assets, path)
        } catch (_: RuntimeException) {
            fallback
        }
    }

    companion object {
        const val DISPLAY = "fonts/gravitas-one/GravitasOne-Regular.ttf"
        const val REGULAR = "fonts/libre-franklin/LibreFranklin-Regular.ttf"
        const val SEMI = "fonts/libre-franklin/LibreFranklin-SemiBold.ttf"
        const val BOLD = "fonts/libre-franklin/LibreFranklin-Bold.ttf"
        const val MONO = "fonts/source-code-pro/SourceCodePro-Bold.ttf"
    }
}
