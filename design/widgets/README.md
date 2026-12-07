# Widget specs

One file per widget kind: the spans it has, its anatomy in px relative to the tile box, what a tap and a long press do, and what is optimistic. Both clients implement these; the Android frame (`FramePainter.kt`, `FeedPainter.kt`, `PanelHit.kt`) was the source, and the ESP32 panel (`clients/esp32/components/fz_ui`) follows it. A change to a widget changes this file and both clients.

Screen positions (rail, overview, sheets) come from the profile. Inside a tile, offsets are px from the tile box, as below. They are what the Android frame draws today; several (`top + 30`, `top + 150`) are not yet whole units of the 8 px lattice that `../PRINCIPLES.md` asks for, and moving them is a change for both clients. Colours, type sizes, tracking and the shape constants are token names from `../tokens.json`; `pad` is `shape.tilePad` (16).

| Kind | File |
| --- | --- |
| `light`, `switch` | [light.md](light.md) |
| `room` | [room.md](room.md) |
| `scene`, `scene_bar` | [scene.md](scene.md) |
| `cover`, `cover_group` | [cover.md](cover.md) |
| `climate` and the heating sheet | [climate.md](climate.md) |
| `weather` | [weather.md](weather.md) |
| `calendar` | [calendar.md](calendar.md) |
| `sensor`, `binary_sensor` | [sensor.md](sensor.md) |
| `clock`, `title` | [clock.md](clock.md) |
| `assistant` (also `habitat`) | [assistant.md](assistant.md) |
| anything else | [placeholder.md](placeholder.md) |

## Shared pieces

**Tile.** A rounded rectangle, radius `shape.radius`, filled with the tile's ink background. An ink is a tint triple (`color.tint`): background, foreground, secondary. A pressed tile fades to 70 % opacity over 150 ms and back.

**Header.** The label at the top left in `bold`, `type.label` (`labelCompact` on a 1×1), tracking `label` (`labelCompact` on a 1×1), in capitals, secondary colour, baseline at `pad + size`. It may use the width less `2 × pad + 28 + 8`; when it does not fit, the tracking drops to 45 %, then to 0 with an ellipsis. The icon is 28 px square at the top right, `pad` from the top and the right edge; `options.icon` names one from `../icons/lucide/icons.json`, else the kind's default from that file.

**TODO chip.** On a widget whose entity id starts with `TODO` (or with `options.placeholder`): `TODO` in `bold` `railLabel`, tracking `button`, `muted`, in a 22 px high outline with radius `radiusSm`, dashed 8 on 6 off, 1.5 px, right-aligned at `right − pad`, top at `top + 52`.

**Pill.** 48 px high, radius half the height, along the bottom of a tile: inside `pad`, 8 px apart, equal widths. Text in `bold` `button` (`buttonOverlay` in a sheet), tracking `button`, capitals, centred, baseline at the middle + 6. Colours: active `accent` on `ink` text; inactive `surface2` with `text`. On an amber tile: active `ink` with `accent` text, inactive `onAccent` with `cream` text.

**Sheet.** The dimmer, heating and details sheets: a backdrop of `color.backdrop` over the whole screen, then a `surface` panel 784 px wide (less on a narrower grid) centred on the content area, 560 px high (440 for details, less on a lower screen). It slides 16 px up while it fades in over 180 ms (out in 150 ms). A 64 px close button at the top right, `overlayPad` (32) in, a `surface2` circle with a 32 px `x`. A tap outside the panel or on the close button closes it.

**Motion.** `cubic-bezier(0.2, 0, 0, 1)`; page fades 150 ms, sheet in 180 ms and out 150 ms, press 150 ms.
