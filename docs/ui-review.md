# UI review

What the panel draws and does, against what the design says. It compares `design/widgets/*.md`, `design/PRINCIPLES.md`, the motion spec (`docs/avatar-animation-spec.md`) and the four real templates in `protocol/templates/` with the code of both clients: the ESP32 (drawn and native renderers) and the Android frame. Where a picture helped, it is a page of a real template drawn by the ESP32 host renderer (`fz_shots <dir> --pages <template> <frame_id> <profile> <prefix>`) against the demo hub, so entities the demo does not know show `—`.

Each gap has a proposed fix and a size (S: under an hour, M: a day, L: more). Nothing here is decided: the list is for you to pick from. Gaps marked **decide** need your call before anyone builds.

**Not checked:** the Android frame on a screen (it has no screenshot tests; its drawing is a hand port of the same numbers), and anything on the board itself. Section 6 lists what is worth looking at there.

## 1. What I would do first

| # | What | Why | Size |
| --- | --- | --- | --- |
| 1 | A2 below: a cue from the hub holds for ever | You asked for proper assistant states; today an agent that stops leaves the tile "thinking" until the next cue | M, **decide** |
| 2 | C1: `diag`, `diag_list`, `ev` and `solar` | Need no hub or protocol work; 10 of the 13 placeholder tiles in the real templates | M each |
| 3 | W1 to W5: the visible layout defects | Seen in pictures of the real templates | S to M |
| 4 | C1: `status`, `todo`, `ventilation` | Each needs the hub to forward more from Home Assistant first | L each |
| 5 | C3: the board's own link to the hub | The firmware shows demo data; nothing else can be tried on the wall until it is connected | L |

## 2. What is drawn

| Kind | In templates | ESP32 | Android | Spec |
| --- | --- | --- | --- | --- |
| `light`, `switch` | 21 | yes | yes | `light.md` |
| `scene`, `scene_bar` | 10 | yes | yes | `scene.md` |
| `cover`, `cover_group` | 8 | yes | yes | `cover.md` |
| `climate` and the heating sheet | 2 | yes | yes | `climate.md` |
| `weather` | 4 | yes | yes | `weather.md` |
| `calendar` (today, week) | 7 | yes | yes | `calendar.md` |
| `clock`, `title` | 6 | yes | yes | `clock.md` |
| `assistant` | 3 | yes | yes | `assistant.md` |
| `sensor`, `binary_sensor` | 1 | yes | yes | `sensor.md` (new) |
| `diag`, `diag_list` | 7 | placeholder | placeholder | none |
| `ev` | 2 | placeholder | placeholder | none |
| `solar` | 1 | placeholder | placeholder | none |
| `status` | 1 | placeholder | placeholder | none |
| `todo` | 1 | placeholder | placeholder | none |
| `ventilation` | 1 | placeholder | placeholder | none |

The ESP32's two renderers agree (a host test compares them pixel by pixel on every page of the portrait template, and the demo sensor page); ESP32 and Android agree because the Android code was the source, and I found no number that differs in the widgets I read side by side (climate, weather, light, cover, scene).

## 3. Gaps by area

### Contract

**C1. Seven kinds are placeholders** (13 tiles in the real templates). What each needs:

| Kind | Data it needs | Hub work first? |
| --- | --- | --- |
| `diag` (6), `diag_list` (1) | The frame's own numbers: `ws_connected`, `lux`, `rssi`, `version`, `heap`, and `unresolved_entities` (the `TODO.` ids it still waits for). | No |
| `ev` (2) | A battery sensor, `range_entity`, `charging_entity`: three sensors per car. | No: the hub already forwards sensors, and the sensor board has them since `entity_units` |
| `solar` (1) | DC power plus `energy_today`, `battery`, `grid`: four sensors. | No |
| `status` (1) | `lock.haustuer`. | Yes: the hub drops every domain but nine, `lock` is not one; it also needs `lock.lock` and `lock.unlock`. |
| `todo` (1) | The list's items. Home Assistant's state of a `todo` is only the number of open items. | Yes: the items need a service call (`todo.get_items`) and a message to the frame. |
| `ventilation` (1) | `fan.recovair`, the `levels` (speed steps), a supply temperature and a filter sensor. | Yes: the hub sends a fan's `on`/`off` only, no `percentage` or `preset_mode`, and no fan services. |

Proposed: one spec file per kind first (as `sensor.md`), then both clients, in the order of the table. Size: M for each of the first three groups, L for the others.

**C2. Options in the real templates that no client reads:** `climate.show_target`, `calendar.people`, `weather.forecast_days`, `sensor.secondary`, `ev.*`, `solar.*`, `ventilation.*`, `diag.metric`. `show_target: true` and `forecast_days: 3` equal what is drawn anyway; `people` (name to colour) has no spec at all. Proposed: remove the three from the templates, or write the meaning into the widget spec; `secondary` waits for a decision on what the line under the value should be (**decide**). S.

**C3. The ESP32 firmware is not connected.** `main/main.cpp` plays a demo hub: no Wi-Fi, no WebSocket, no mDNS, no wall time, nothing stored (`Session::export_cache` exists and is not called). A long press on the rail cycles `night_mode` as a stand-in for settings. Proposed: the next big phase, not a UI task. L.

**C4. The Android frame draws one profile.** `PanelGrid` is 1280×800 and the hello lists no `layout_profile`, so the portrait and 7 inch templates and the profile system exist on the ESP32 only. Proposed: either say so in `docs/clients.md` (Android stays the 10 inch frame) or give it profiles. **decide**; L if profiles.

