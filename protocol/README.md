# Protocol v1

Fernanzeiger messages are UTF-8 JSON objects, one per WebSocket text frame.
This document is the behavior. [`schema/v1.schema.json`](schema/v1.schema.json) is the structure.
[`fixtures/`](fixtures/) holds one golden example per message type. The Rust model is `hub/crates/proto`. The frame model is `de.tillmaessen.fernanzeiger.proto` and uses `org.json`.

The socket is not implemented yet. `accept_inbound` in the proto crate is the decision the hub will make before it changes state, and `Reject` is the envelope it will write back.

## Envelope

| Field | JSON | Rule |
| --- | --- | --- |
| `t` | string | Message type. Direction is implied by `t`, not stored again. |
| `v` | integer | Protocol version. This document is version **1**. |
| `seq` | integer | Sender-local counter. Each direction has its own. The first message a sender transmits is `1`, then `2`. **`0` is reserved** and is rejected. |
| `body` | object | Payload. The field may be omitted on the wire, but every v1 type requires a body. Do not send `null`. Omit optional fields instead. |

`v` and `seq` are JSON integers, not fractional numbers. `seq` fits in an unsigned 64-bit integer. The frame reads it as a signed 64-bit integer (`2^63-1` max) because that is what `org.json` exposes.

Unknown fields are rejected in v1. A later version can ignore them. Typos should fail now, while there is one implementation on each side.

There is no timestamp, auth token, or sender id on the envelope. The frame id is learned from `hello`. A command and its `ack` are correlated by `request_id`, not by `seq`: those two messages travel in opposite directions, so they never share a counter. `seq` is only for order, and later for detecting gaps. Gap checks are not done yet.

```json
{"t":"hello","v":1,"seq":1,"body":{}}
```

The real bodies are the fixtures. Each file is one message. Sequence numbers in those files are examples, not one combined transcript. The frame's `hello` at `seq` 1 and the hub's `snapshot` at `seq` 1 are different counters.

The frame opens the socket. There is no auth token. The network is the trust boundary: a trusted LAN, or a Tailscale tailnet.

## Messages

| `t` | Direction | Body |
| --- | --- | --- |
| `hello` | frame → hub | `frame_id`, `app_version`, `protocol_version`, `screen` (`width`, `height`, both ≥ 1). `protocol_version` must equal envelope `v`. |
| `command` | frame → hub | `request_id`, `name`, `entity_id`, `service`, `data`. v1 allows one name: `call_service`. `data` is an object and may be `{}`. |
| `snapshot` | hub → frame | `entities` (full list, possibly empty) and `layout`. |
| `entity_delta` | hub → frame | `entities` that changed since the last snapshot or delta. |
| `ack` | hub → frame | `request_id`, `ok`. When `ok` is false, `error` is a non-empty string and the frame rolls the optimistic change back. When `ok` is true, `error` is omitted. |
| `alert` | hub → frame | `level` (`info`, `nudge`, `urgent`), `title`, `text`, optional `ttl_ms`. Omitted ttl means the frame's default. `0` means until dismissed. |
| `config` | hub → frame | Placeholder. `night_mode`: `auto`, `on`, or `off`. |
| `theme` | hub → frame | Placeholder. `id` plus `#rrggbb` `background`, `foreground`, and `accent`. |
| `error` | hub → frame | Protocol failure. Not an `ack`. `code`, `text`, optional `peer_v`. |

`config` and `theme` are separate so a theme can change without a config change. Both are placeholders: the frame does not apply them yet.

An entity is `{ "id", "kind", "name", "state" }`. `kind` is `light`, `switch`, `sensor`, `binary_sensor`, or `climate`. `state` is a display string (`on`, `off`, `21.5`). `layout` is `{ "id" }` until a real layout document exists. The id lets the frame tell this placeholder from a later layout.

`call_service` is the only command. `service` is a name such as `light.turn_on`. The frame shows the optimistic result immediately and waits for `ack` with the same `request_id`.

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
5. `seq` 0 is `reserved_seq`. Other `error` codes are `unknown_type` and `unknown_command`.

The frame treats `version_mismatch` and `inconsistent_version` as the end of the session: show `text`, and do not reconnect claiming the same version. `ProtocolJson.parse` on the frame accepts only v1, which is what the frame speaks and what these replies are.

Direction (who may send which `t`) is a convention until the socket exists. The checks above do not yet know which peer is the frame.
