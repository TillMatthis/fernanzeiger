# Protocol v1

Fernanzeiger messages are UTF-8 JSON objects, one per WebSocket text frame.
This document is the behavior. [`schema/v1.schema.json`](schema/v1.schema.json) is the structure.
[`fixtures/`](fixtures/) holds one golden example per message type. The Rust model is `hub/crates/proto`. The frame model is `de.tillmaessen.fernanzeiger.proto` and uses `org.json`.

The hub serves this protocol on `GET /frame`. `accept_inbound` is the frame-to-hub check. `Reject` is the envelope the hub writes back. `decode_message` (and `ProtocolJson.parse` on the frame) accept both directions so fixtures round-trip. `ProtocolJson.parseFromHub` is what the frame applies.

## Envelope

| Field | JSON | Rule |
| --- | --- | --- |
| `t` | string | Message type. Direction is implied by `t`, not stored again. |
| `v` | integer | Protocol version. This document is version **1**. |
| `seq` | integer | Sender-local counter. Each direction has its own. The first message a sender transmits is `1`, then `2`. **`0` is reserved** and is rejected. |
| `body` | object | Payload. The field may be omitted on the wire, but every v1 type requires a body. Do not send `null`. Omit optional fields instead. |

`v` and `seq` are JSON integers, not fractional numbers. `seq` fits in an unsigned 64-bit integer. The frame reads it as a signed 64-bit integer (`2^63-1` max) because that is what `org.json` exposes.

Unknown fields are rejected in v1. A later version can ignore them. Typos should fail now, while there is one implementation on each side.

There is no timestamp, auth token, or sender id on the envelope. The frame id is learned from `hello`. A command and its `ack` are correlated by `request_id`, not by `seq`: those two messages travel in opposite directions, so they never share a counter. `seq` is only for order. Each direction has its own `SeqGate`.

```json
{"t":"hello","v":1,"seq":1,"body":{}}
```

The real bodies are the fixtures. Each file is one message. Sequence numbers in those files are examples, not one combined transcript. The frame's `hello` at `seq` 1 and the hub's `snapshot` at `seq` 1 are different counters.

The frame opens the socket. With `FERNANZEIGER_PAIRING=required` the hub requires TOFU pairing: a frame first sends `hello` with `pair: true`, the user approves the pending frame in the admin frontend (`/api/v1/pairing`), and the frame sends `pair` with the one-time code shown there; the hub answers `paired` with a per-frame token that every later `hello` (and `/audio`) must present. With `FERNANZEIGER_PAIRING=open` (legacy default) any `hello` is accepted and the network is the trust boundary: a trusted LAN, or a Tailscale tailnet. Either way a `command` before an accepted `hello` is `not_paired`, and a critical service call (locks, alarms, garage, vehicles) needs `confirm: true`.

## Messages