**C5. Night by light** (`night.lux_on`, `lux_off`, `delay_s`) is read by neither client. The ESP32 board has no light sensor; an Android tablet has one. Proposed: drop it from the ESP32 side and implement it on Android, or remove the fields. **decide**; S to M.

### Widgets (seen in pictures)

**W1. A long state word runs into the tile's padding.** `Schließt` on a 1×1 cover tile ends about 6 px inside the 16 px padding; both clients draw the word without fitting it. Proposed: if the value does not fit, step it down to `name` (24 px) in the spec and in both clients. S.

**W2. A `title` truncates.** `Licht & Räume` in a 2×1 title (40 px Gravitas) shows as `Licht & Rä…`. Proposed: the same step-down rule as W1, or a shorter text in the template. S.

**W3. Labels on 1×1 tiles truncate** (`WOHNEN DEC…`, `ROLLO WOHN…`). That is what the spec says (tracking down, then an ellipsis), and the meaning is lost. Proposed: allow a second line on a 1×1 in the spec, or shorter labels in the template. **decide**; S.

**W4. A scene bar with five scenes on a three-column grid** (portrait template) shows `GUTEN …` and `ALLES …`: the pills are about 94 px wide. Proposed: two rows of pills when a pill would be under 120 px, or three scenes on the portrait home page. M.

**W5. The week calendar on the portrait profile.** A day column is 74 px. Where three events overlap each gets about 24 px, the summaries read `…`, and one summary is drawn outside its box. Proposed: at most two lanes in a narrow column with a `+N` mark for the rest, or a day list on portrait. M.

**W6. An unavailable light or switch takes no long press**, so its details cannot be opened (both clients). The spec says an unavailable tile ignores taps and is silent on the long press. Proposed: open the details, where the state `—` is the useful answer. **decide**; S.

**W7. Minor.** Weather's 40 px branch at `0.62 × height` in both clients is unreachable: a one-row weather tile takes the row layout. Proposed: remove it. S.

### Behaviour

**B1. Press feedback, sheets and page fades** match the spec on both clients (70 % over 150 ms, sheets 180 ms in and 150 ms out). Measured on the board for the native renderer: page render 16 to 40 ms, press 5 ms. Not measured on Android.

**B2. Rail long press** opens the hub setup on Android and nothing useful on the board (see C3). Proposed with C3.

**B3. The assistant bench** exists on Android (`AssistantDebugActivity`) and not on the ESP32, where a long press on the assistant sends the same intent and nothing opens. Proposed: none until the board needs one.

### Assistant

**A1. The rest states** are built on both clients with shared cases (`design/rest/conformance/`). How they look is not verified: the night face (black, sleeping tile in slate, large dim clock), the doze, and the waking touch at half backlight. See section 6.

**A2. A cue from the hub holds for ever.** `AssistantController::apply_cue` sets the preset and nothing returns it: `denkt_laedt`, `zuhoeren`, `spricht`, `wartet_auf_antwort` and `verlegen_fehler` stay until another cue arrives, so an agent that stops mid-thought leaves the tile thinking. Proposed: each state preset gets a hold time in `assistant-motion.json` (for instance thinking 60 s, speaking 20 s, error 8 s) after which it plays `wach_neutral`, and a cue may carry its own `hold_s`. **decide** where (the motion file is shared by both clients and has conformance cases; a hub-side timer would work for every client at once). M.

**A3. Companion glyphs other than `z`** (`cloud`, `listen`, `speak`, `dots`, `warn`, `badge`) are authored and ignored by both runtimes, so thinking, listening and speaking differ from each other by the eyes only. Proposed: draw them, or delete them from the file. **decide**; M.

**A4. Open motion questions** from the spec's section 14 that need eyes, not code: whether `traurig` reads as angry and `wuetend` as sad (the cut signs may be swapped), the direction of the sleeping slits' tilt, the right eye's lag (`overlapMs`, ignored), the blink's overshoot, and the bezier clamp removing the overshoot of the clock's `hidden → small` move.

### Templates

**T1.** `wand-7zoll-hochkant.json` leaves the fifth row of its home page and the cell right of `Küche Spots` empty. Your call.

### Hub

**H1.** The hub sends entities of nine domains. Anything else a template names (`lock`, `media_player`, ...) never arrives; the tile shows `—` and no error says why. Proposed: log once per unresolved domain, and show it in `diag_list` when C1 lands. S.

## 4. Behaviour that matches

Rail, overview with hidden pages, the dimmer, heating and details sheets, the week filter and its reset, idle back to the home page, message badge, bubble and takeover, the rest states, the link dot, and the optimistic step with its rollback all follow their specs on both clients; the ESP32 has host tests for each, Android has unit tests for the logic and none for the drawing.

## 5. Proposed small pull requests

1. W1, W2, W7 (one rule for a value that does not fit).
2. A2 (after your decision).
3. `diag` and `diag_list`, with a spec.
4. `ev` and `solar`, with a spec each.
5. W4 and W5 (portrait fixes).
6. Hub: `lock`, `todo` items, `fan` attributes, then `status`, `todo`, `ventilation`.

## 6. What to look at on the board

- The night face: is the sleeping tile too bright against the black? Tell me if the clock should be dim amber on pure black.
- The waking touch: the half backlight, and whether the dashboard dropping back to sleep after the idle timeout feels right.
- The doze after five minutes without a touch.
- The sensor tiles on the demo data once flashed: value, unit gap, the amber open door.
- The assistant presets (A4) next to each other: `traurig`, `wuetend`, `doest`, `schlaeft`.
- The freeze: if it happens again, the `UI task stopped; the last stage was: ...` line decides what to fix.
