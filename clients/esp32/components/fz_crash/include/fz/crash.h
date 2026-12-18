// Crash reports to the hub (E6). On boot, if the coredump partition holds a dump from a
// previous panic, fz_crash POSTs it — plus the last log lines from a ring buffer — to
// `POST /api/v1/frames/<frame_id>/crash` and erases the dump. ESP-IDF only.
#pragma once

#include <cstdint>
#include <string>

namespace fz::crash {

struct Config {
  std::string hub_url;    // ws://…/frame; the http(s) base is derived from it
  std::string frame_id; // used in the crash endpoint path
  std::string api_token; // bearer for /api/v1; empty sends no auth header
  std::string app_version;
};

// Installs the log ring buffer and starts the upload task (idempotent).
// No-op when hub_url or frame_id is empty.
void start(const Config& config);

}  // namespace fz::crash