| `t` | Direction | Body |
| --- | --- | --- |
| `hello` | frame → hub | `frame_id`, `app_version`, `protocol_version`, `screen` (`width`, `height`, both ≥ 1). `protocol_version` must equal envelope `v`. Optional `features`: see below. Optional `token` (the paired token) and `pair` (start pairing). |
| `command` | frame → hub | `request_id`, `name`, `entity_id`, `service`, `data`. v1 allows one name: `call_service`. `data` is an object and may be `{}`. Optional `confirm: true` after the user confirmed on the frame; required for critical services. Only valid after an accepted `hello`. |
| `pair` | frame → hub | `code`: the one-time 6-digit code the admin frontend showed after approval. Answer to `pairing_pending`. |
| `pairing_pending` | hub → frame | `expires_in_s`: seconds until the pending entry expires. |
| `pairing_failed` | hub → frame | `reason`, `attempts_left`. Sent on a wrong `pair` code; the socket stays open. |
| `paired` | hub → frame | `token`: the per-frame token, sent exactly once. The frame persists it and presents it in every future `hello`. |
| `pairing_expired` | hub → frame | Empty body. The pending entry expired or ran out of attempts; the frame is unpaired and starts again with `hello` + `pair`. The hub closes the socket. |
| `snapshot` | hub → frame | `entities` (full list, possibly empty) and `layout`. |
| `entity_delta` | hub → frame | `entities` that changed since the last snapshot or delta. |
| `ack` | hub → frame | `request_id`, `ok`. When `ok` is false, `error` is a non-empty string and the frame rolls the optimistic change back. When `ok` is true, `error` is omitted. `ack.json` is the failure shape. `ack_ok.json` is the success shape. |
| `alert` | hub → frame | `level` (`info`, `nudge`, `urgent`), `title`, `text`, optional `ttl_ms`. Omitted ttl means the frame's default. `0` means until dismissed. |
| `config` | hub → frame | `night_mode`: `auto`, `on`, or `off`. Optional `template`: the frame layout. Optional `profile`: the screen profile id, only for a frame that listed `layout_profile`. |
| `forecast` | hub → frame | Weather reports: current `condition` and `temperature`, plus `daily` and `hourly` slots (`at`, `temperature`, `condition`, optional `precipitation`). |
| `calendar` | hub → frame | Calendar `events`: `entity_id`, `summary`, `start_ms`, `end_ms`, `all_day`. All-day instants are UTC midnight of the calendar date. |
| `theme` | hub → frame | Placeholder. `id` plus `#rrggbb` `background`, `foreground`, and `accent`. |
| `assistant` | hub → frame | Optional `preset`, `sequence`, `look` (`x`, `y` in 0..1), and `clock` (`auto`, `small`, `large`, `hidden`). At least one field. The frame ignores an unknown preset or sequence. |
| `event` | frame → hub | `name` is `tap`. `widget_id` is the tile. The hub publishes it on the HTTP event stream. |
| `message_show` | hub → frame | `id`, `text`, `priority` (`info`, `normal`, `important`, `critical`), `surface` (`badge`, `bubble`, `takeover`), `sender`, `unread`. Optional `title`, `show_ms`, `eyes`, `coalesced`. |
| `message_clear` | hub → frame | `id`, `reason` (`ack`, `expired`, `deleted`, `replaced`). |
| `message_ack` | frame → hub | `id`. A tap on the badge, bubble, or takeover. |
| `play_sound` | hub → frame, only to frames that listed `audio_out` in `hello.features` | `sound` (id from the frame's sound catalog, e.g. `tick`, `soft`, `chime`, `alarm`). Optional `priority` (`info`, `normal`, `important`, `critical`; default `normal`); quiet hours on the frame mute everything but `critical`. A frame without a speaker ignores it. |
| `speak_start` | hub → frame, only to frames that listed `audio_out` | Optional `text` (what is being said, for logging). After it, **binary WebSocket frames** carry PCM audio (s16le, 16 kHz, mono) until `speak_done`. |
| `speak_done` | hub → frame, only to frames that listed `audio_out` | Empty body. The last binary PCM frame of the announcement was sent; the frame plays out and may ack. |
| `error` | hub → frame | Protocol failure. Not an `ack`. `code`, `text`, optional `peer_v`. |

`config` and `theme` are separate so a theme can change without a config change. `theme` is still a placeholder: the frame does not apply it yet. `night_mode` is accepted and not applied yet.

An entity is `{ "id", "kind", "name", "state" }` plus optional `brightness`. `kind` is `light`, `switch`, `sensor`, `binary_sensor`, `climate`, `scene`, `cover`, `fan`, or `todo`. `state` is a display string (`on`, `off`, `heat`, `auto`). `brightness` is an integer 0–255 from Home Assistant, omitted when the device has none. A cover may also include `position`, an integer 0 (closed) to 100 (open) from `current_position`; its `state` is `open`, `closed`, `opening`, `closing`, or `unavailable`. A scene's `state` is the time it was last activated, or `unknown`. A `sensor` or `binary_sensor` may also include `unit` (Home Assistant's `unit_of_measurement`, such as `°C`, `%`, `W`) and `device_class` (such as `temperature`, `humidity`, `door`, `motion`), left out when Home Assistant has none; the hub sends them only to a frame that listed `entity_units`, and a sensor's `state` stays Home Assistant's own text (`21.5`, `unavailable`). A climate entity may also include `current_temperature`, `target_temperature` (JSON numbers, one decimal, degrees), and `hvac_action` (`heating`, `idle`, …). Do not send `null`. `layout` on a snapshot stays `{ "id" }`. The template lives on `config`, not on `layout`.

