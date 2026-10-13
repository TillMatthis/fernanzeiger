# Protocol

Fernanzeiger messages are UTF-8 JSON objects, one per WebSocket text frame.
The Rust view of the envelope lives in `hub/crates/proto`.

## Envelope

Every message carries:

| Field | JSON type | Meaning |
| --- | --- | --- |
| `t` | string | Message type, a lowercase dotted name such as `hello` or `state.snapshot`. |
| `v` | number | Protocol version. Version **1** is the only version this scaffold defines. A peer rejects a `v` it does not implement. |
| `seq` | number | Sender-local counter. Each direction has its own sequence. The first message a sender transmits is `1`, then `2`, and so on. `0` is reserved and must not be sent. |

`body` is optional. When present it is a JSON value whose shape depends on `t`. When the message has no payload, `body` is omitted.

```json
{"t":"hello","v":1,"seq":1,"body":{"from":"frame"}}
```

The frame opens the socket. After that, either side may send. There is no auth token in version 1. The network is the trust boundary: a trusted LAN, or a Tailscale tailnet.

## Fixtures

`fixtures/` will hold one JSON file per example message. It is empty in this scaffold. Add a fixture in the same change that introduces a new `t`.
