# Architecture

Fernanzeiger is a wall panel and a hub.

The frame is an Android device. The target hardware is a 1280×800 landscape panel, 32-bit ARM, Android 6 (API 23). It dials out to the hub. The hub does not open a connection to the panel.

That session is one bidirectional WebSocket at `/frame`. One task per frame, with a bounded outbound queue. A valid `hello` gets an empty `snapshot`. `command` is acked `not_implemented` until Home Assistant is connected. The hub closes the socket after `version_mismatch`, `inconsistent_version`, `wrong_direction`, or `seq_gap`. Protocol v1 is specified in `protocol/README.md`.

The hub keeps devices in `core`. The HTTP API and MCP will call the same functions there, so a tool and a route cannot drift apart. Home Assistant is an upstream the hub connects to (`ha`). That outbound socket will use `tokio-tungstenite` on the tokio runtime. Blocking HTTP clients do not run on async tasks.

The hub will advertise itself with mDNS. The container uses host networking so multicast can reach the LAN. See `deploy/compose.yaml`.

There is no authentication. Run the hub on a trusted LAN or a Tailscale tailnet only.

When the hub is unreachable, the frame still keeps a clock and night mode on its own. That local UI is not in this build. The canvas shows `connecting`, `connected`, or `disconnected`, and the entity count from the latest snapshot. The frame reconnects with exponential backoff, except after a version error.
