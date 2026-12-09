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

// Internal, shared with wifi_prov.cpp: netif + default event loop + STA netif, once.
esp_err_t ensure_netif();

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

// Improv-compatible BLE provisioning (esp_wifi_prov). When `ssid` is already set, returns it
// unchanged with ESP_OK. Otherwise advertises a BLE service until the provisioning app sends
// credentials or `timeout_ms` elapses; on success the credentials are in the out-params (and the
// caller persists them). ESP_ERR_NOT_SUPPORTED when FZ_WIFI_PROV_ENABLE is off.
esp_err_t wifi_prov_if_unconfigured(const std::string& ssid, const std::string& password,
                                    std::string* out_ssid, std::string* out_password,
                                    std::int32_t timeout_ms = 15 * 60 * 1000);

}  // namespace fz::net
