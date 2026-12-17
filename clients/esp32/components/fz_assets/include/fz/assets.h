// Asset bundle updates from the hub (E6, `assets` feature in hello). Polls
// `GET /api/v1/assets/<board>`; when the hub's manifest version is newer than the one stored in
// NVS, downloads every listed file (`/api/v1/assets/<board>/file/<name>`), verifies its SHA-256
// against the manifest and writes it into the `assets` SPIFFS partition, then records the new
// version. Content (motion file, fonts, icons, template) then needs no firmware flash.
// ESP-IDF only — the version comparison is fz/version.h (host-tested).
#pragma once

#include <cstdint>
#include <string>

namespace fz::assets {

struct Config {
  std::string hub_url;   // ws://…/frame; the http(s) base is derived from it
  std::string board;     // e.g. "esp32-p4" — the <board>/ dir on the hub
  std::string api_token;  // bearer for /api/v1; empty sends no auth header
  std::uint32_t poll_interval_ms = 30 * 60 * 1000;
  std::uint32_t first_poll_ms = 90 * 1000;
};

// Starts the assets task (idempotent). No-op when hub_url or board is empty.
void start(const Config& config);

// True while a bundle is being downloaded / written.
bool busy();

}  // namespace fz::assets
