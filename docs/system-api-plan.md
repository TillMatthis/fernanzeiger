# System API

The hub is the interface to the whole Fernanzeiger system: frames, templates, tiles, messages, and the assistant. Home Assistant, a bot, and the MCP server all call the same functions. Phase 1 is the HTTP surface below, phase 2 added the message queue, and phase 3 added MCP. Replies and sound are specified here and not built yet.

The frame still dials the hub. Nothing in this API opens a socket to a panel. A call that names a frame is delivered on the session that frame already opened.

## Auth

Phase 1 uses one bearer token, `FERNANZEIGER_API_TOKEN`. Unset or empty means the `/api/v1` routes are not mounted. A request without `Authorization: Bearer <token>` is `401`.

Later phases issue one token per client. That identity is what rate limits, quiet hours, and the audit log key on. The phase 1 token is a single shared secret, not a per-bot identity.

`FERNANZEIGER_API_BIND` listens on its own address. Unset means the API shares the hub port (`FERNANZEIGER_BIND`, default `0.0.0.0:8787`). `/mcp` is mounted with the API, so it follows the same token and the same address.

## Phase 1 (this tree)

| Method | Path | Body |
| --- | --- | --- |
| `GET` | `/api/v1/frames` | Connected frames: id, app version, protocol, screen, `connected_at_ms`. |
| `GET` | `/api/v1/state` | Entity snapshot. Same objects as protocol `snapshot.entities`. |
| `POST` | `/api/v1/assistant` | `{ frame?, preset?, sequence?, look?: {x, y}, clock? }`. `frame` is an id or `all` (the default). `look` is the rig pair position, 0..1. `clock` is `auto`, `small`, `large`, or `hidden`. |
| `GET` | `/api/v1/events` | `text/event-stream`. Events: `connect`, `disconnect`, `tap`, `ack`. |

`POST /api/v1/assistant` becomes a protocol `assistant` message on each targeted session. An unknown preset or sequence is ignored on the frame. A named frame that is not connected is `404`. A full outbound queue is `503`.

A short tap on the habitat tile sends protocol `event` `{ name: "tap", widget_id }` and the stream emits it. A panel `command` is also emitted as a tap (`entity_id`, `service`). Brightness drags therefore show up as many taps. `ack` events are the hub's replies to those commands.

`hub/scripts/fz` is a thin client: `fz frames`, `fz state`, `fz events`, `fz assistant freut_sich`.

### Habitat clock (motion v5)

The clock is part of the assistant tile, not a separate widget. It is anchored 24 px from the bottom-left of the 4×2 reference box (760×368). The baseline-left stays there. Modes only change scale:

| Mode | Scale | When |
| --- | --- | --- |
| `small` | 1 (Gravitas 40 px) | Idle and most presets. Wander stays out of the clock's keep-out. |
| `large` | 4 | Sleep. Slit eyes sit top-right. |
| `hidden` | 0 | Messages, alarm, surprise. |

`options.clock` on the widget is `auto` (default), `small`, `large`, or `hidden`. `auto` follows the preset `clockMode`. An `assistant.clock` field overrides that until the next preset. `small` → `hidden` takes 180 ms, so the clock is gone before a bubble would start at 300 ms. The digits do not translate.

Sleep is the `sleep_close` sequence (slit variant A). Three `z` glyphs then drift up-right from just below the left slit: stagger 800 ms, period 2.4 s, +96 px / −64 px, size 18→28, fade in over the first 15 % and out after 60 %. Only opacity, position, and size move. There is no blur. Bubble drawing is not in this phase.

## Phase 2 — message queue

Implemented: `POST/GET/DELETE /api/v1/messages`, per-frame presentation, dedupe, an 8-per-minute sender limit, TTL, quiet hours (22:00–07:00, critical still takes over), and SSE `shown` / `acked` / `expired`. The frame draws info as a badge, normal and important as the growing habitat bubble (`message` sequence, clock hidden by 180 ms, bubble from 300 ms), and critical as a takeover. Sound, swipe-to-snooze, and the idle badge rotation are still later.

A message has `id`, `source` (`botId`, `name`, `icon`, optional `color`), `priority` (`info`, `normal`, `important`, `critical`), `type` (`text`, `question`, `reminder`, `announcement`), `title`, `body`, up to two actions in the habitat (three on a takeover), `ttlSec`, `sticky`, `quietHours` (`respect` or `override`), `sound`, `dedupeKey`, and `target` (`device`, `room`, or `all`).

