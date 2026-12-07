package de.tillmaessen.fernanzeiger

/**
 * Lucide icons (ISC), 24×24, stroke 2, round caps.
 * Paths are the upstream `d` attributes; circles and rounded rects are converted
 * to the same cubic commands. See `design/icons/lucide/LICENSE`.
 */
object Icons {
    private fun icon(vararg parts: List<Op>): Icon = Icon(parts.flatMap { it })

    private fun path(d: String): List<Op> = IconPath.parse(d)

    val house = icon(
        path("M15 21v-8a1 1 0 0 0-1-1h-4a1 1 0 0 0-1 1v8"),
        path("M3 10a2 2 0 0 1 .709-1.528l7-6a2 2 0 0 1 2.582 0l7 6A2 2 0 0 1 21 10v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"),
    )
    val lightbulb = icon(
        path("M15 14c.2-1 .7-1.7 1.5-2.5 1-.9 1.5-2.2 1.5-3.5A6 6 0 0 0 6 8c0 1 .2 2.2 1.5 3.5.7.7 1.3 1.5 1.5 2.5"),
        path("M9 18h6"),
        path("M10 22h4"),
    )
    val calendar = icon(
        path("M8 2v3"),
        path("M16 2v3"),
        IconPath.roundRect(3f, 3f, 18f, 18f, 2f),
        path("M3 9h18"),
    )
    val layoutGrid = icon(
        IconPath.roundRect(3f, 3f, 7f, 7f, 1f),
        IconPath.roundRect(14f, 3f, 7f, 7f, 1f),
        IconPath.roundRect(14f, 14f, 7f, 7f, 1f),
        IconPath.roundRect(3f, 14f, 7f, 7f, 1f),
    )
    val users = icon(
        path("M16 21v-2a4 4 0 0 0-4-4H6a4 4 0 0 0-4 4v2"),
        path("M16 3.128a4 4 0 0 1 0 7.744"),
        path("M22 21v-2a4 4 0 0 0-3-3.87"),
        IconPath.circle(9f, 7f, 4f),
    )
    val sofa = icon(
        path("M20 9V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v3"),
        path("M2 16a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2v-5a2 2 0 0 0-4 0v1.5a.5.5 0 0 1-.5.5h-11a.5.5 0 0 1-.5-.5V11a2 2 0 0 0-4 0z"),
        path("M4 18v2"),
        path("M20 18v2"),
        path("M12 4v9"),
    )
    val utensils = icon(
        path("M3 2v7c0 1.1.9 2 2 2h4a2 2 0 0 0 2-2V2"),
        path("M7 2v20"),
        path("M21 15V2a5 5 0 0 0-5 5v6c0 1.1.9 2 2 2h3Zm0 0v7"),
    )
    val bed = icon(
        path("M2 4v16"),
        path("M2 8h18a2 2 0 0 1 2 2v10"),
        path("M2 17h20"),
        path("M6 8v9"),
    )
    val sun = icon(
        IconPath.circle(12f, 12f, 4f),
        path("M12 2v2"),
        path("M12 20v2"),
        path("m4.93 4.93 1.41 1.41"),
        path("m17.66 17.66 1.41 1.41"),
        path("M2 12h2"),
        path("M20 12h2"),
        path("m6.34 17.66-1.41 1.41"),
        path("m19.07 4.93-1.41 1.41"),
    )
    val moon = icon(
        path("M12 3a6 6 0 0 0 9 9 9 9 0 1 1-9-9Z"),
    )
    val play = icon(
        path("M5 5a2 2 0 0 1 3.008-1.728l11.997 6.998a2 2 0 0 1 .003 3.458l-12 7A2 2 0 0 1 5 19z"),
    )
    val zap = icon(
        path("M15.914 4a1.5 1.5 0 00-2.474-1.561l-9 9A1.5 1.5 0 005.5 14h4.002a.5.5 0 01.471.666L8.086 20a1.5 1.5 0 002.475 1.56l9-9A1.5 1.5 0 0018.5 10h-3.997a.5.5 0 01-.472-.667z"),
    )
    val cloud = icon(
        path("M17.5 19H9a7 7 0 1 1 6.71-9h1.79a4.5 4.5 0 1 1 0 9Z"),
    )
    val droplet = icon(
        path("M12 22a7 7 0 0 0 7-7c0-2-1-3.9-3-5.5s-3.5-4-4-6.5c-.5 2.5-2 4.9-4 6.5C6.5 11.1 5 13 5 15a7 7 0 0 0 7 7z"),
    )
    val triangleAlert = icon(
        path("m21.73 18-8-14a2 2 0 0 0-3.48 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3"),
        path("M12 9v4"),
        path("M12 17h.01"),
    )
    val blinds = icon(
        path("M3 3h18"),
        path("M20 7H8"),
        path("M20 11H8"),
        path("M10 19h10"),
        path("M8 15h12"),
        path("M4 3v14"),
        IconPath.circle(4f, 19f, 2f),
    )
    val x = icon(
        path("M18 6 6 18"),
        path("m6 6 12 12"),
    )
    val eyeOff = icon(
        path("M10.733 5.076a10.744 10.744 0 0 1 11.205 6.575 1 1 0 0 1 0 .696 10.747 10.747 0 0 1-1.444 2.49"),
        path("M14.084 14.158a3 3 0 0 1-4.242-4.242"),
        path("M17.479 17.499a10.75 10.75 0 0 1-15.417-5.151 1 1 0 0 1 0-.696 10.75 10.75 0 0 1 4.446-5.143"),
        path("m2 2 20 20"),
    )

