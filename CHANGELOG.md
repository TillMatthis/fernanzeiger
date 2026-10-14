# Changelog

Notable changes to Fernanzeiger are recorded here.

The format follows Keep a Changelog. Versions follow Semantic Versioning once the project ships.

## [Unreleased]

### Added

- Home Assistant WebSocket client: long-lived token auth, `subscribe_entities`, `call_service`, and reconnect backoff. Unset `FERNANZEIGER_HA_URL` or `FERNANZEIGER_HA_TOKEN` leaves the snapshot empty.
- Frame light and dimmer tiles. The hub sends the tile list in `config` from `FERNANZEIGER_LAYOUT`. Taps and the dimmer slider update immediately, revert on an error `ack`, and reconcile on `entity_delta`. Optional entity `brightness` is 0–255.
- mDNS advertisement of `_fernanzeiger._tcp`, and frame discovery with `NsdManager`. A long-press saves a manual hub URL that overrides discovery.
- Hub WebSocket `/frame`: one session per panel, a bounded outbound queue, a snapshot of known entities on `hello`, and an `ack` for `call_service`. `/health` includes the connected frame count and entity count.
- Frame OkHttp client with `hello`, ping, reconnect backoff, and a cleartext network security config for LAN `ws://`.
- Protocol checks for `wrong_direction` and `seq_gap`, plus an `ack_ok` fixture.
- Rust hub workspace (`core`, `proto`, `ha`, `server`) and a `/health` route.
- Android frame placeholder that draws the app name and a not-connected state.
- Protocol notes, deploy files, and a CI workflow.
- Protocol v1 message types, JSON Schema, and golden fixtures, with Rust and Kotlin models.

### Changed

- `command` is forwarded to Home Assistant instead of being acked `not_implemented`.
- The frame no longer dials a fixed `10.0.0.1` address.
- Android application id and namespace are `de.tillmaessen.fernanzeiger`.
