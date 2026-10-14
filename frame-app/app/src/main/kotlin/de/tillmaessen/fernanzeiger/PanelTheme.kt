package de.tillmaessen.fernanzeiger

/**
 * Lagos-style tokens for the 1280×800 panel.
 *
 * Dark ground, cream type, orange only on the active mark and the slider.
 * Titles use Gravitas One. Values use the system sans. Change tokens here;
 * the painter should not invent new colors.
 */
object PanelTheme {
    const val background = 0xFF161311.toInt()
    const val cream = 0xFFF4E8D4.toInt()
    const val creamMuted = 0xFFB7A894.toInt()
    const val accent = 0xFFE28A3C.toInt()
    const val card = 0xFF221E1A.toInt()
    const val cardOn = 0xFF2C241C.toInt()
    const val track = 0xFF3C342C.toInt()

    const val titleSp = 26f
    const val valueSp = 20f
    const val statusSp = 16f
    const val emptySp = 18f

    const val marginDp = 24f
    const val headerDp = 72f
    const val gapDp = 16f
    const val columns = 4
    const val cardRadiusDp = 16f
}