    val thermometer = icon(
        path("M14 4v10.54a4 4 0 1 1-4 0V4a2 2 0 0 1 4 0Z"),
    )
    val gauge = icon(
        path("m12 14 4-4"),
        path("M3.34 19a10 10 0 1 1 17.32 0"),
    )
    val doorOpen = icon(
        path("M13 4h3a2 2 0 0 1 2 2v14"),
        path("M2 20h3"),
        path("M13 20h9"),
        path("M10 12v.01"),
        path("M13 4.562v16.157a1 1 0 0 1-1.242.97L5 20V5.562a2 2 0 0 1 1.515-1.94l4-1A2 2 0 0 1 13 4.561Z"),
    )
    val activity = icon(
        path("M22 12h-2.48a2 2 0 0 0-1.93 1.46l-2.35 8.36a.25.25 0 0 1-.48 0L9.24 2.18a.25.25 0 0 0-.48 0l-2.35 8.36A2 2 0 0 1 4.49 12H2"),
    )

    val byName: Map<String, Icon> = mapOf(
        "house" to house,
        "lightbulb" to lightbulb,
        "calendar" to calendar,
        "layout-grid" to layoutGrid,
        "users" to users,
        "sofa" to sofa,
        "utensils" to utensils,
        "bed" to bed,
        "sun" to sun,
        "moon" to moon,
        "play" to play,
        "zap" to zap,
        "cloud" to cloud,
        "droplet" to droplet,
        "triangle-alert" to triangleAlert,
        "blinds" to blinds,
        "x" to x,
        "eye-off" to eyeOff,
        "thermometer" to thermometer,
        "gauge" to gauge,
        "door-open" to doorOpen,
        "activity" to activity,
    )

    fun get(name: String?): Icon? = name?.let { byName[it] }

    fun forKind(kind: String, icon: String?): Icon? {
        get(icon)?.let { return it }
        return when (kind) {
            "light", "switch", "room" -> lightbulb
            "cover", "cover_group" -> blinds
            "weather" -> cloud
            "calendar" -> calendar
            "scene", "scene_bar" -> sun
            "sensor", "binary_sensor" -> gauge
            else -> null
        }
    }
}
