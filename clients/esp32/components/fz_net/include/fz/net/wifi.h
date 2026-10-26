// Station Wi-Fi on the P4 through the C6 (esp_wifi_remote / esp-hosted). Same esp_wifi API as a
// chip with a radio once those components are linked.
#pragma once

#include <cstdint>
#include <string>

#include "esp_err.h"

namespace fz::net {

struct WifiStatus {
  bool connected = false;
  std::string ip;
  int rssi = 0;
};

// Starts netif, the event loop and STA. Blocks until connected or `timeout_ms` elapses.
// ESP_OK on IP, ESP_ERR_TIMEOUT on give-up, other errors from the stack.
// Call this *before* the MIPI display when possible: esp-hosted SDIO needs DMA-capable internal
// RAM that the panel otherwise spends first.
esp_err_t wifi_start_sta(const std::string& ssid, const std::string& password, std::int32_t timeout_ms = 30000);

WifiStatus wifi_status();

// True after a successful wifi_start_sta (got an IP). The net task skips a second bring-up then.
bool wifi_sta_up();

// Starts SNTP (pool.ntp.org) once. Safe to call more than once.
void sntp_start();

// True once the system clock looks set (year >= 2024).
bool time_synced();

}  // namespace fz::net