Priority decides the surface:

| Priority | Surface | Clock | Sound | How long | Night |
| --- | --- | --- | --- | --- | --- |
| `info` | Badge. Shown as a bubble only in the idle rotation. | stays large/small as the preset says | none | ttl 1 h | badge only |
| `normal` | Bubble in the habitat, then a badge. | `small` | soft | 12 s | badge, silent, eyes stay asleep |
| `important` | Bubble, amber tile, sticky. | `small` | chime | 30 s, repeat after 10 min | badge, eyes `doest` for 3 s, no sound |
| `critical` | Full-screen takeover. Needs an ack. | `hidden` | alarm | until ack | takeover, alarm, full brightness |

The standard bubble is the `message` sequence: the clock hides first (180 ms), the eyes step aside from 200 ms (pairX 0.08, pairY 0.62, pairScale 0.7), and the bubble grows from 300 ms. `critical` replaces that with a takeover. It does not add a second animation on top.

`question` shows actions. Unanswered, it becomes a badge and the eyes use `wartet_auf_antwort`. `reminder` from a calendar uses the teal tile and a "In 10 min" action. `announcement` has no actions and leaves after `showMs`. `text` opens the full body on tap.

Queue rules:

- One message on screen at a time. Order is priority descending, then age.
- Behind the current bubble, up to two offset cards. The badge count caps at `9+`.
- The next message shrinks the bubble to 30 % (220 ms) and grows the new body. The eyes stay aside.
- `critical` preempts immediately. `important` waits until the current bubble has been up for 4 s.
- While idle, unread `normal` and `info` rotate every 20 s for 8 s, at most 3 passes.
- The same `dedupeKey` replaces the queued body and does not restart the animation.
- TTL expiry removes the message with the exit ease. No new animation.

Ack, dismiss, timeout:

- An action tap returns that action id to the sender. The bubble leaves. The eyes play `freut_sich` for 600 ms.
- Swipe left or "Später" snoozes 30 minutes. An announcement is dropped instead.
- A tap on the body opens the detail overlay.
- After `showMs`, sticky and important messages become a badge. Info and announcements are dropped.

Night uses the template quiet hours, default 22:00–07:00. Info and normal stay badges, silent, eyes asleep. Important is a badge plus 3 s of `doest`, silent. Critical overrides: takeover, alarm, full brightness. The first touch after quiet hours shows the waiting stack with the standard bubble animation.

Service calls proxied to Home Assistant are in: `POST /api/v1/service` with `{ "entity_id", "service": "domain.service", "data": {...} }` calls the same hub function a frame `command` makes. `503` when HA is not configured or unreachable, `504` on timeout, `502` when HA rejects the call, `400` on a malformed body. Scenes are service calls with a scene entity.

