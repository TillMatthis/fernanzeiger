# scene, scene_bar

**scene.** Spans: 1×1, 2×1. `entity_id` is one `scene.*`.

The tile in its tint (`options.tint`, else the off tile). Header `SZENE`, icon from `options.icon` (default `sun`). The name (`options.label`) in `semi` 20 px, foreground, at the bottom left; when it does not fit on one line it wraps its last words onto a second line 22 px above (`labels.wrap_two`).

A tap calls `scene.turn_on`. A scene has no state, so the tile lights up amber for 1.2 s after the tap; an error `ack` puts it out at once.

**scene_bar.** Spans: a full-width row (`cols`×1). `entity_id` is a list of scenes. The header (`options.label`, else `Szene`), icon `sun`. One pill per scene along the bottom, named by Home Assistant (`friendly_name`), else from the id (`scene.movie_night` → `Movie night`). A pill whose id starts with `TODO` is at 50 % and does nothing. A tapped pill turns active for 1.2 s.