`forecast` and `calendar` are full replacements. The hub refreshes them from `weather.get_forecasts` and `calendar.get_events`. A daily slot may include `low` (Home Assistant `templow`). A weather widget may name a climate entity in `options.climate`; that entity arrives through the snapshot, not the forecast. Calendar colours include `indigo`, `lime` (`#d9e84a` for Schule), and `aqua` (`#3f9c95`, night `#2a6b66`).

`call_service` is the only command. `service` is `domain.service`, such as `light.turn_on`. The hub splits on the first dot and calls that Home Assistant service with `data` as `service_data`. `ack.ok` is true when Home Assistant accepts the call, and `error` is omitted. Otherwise `error` is `invalid_service`, `home_assistant_not_configured`, `home_assistant_unavailable`, `home_assistant_timeout`, or the Home Assistant error text. The frame shows the optimistic result immediately. An error `ack` with the same `request_id` rolls it back. A success `ack` leaves it in place until `entity_delta` or `snapshot` replaces that entity.

### Features

`hello.features` is an optional array of strings: what the client can do beyond the v1 baseline. The strings are unique and not empty, at most 32. The hub sends a message type or a field that a v1 frame does not know only to a client that listed the feature, because every parser in v1 rejects unknown fields. A client that lists nothing gets exactly what it got before. A name the hub does not know is accepted and ignored, so a client can list a feature before the hub has it. `GET /api/v1/frames` shows each frame's `features`.

| Feature | The hub then sends |
| --- | --- |
| `layout_profile` | `config.profile`: the id of the profile in `protocol/profiles/` that the hub chose from `hello.screen`. For a screen that has no profile it is the default, `wall-1280x800`. |

| `entity_units` | `unit` and `device_class` on `sensor` and `binary_sensor` entities of `snapshot` and `entity_delta`. |
| `rest` | `template.idle.doze_s`, `idle.sleep_s`, `idle.sleep_brightness`, `template.night.quiet`, `template.night.brightness` and `template.night.wake_brightness`: see "Rest and night" below. Without the feature the hub leaves them out of the template. |

Features that come with their first client are listed in `docs/clients.md`.

### Template

`config.template` is the per-frame layout. Omit it when the hub has no file; do not send `null`. The frame keeps the last template it stored and draws that while the hub is unreachable. A later `config` with a template replaces it live.

The file on disk is the template object, not the envelope and not the old tile list. [`schema/template.schema.json`](schema/template.schema.json) is the shape. Examples are `protocol/templates/kueche-flur.json` (the ground-floor hall frame on `wall-1280x800`: `room` tiles, scene cards, weather and next calendar), `protocol/templates/wand-7zoll-hochkant.json` (the same EG rooms and scenes on the portrait 7 inch panel, profile `wall-600x1024`; see `docs/panel-eg.md`), `protocol/templates/home.json`, and `protocol/templates/wand-7zoll.json` (landscape 7 inch on `wall-1024x600`, with `TODO.` entity ids). Every file in that directory must validate against the profile it names; a test checks that.

```json
{
  "version": 1,
  "frame_id": "kueche-flur",
  "calendars": [],
  "pages": [
    {
      "id": "home",
      "title": "Home",
      "type": "grid",
      "widgets": [
        {
          "id": "spots",
          "kind": "light",
          "entity_id": "light.kueche_spots",
          "col": 0,
          "row": 2,
          "w": 1,
          "h": 1,
          "options": { "label": "Küche Spots" }
        }
      ]
    }
  ],
  "rail": [
    { "page": "home", "icon": "house", "label": "Home" },
    { "page": "__overview", "icon": "layout-grid", "label": "Alles", "position": "bottom" }
  ],
  "idle": { "home_page": "home", "timeout_s": 60 },
  "night": { "lux_on": 3, "lux_off": 12, "delay_s": 30 }
}
```

