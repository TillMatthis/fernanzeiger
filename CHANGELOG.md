# Changelog

Notable changes to Fernanzeiger are recorded here.

The format follows Keep a Changelog. Versions follow Semantic Versioning once the project ships.

## [Unreleased]

### Added

- Per-frame templates. The hub loads `FERNANZEIGER_TEMPLATE` (or `FERNANZEIGER_LAYOUT`, same format), checks the 6×4 grid, and sends the template in `config`. The frame caches it, draws the rail and the All overview, and updates live. `protocol/templates/kueche-flur.json` is the kitchen/hall fixture.
- Light, switch, and dimmer widgets at S/M/L. Switches call `switch.turn_on` / `switch.turn_off`. A dimmer value opens a slider sheet with presets. Idle returns to the template home page.
- Weather and calendar widgets. The hub polls `weather.get_forecasts` and `calendar.get_events` and pushes `forecast` and `calendar`. The week page filters by calendar. A weather tile can show an indoor climate line (`options.climate`) that opens the heating sheet. A 2×1 weather tile shows the icon, the current temperature, and the day's high and low.
- Climate widgets. The 2×1 tile shows the current temperature in Source Code Pro, the setpoint, and an Auto/Heizen/Aus pill. Amber is used only while `hvac_action` is `heating`. A tap opens the heating sheet (15–25 °C, 0.5° steps, Eco/Normal/Komfort, mode segments). A long-press shows the mode. `protocol/templates/climate-widget.json` is the fixture; `kueche-flur.json` does not place the tile yet.
- Home Assistant WebSocket client: long-lived token auth, `subscribe_entities`, `call_service`, and reconnect backoff. Unset `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` leaves the snapshot empty.
- mDNS advertisement of `_fernanzeiger._tcp`, and frame discovery with `NsdManager`. A long-press on the empty rail saves a manual hub URL that overrides discovery.
- Hub WebSocket `/frame`: one session per panel, a bounded outbound queue, a snapshot of known entities on `hello`, and an `ack` for `call_service`. `/health` includes the connected frame count and entity count.
- Frame OkHttp client with `hello`, ping, reconnect backoff, and a cleartext network security config for LAN `ws://`.
- Protocol checks for `wrong_direction` and `seq_gap`, plus an `ack_ok` fixture.
- Rust hub workspace (`core`, `proto`, `ha`, `server`) and a `/health` route.
- Android frame placeholder that draws the app name and a not-connected state.
- Protocol notes, deploy files, and a CI workflow.
- Protocol v1 message types, JSON Schema, and golden fixtures, with Rust and Kotlin models.

### Changed

- `config` no longer carries a `tiles` list. The old layout file is not read.
- `command` is forwarded to Home Assistant instead of being acked `not_implemented`.
- The frame no longer dials a fixed `10.0.0.1` address.
- Android application id and namespace are `de.tillmaessen.fernanzeiger`.
