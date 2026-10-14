# Architecture

Fernanzeiger is a wall panel and a hub.

The frame is an Android device. The target hardware is a 1280×800 landscape panel, 32-bit ARM, Android 6 (API 23). It dials out to the hub. The hub does not open a connection to the panel.

That session is one bidirectional WebSocket. Protocol v1 (`hello`, `command`, `snapshot`, `entity_delta`, `ack`, `alert`, `config`, `theme`, `error`) is specified in `protocol/README.md`. A version the hub does not speak is answered with `error` and is not applied. The socket itself comes later.

The hub keeps devices in `core`. The HTTP API and MCP will call the same functions there, so a tool and a route cannot drift apart. Home Assistant is an upstream the hub connects to (`ha`). That outbound socket will use `tokio-tungstenite` on the tokio runtime. Blocking HTTP clients do not run on async tasks.

The hub will advertise itself with mDNS. The container uses host networking so multicast can reach the LAN. See `deploy/compose.yaml`.

There is no authentication. Run the hub on a trusted LAN or a Tailscale tailnet only.

When the hub is unreachable, the frame still keeps a clock and night mode on its own. That local UI is not in this scaffold. The placeholder canvas shows the app name and `not connected`.
