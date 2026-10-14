# Architecture

Fernanzeiger is a wall panel and a hub.

The frame is an Android device. The target hardware is a 1280×800 landscape panel, 32-bit ARM, Android 6 (API 23). It dials out to the hub. The hub does not open a connection to the panel.

That session is one bidirectional WebSocket at `/frame`. One task per frame, with a bounded outbound queue. A valid `hello` gets a `snapshot` of the entities the hub currently knows, then a `config` with the tile list from `FERNANZEIGER_LAYOUT`. `command` with `call_service` is forwarded to Home Assistant and acked `ok` or `error`. The hub closes the socket after `version_mismatch`, `inconsistent_version`, `wrong_direction`, or `seq_gap`. Protocol v1 is specified in `protocol/README.md`.

The hub keeps devices in `core`. The HTTP API and MCP will call the same functions there, so a tool and a route cannot drift apart. Home Assistant is an upstream the hub connects to (`ha`) with `tokio-tungstenite`: auth, `subscribe_entities`, and `call_service`. The client reconnects with backoff. If `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` is unset, no socket is opened and the snapshot stays empty. Domains other than `light`, `switch`, `sensor`, `binary_sensor`, and `climate` are dropped. A removal is sent as a new `snapshot` because `entity_delta` has no removal list. Blocking HTTP clients do not run on async tasks.

The hub advertises `_fernanzeiger._tcp` (TXT `path=/frame`). The frame resolves it with `NsdManager`. A manual `ws://` or `wss://` URL in the panel settings overrides discovery. The container uses host networking so multicast can reach the LAN. See `deploy/compose.yaml`.

There is no authentication. Run the hub on a trusted LAN or a Tailscale tailnet only.

When the hub is unreachable, the frame still keeps a clock and night mode on its own. That local clock is not in this build. The canvas draws the tiles from the last `config`: lights toggle, dimmers slide. The change is shown immediately, rolled back on an error `ack`, and replaced when an `entity_delta` arrives. The header shows `connecting`, `connected`, or `disconnected`. The frame reconnects with exponential backoff, except after a version error. Discovery shows `connecting` until a hub answers. `night_mode` and `theme` are still not applied.
