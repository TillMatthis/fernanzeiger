// OTA updates from the hub (E6, `ota` feature in hello). Polls `GET /api/v1/firmware/<board>`
// on the hub; when the hub's version is newer than the running one, streams the image into the
// other OTA slot, verifies it (esp_ota_end checks the embedded SHA-256), switches the boot
// partition and reboots. ESP-IDF only — the version comparison itself is fz/version.h (host-tested).
#pragma once

#include <cstdint>
#include <string>

namespace fz::ota {

struct Config {
  std::string hub_url;  // ws://…/frame; the http(s) base is derived from it
  std::string board;    // e.g. "esp32-p4" — the <board>.bin on the hub
  std::string api_token;  // bearer for /api/v1; empty sends no auth header
  std::string current_version;
  std::uint32_t poll_interval_ms = 30 * 60 * 1000;
  std::uint32_t first_poll_ms = 60 * 1000;
};

// Starts the OTA task (idempotent). No-op when hub_url or board is empty.
void start(const Config& config);

// True while an update is being downloaded / written.
bool busy();

}  // namespace fz::ota
