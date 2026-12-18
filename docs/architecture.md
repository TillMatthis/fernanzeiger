# Architecture

Fernanzeiger is a wall panel and a hub.

The frame is an Android device. The target hardware is a 1280×800 landscape panel, 32-bit ARM, Android 6 (API 23). It dials out to the hub. The hub does not open a connection to the panel.

That session is one bidirectional WebSocket at `/frame`. One task per frame, with a bounded outbound queue. A valid `hello` gets a `snapshot` of the entities the hub currently knows, then a `config` whose optional `template` comes from `FERNANZEIGER_TEMPLATE` (`FERNANZEIGER_LAYOUT` is the fallback path). `command` with `call_service` is forwarded to Home Assistant and acked `ok` or `error`. The hub closes the socket after `version_mismatch`, `inconsistent_version`, `wrong_direction`, or `seq_gap`. Protocol v1 is specified in `protocol/README.md`.

The hub keeps devices in `core`. Phase 1 HTTP checks (bearer compare, assistant body) live there too, so an MCP tool and a route cannot drift apart. The route handlers and the tools both call one function per operation in `server/src/api.rs`. The live fan-out to frames stays in `server`. See `docs/system-api-plan.md`. Home Assistant is an upstream the hub connects to (`ha`) with `tokio-tungstenite`: auth, `subscribe_entities`, and `call_service`. The client reconnects with backoff. If `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` is unset, no socket is opened and the snapshot stays empty. Domains other than `light`, `switch`, `sensor`, `binary_sensor`, `climate`, `scene`, `cover`, `fan`, and `todo` are dropped. A removal is sent as a new `snapshot` because `entity_delta` has no removal list. Blocking HTTP clients do not run on async tasks.

The hub advertises `_fernanzeiger._tcp` (TXT `path=/frame`) with `mdns-sd`, on the addresses its HTTP listener accepts: IPv4 only for `0.0.0.0`, both families for `[::]`, one address for a specific bind. Without that, the daemon announced every address of every interface, including a dozen link-local IPv6 addresses that belong to other interfaces, for an IPv4 listener; `NsdManager` resolves a single address and could pick one of those. The frame resolves the service with `NsdManager`. A manual `ws://` or `wss://` URL in the panel settings overrides discovery. The container uses host networking so multicast can reach the LAN; that works on a Linux host and not under Docker Desktop, where the host network is a VM. See `deploy/compose.yaml`.

`mdns-sd` skips an interface it cannot send on and reports that only through the `log` crate, which the hub does not install, so `register` succeeds even when nothing leaves the host. On macOS that can happen when the app that launched the hub was denied Local Network access; a Seatbelt profile that blocks UDP 5353 reproduces it. The hub reads the daemon's event channel instead: it logs each announcement and, if none comes within 5 s, a warning with the causes. Dropping the advertisement unregisters the service, which sends goodbye packets. `main` returns on Ctrl-C and SIGTERM so that drop runs; before, a stopped hub stayed in browser caches for the 75 minute PTR lifetime.

The frame socket has no authentication. Run the hub on a trusted LAN or a Tailscale tailnet. `/api/v1` and `/mcp` are separate: both stay dark until `FERNANZEIGER_API_TOKEN` is set, and then require that bearer token.

When the hub is unreachable, the frame draws the last template it cached, including the local clock. Lights toggle, dimmers slide, and the heating sheet moves from that cache. The change is shown immediately, rolled back on an error `ack`, and replaced when an `entity_delta` arrives. A small dot on the rail shows `connecting`, `connected`, or `disconnected`. The frame reconnects with exponential backoff, except after a version error. Discovery shows `connecting` until a hub answers. `night_mode` and the rest settings of `template.idle` and `template.night` are applied (the panel dozes, sleeps and shows the night face: `protocol/README.md`, "Rest and night"); `template.night.lux_*` and `theme` are stored and not applied yet. Unknown widget kinds draw as placeholders.

## Update and content flow (ESP32-P4 frame)

Two over-the-air paths, same board id: firmware OTA (rare, reboots, rollback via dual slots) and asset bundles (frequent, no reboot, sha256-verified into the `assets` partition). Terms: `docs/glossary.md`. **Rule: changes to this flow update this diagram in the same PR** (see `CONTRIBUTING.md`).

```mermaid
flowchart TB
  subgraph hub [Hub]
    FW["GET /api/v1/firmware/:board(+/bin)<br/>FERNANZEIGER_FIRMWARE_DIR/<board>.bin + .json"]
    AS["GET /api/v1/assets/:board[/file/:name]<br/>FERNANZEIGER_ASSETS_DIR/<board>/manifest.json + files"]
  end
  subgraph frame [ESP32-P4 frame]
    OTA["fz_ota: poll firmware manifest,<br/>compare version, flash other slot, reboot"]
    ASSETS["fz_assets: poll assets manifest,<br/>sha256-verify, write /assets/*,<br/>store version in NVS fz/assets_ver"]
    SPIFFS[("assets partition<br/>SPIFFS, /assets")]
    OTA0[("ota_0")] --- OTA1[("ota_1")]
    OTA --> OTA0
    ASSETS --> SPIFFS
  end
  FW -->|board + bearer token| OTA
  AS -->|board + bearer token| ASSETS
  CRASH["POST /api/v1/frames/:id/crash<br/>FERNANZEIGER_CRASH_DIR, GET /api/v1/crashes"] -->|frame_id + bearer| CR["fz_crash: upload dump + last logs, erase"]
  CR --> CD[("coredump partition<br/>64 KB")]
```

Flash layout: `clients/esp32/partitions.csv` — `nvs`, `phy_init`, `otadata`, `ota_0`/`ota_1` (12 MB each), `assets` (8 MB SPIFFS). Changing the table erases flash; boards must be reflashed once over USB.
