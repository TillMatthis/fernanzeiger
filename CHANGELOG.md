# Changelog

Notable changes to Fernanzeiger are recorded here.

The format follows Keep a Changelog. Versions follow Semantic Versioning once the project ships.

## [Unreleased]

### Added

- Hub WebSocket `/frame`: one session per panel, a bounded outbound queue, an empty snapshot on `hello`, and a `not_implemented` ack on `command`. `/health` includes the connected frame count.
- Frame OkHttp client with `hello`, ping, reconnect backoff, and a cleartext network security config for LAN `ws://`.
- Protocol checks for `wrong_direction` and `seq_gap`, plus an `ack_ok` fixture.
- Rust hub workspace (`core`, `proto`, `ha`, `server`) and a `/health` route.
- Android frame placeholder that draws the app name and a not-connected state.
- Protocol notes, deploy files, and a CI workflow.
- Protocol v1 message types, JSON Schema, and golden fixtures, with Rust and Kotlin models.

### Changed

- Android application id and namespace are `de.tillmaessen.fernanzeiger`.