Pages are `grid` or `fullscreen`. Widgets sit on the grid of the template's profile. Allowed spans are 1×1, 2×1, 2×2, 2×3, and 4×2 where they fit, and the full-width bars: one row, two rows, and the whole grid. On 6×4 that is 6×1, 6×2, and 6×4; on 5×3 it is 5×1, 5×2, and 5×3; on 3×5 it is 3×1, 3×2, and 3×5. Cells may touch; they may not overlap or leave the grid. `entity_id` is a string, an array of strings, or `null`. `kind` is a free string. The frame draws `light` and `switch` (a light becomes a dimmer when it has `brightness`, or when `options.dimmer` / `options.presets` is set). Any other kind is a placeholder. `options.calendars` on a widget, when present, is an array of ids from the top-level `calendars` list.

An `assistant` or `habitat` widget may set `options.clock` to `auto`, `small`, `large`, or `hidden`. Omitted means `auto`: the clock follows the preset `clockMode` in `assistant-motion.json`. `small` is Gravitas at 40 px, anchored 24 px from the bottom-left of the 4×2 habitat. `large` is the same anchor at 4×, used while the assistant sleeps. `hidden` scales the clock to 0. A runtime `assistant.clock` overrides the template until the next preset. The digits do not move; only the scale changes. `small` hides in 180 ms, before a message bubble would start.

`rail` lists the pages on the rail, in order: top to bottom on a left rail, left to right on a top or bottom rail. `__overview` with `position` `bottom` is the All button. Hidden pages stay off the rail and still appear in the overview. `idle.timeout_s` defaults to 60 when omitted. `idle.home_page` must be a page id.

### Rest and night

A panel rests when nobody uses it. `idle.timeout_s` (60) sends the panel back to `idle.home_page`, as before. The rest settings say when the assistant idles, falls asleep and the panel dims by day, and when the panel sleeps at night; they are optional and sent only to a frame that listed `rest`. A touch, a message and an `assistant` cue each start the count again:

| Field | Meaning | Default |
| --- | --- | --- |
| `idle.doze_s` | Seconds without a touch, cue or message, by day, after which the assistant idles (`doest`, the clock big again). 0 means never. | 120 |
| `idle.sleep_s` | Seconds without a touch, cue or message, by day, after which the assistant falls asleep and the backlight dims. 0 means never. Above `doze_s` when both are set. | 300 |
| `idle.sleep_brightness` | Backlight percent (1 to 100) while the assistant sleeps by day. | 30 |
| `night.quiet` | `{ "from": "22:00", "to": "07:00" }`: local time, `HH:MM`, may cross midnight, `from` and `to` differ. In `config.night_mode` `auto` the panel sleeps in this window. | 22:00 to 07:00 |
| `night.brightness` | Backlight percent (1 to 100) while the panel sleeps. | 10 |
| `night.wake_brightness` | Backlight percent while the panel is awake after a touch in quiet hours. | 50 |

`config.night_mode` decides first: `on` sleeps always, `off` never, `auto` follows `night.quiet`. `night.lux_on`, `lux_off` and `delay_s` stay for a panel with a light sensor. Asleep at night, the panel shows the night face: black, with the sleeping assistant (white eyes to the corner, large white clock) at its home-page tile position but without a card fill, and nothing else; after `sleep_close` the pose freezes (no breath, no `z`). By day the same sleep dims the backlight, leaves the page, and freezes the assistant the same way. The first touch on a sleeping panel only wakes it (it is not a tap on what is under the finger); then the page the template calls home shows at `wake_brightness` until `idle.timeout_s`, and the panel falls asleep again. The behaviour is `design/widgets/assistant.md`.