Template read/validate/update/distribute is in: `GET /api/v1/templates` lists the fallback and every per-frame template, `GET /api/v1/templates/:frame_id` reads one (`404` when none is stored), `PUT /api/v1/templates/:frame_id` validates the body as a template (the same check a `<frame_id>.json` file gets at startup; the template's `frame_id` must match the path, else `400 frame_id_mismatch`), stores it, and pushes a fresh `config` to the frame when it is connected (`delivered` in the reply). `DELETE /api/v1/templates/:frame_id` removes the per-frame template so the frame gets the fallback again. Templates are held in memory; the startup files are unchanged. The frame controls still open: active page, brightness, night mode.

## Phase 3 — MCP

Built. An MCP server in the hub process at `/mcp`, using the official Rust SDK (`rmcp`). It is Streamable HTTP, stateless: no sessions, and every request gets a plain JSON reply. It is mounted with the API, so `FERNANZEIGER_API_TOKEN` unset means no `/mcp` (`404`), and a missing or wrong bearer token is `401`. There is no stdio transport. Frames and messages live in the running hub, and a second process could not reach them.

Each tool runs the function behind its `/api/v1` route and returns that route's JSON body as `structuredContent`. A status that is not a success becomes `isError`, so a bot reads the same `error` codes over both. Input that does not fit a tool's schema (an unknown field, a wrong type) also comes back as a tool error, with the field named.

| Tool | Route |
| --- | --- |
| `list_frames` | `GET /api/v1/frames` |
| `get_state` | `GET /api/v1/state` |
| `set_assistant` | `POST /api/v1/assistant` |
| `send_message` | `POST /api/v1/messages` (sender defaults to `mcp`) |
| `list_messages` | `GET /api/v1/messages` |
| `delete_message` | `DELETE /api/v1/messages/:id` |
| `call_service` | `POST /api/v1/service` |
| `wait_for_message` | `GET /api/v1/messages/:id/wait?timeout_s=1..30` (default 10), long-poll: `finished` + the message with `status` and the tapped `action` |
| `play_sound` | `POST /api/v1/play_sound` |
| `speak` | `POST /api/v1/speak` — `{ "text", "frame"?, "priority"? }`; synthesizes with the hub's Wyoming TTS, resamples to 16 kHz, streams `speak_start` + binary PCM + `speak_done` to `audio_out` frames; `503` without TTS, `muted:true` in quiet hours unless `critical` |
| `list_templates` | `GET /api/v1/templates` |
| `get_template` | `GET /api/v1/templates/:frame_id` |
| `set_template` | `PUT /api/v1/templates/:frame_id` |
| `delete_template` | `DELETE /api/v1/templates/:frame_id` |
| `wait_for_events` | `GET /api/v1/events`, as a poll: up to 30 s, up to 100 events, nothing is replayed between calls |

`ack`, template, and service calls come with their routes. A tool without a route would be a second code path.

`Host` check: `FERNANZEIGER_MCP_ALLOWED_HOSTS` is a comma-separated list of accepted `Host` values. Unset, any host passes, because the bearer token is the gate. A request that carries an `Origin` header, which a page in a browser does, is always refused.

## Phase 4 — replies

Built. A bot that enqueued a message receives the tapped action id, the dismiss, or the timeout. `message_ack` from a frame carries an optional `action`; the SSE stream emits it as a `message`/`acked` event with `tapped_action`, and `GET /api/v1/messages/:id/wait?timeout_s=1..30` long-polls until the message is `acked` / `expired` / `deleted` and returns it with `status` and `action` (`finished: false` on timeout, `404` for an unknown id). MCP exposes the same as `wait_for_message`.

## Sound (not built)

A house-wide sound path, separate from the message queue but used by it.

- UI ticks, alert stingers, and spoken announcements play on the frame speaker.
- Each frame has its own volume. Quiet hours mute everything except `critical` / alarm.
- Message sounds are `none`, `soft`, `chime`, and `alarm`, one sound per message, never on rotation or dedupe.
- Assistant sequences can name a sound on a keyframe (`sound` in `assistant-motion.json`). A looping sequence does not retrigger that sound every cycle unless the key says so.
- HTTP and MCP gain `play_sound`: `POST /api/v1/play_sound` with `{ "sound", "frame"?, "priority"? }` sends a `play_sound` protocol message to the targeted frame(s); `404` for an unknown frame, `400` on a bad sound id. The MCP tool is `play_sound`. Frames that cannot play a sound ignore the message.

Samples and the one-shot mixer are started: `design/sounds/` (`tick`, `listen`, `soft`, `chime`, `alarm` at PCM 16 kHz mono) and `clients/esp32/components/fz_audio` (host-tested mixer with quiet-hours mute except `alarm`). Codec playback on the board is still open. TTS announcements are in: `POST /api/v1/speak` (route and MCP tool `speak`) synthesize on the hub and stream to `audio_out` frames; the ESP32 playback path is the next slice. The TTS engine and the `speak` route are proposed in `docs/voice-concept.md`.

## Open questions

- One shared token is enough until per-client limits exist. Who mints those tokens?
- `look.x` / `look.y` are the rig's 0..1 pair position. Confirm that with the motion file before bots send offsets from centre.
- Panel dimmer drags emit a tap per `command`. The stream may need a coalesce before it is useful to Home Assistant.
- `GET /api/v1/frames` does not yet report the active page, brightness, or night mode.
- An assistant cue for a frame that is offline is dropped. Phase 2 can queue it.
- Whether Home Assistant should subscribe to `/api/v1/events` or poll.
- Which frames have a speaker, and which TTS voice speaks announcements.
