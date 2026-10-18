# Architecture

Fernanzeiger is a wall panel and a hub.

The frame is an Android device. The target hardware is a 1280×800 landscape panel, 32-bit ARM, Android 6 (API 23). It dials out to the hub. The hub does not open a connection to the panel.

That session is one bidirectional WebSocket at `/frame`. One task per frame, with a bounded outbound queue. A valid `hello` gets a `snapshot` of the entities the hub currently knows, then a `config` whose optional `template` comes from `FERNANZEIGER_TEMPLATE` (`FERNANZEIGER_LAYOUT` is the fallback path). `command` with `call_service` is forwarded to Home Assistant and acked `ok` or `error`. The hub closes the socket after `version_mismatch`, `inconsistent_version`, `wrong_direction`, or `seq_gap`. Protocol v1 is specified in `protocol/README.md`.

The hub keeps devices in `core`. Phase 1 HTTP checks (bearer compare, assistant body) live there too, so an MCP tool and a route cannot drift apart. The route handlers and the tools both call one function per operation in `server/src/api.rs`. The live fan-out to frames stays in `server`. See `docs/system-api-plan.md`. Home Assistant is an upstream the hub connects to (`ha`) with `tokio-tungstenite`: auth, `subscribe_entities`, and `call_service`. The client reconnects with backoff. If `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` is unset, no socket is opened and the snapshot stays empty. Domains other than `light`, `switch`, `sensor`, `binary_sensor`, and `climate` are dropped. A removal is sent as a new `snapshot` because `entity_delta` has no removal list. Blocking HTTP clients do not run on async tasks.

The hub advertises `_fernanzeiger._tcp` (TXT `path=/frame`). The frame resolves it with `NsdManager`. A manual `ws://` or `wss://` URL in the panel settings overrides discovery. The container uses host networking so multicast can reach the LAN. See `deploy/compose.yaml`.

The frame socket has no authentication. Run the hub on a trusted LAN or a Tailscale tailnet. `/api/v1` and `/mcp` are separate: both stay dark until `FERNANZEIGER_API_TOKEN` is set, and then require that bearer token.

When the hub is unreachable, the frame draws the last template it cached, including the local clock. Lights toggle, dimmers slide, and the heating sheet moves from that cache. The change is shown immediately, rolled back on an error `ack`, and replaced when an `entity_delta` arrives. A small dot on the rail shows `connecting`, `connected`, or `disconnected`. The frame reconnects with exponential backoff, except after a version error. Discovery shows `connecting` until a hub answers. `night_mode`, `template.night`, and `theme` are stored and not applied yet. Unknown widget kinds draw as placeholders.