`profile` names the screen profile the template is written for. A profile is the geometry of one screen class on an 8 px lattice, one file in [`profiles/`](profiles/) checked by [`schema/profile.schema.json`](schema/profile.schema.json): the rail, the margins, and the grid (`cols`, `rows`, `cell`, `gutter`). `wall-1280x800` is 6×4 cells of 176 px with a 112 px rail and is the default when `profile` is omitted, so every older template is valid. `wall-1024x600` is 5×3 cells of 168 px with an 88 px rail. `wall-600x1024` is the same panel in portrait: 3×5 cells of 168 px with an 88 px rail along the bottom. `rail.position` is `left`, `top`, `bottom`, or `none`; a left rail counts in the width, a top or bottom rail in the height. The hub never sends `profile` in `config`, because a frame rejects fields it does not know. It picks the profile of a frame from `hello.screen`: the profile with exactly that width and height, else `wall-1280x800`, which the frame letterboxes as before. A template is sent only when its profile is the frame's. Otherwise the hub logs the reason and sends `night_mode` `auto` and no template, and the frame keeps the one it cached.

`FERNANZEIGER_TEMPLATES` is a directory with one `<frame_id>.json` per frame. The file name must be the `frame_id` of the template inside it. A file that does not parse, does not fit its profile, or has the wrong name is skipped and logged, and the rest load. A frame that has a file there gets it. `FERNANZEIGER_TEMPLATE` is the path of the template for every other frame. `FERNANZEIGER_LAYOUT` is read only when `TEMPLATE` is unset, and it must be this template format. If a frame has no file and the variable is unset, or the file fails validation, the hub sends `night_mode` `auto` and no template. The files are read when the hub starts. A valid `hello` is answered with `snapshot`, then `config`.

`layout` on a snapshot stays `{ "id" }`. The template lives on `config`, not on `layout`. `night_mode` is still accepted and not applied. `template.night` is the hysteresis the frame will use later (`lux_on`, `lux_off`, `delay_s`).

`entity_delta` lists entities that changed. It cannot remove an id, so a removed entity is delivered as a new `snapshot`. Domains outside the nine entity kinds are not sent. A frame skips an entity whose `kind` it does not know instead of rejecting the message.

## Version mismatch

The hub speaks version 1 only.

1. Read `v` before applying anything else.
2. If `v` is not the integer `1`, do not apply the message. Reply with an `error` envelope whose own `v` is `1` and whose `seq` is the hub's next sequence number:

```json
{"t":"error","v":1,"seq":1,"body":{"code":"version_mismatch","text":"unsupported protocol version","peer_v":2}}
```

`peer_v` is included when the peer's `v` was an integer. A fractional or non-numeric `v` still gets `version_mismatch`, without `peer_v`. The reply stays version 1 because that is the only version the hub can speak. There is no downgrade and no second attempt.

3. A missing `v`, or any other envelope the hub cannot read, is `malformed`, not a version mismatch.
4. If the envelope is v1 but `hello.protocol_version` disagrees, the hub replies `inconsistent_version` with `peer_v` set to the body value and does not register the frame.
5. `seq` 0 is `reserved_seq`. The socket stays open. This is checked after direction, so a hub-to-frame message with `seq` 0 is `wrong_direction`.
6. A hub-to-frame `t` received by the hub (`snapshot`, `entity_delta`, `ack`, `alert`, `config`, `forecast`, `calendar`, `theme`, `assistant`, `message_show`, `message_clear`, `play_sound`, `speak_start`, `speak_done`, `pairing_pending`, `pairing_failed`, `paired`, `pairing_expired`, `error`) is `wrong_direction`, including when the body is junk. The frame's `parseFromHub` rejects `hello`, `command`, `pair`, `event`, and `message_ack` the same way.
7. After a message is accepted, `SeqGate` requires the next `seq` to be exactly one higher than the last accepted value, starting at 1. A gap or a replay is `seq_gap`. The gate does not advance. `0` never reaches the gate.
8. `malformed`, `unknown_type`, and `unknown_command` are replied to and the socket stays open.

The hub then closes the WebSocket after `version_mismatch`, `inconsistent_version`, `wrong_direction`, `seq_gap`, or `not_paired`.

The frame treats `version_mismatch` and `inconsistent_version` as the end of the session and does not reconnect claiming the same version. A dropped socket, `seq_gap`, or `wrong_direction` starts a new connection whose counters begin at 1. `ProtocolJson.parse` accepts only v1.
