// Improv-compatible Wi-Fi provisioning over BLE (esp_wifi_prov, E6): when no SSID is stored,
// the board advertises a BLE service and the provisioning app (e.g. ESP BLE Provisioning)
// sends the credentials. On success they are persisted to NVS (fz/wifi_ssid, fz/wifi_pass) so
// the next boot connects directly.
#include "fz/net/wifi.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "sdkconfig.h"
#include "wifi_provisioning/manager.h"
#include "wifi_provisioning/scheme_ble.h"

namespace fz::net {
namespace {

// IDF's wifi_provisioning component registers headers only when Wi-Fi runs on a co-processor
// (esp_wifi_remote: neither CONFIG_ESP_WIFI_ENABLED nor CONFIG_ESP_HOST_WIFI_ENABLED is set),
// so the wifi_prov_mgr_* implementation is not linked on this target.
#if CONFIG_FZ_WIFI_PROV_ENABLE && (CONFIG_ESP_WIFI_ENABLED || CONFIG_ESP_HOST_WIFI_ENABLED)
#define FZ_WIFI_PROV_IMPL 1
#else
#define FZ_WIFI_PROV_IMPL 0
#endif

const char* const TAG = "fz_prov";
#if FZ_WIFI_PROV_IMPL
constexpr EventBits_t kCredBit = BIT0;
constexpr EventBits_t kEndBit = BIT1;

EventGroupHandle_t s_events = nullptr;
wifi_sta_config_t s_creds{};
bool s_creds_ok = false;

void on_prov_event(void*, esp_event_base_t base, std::int32_t id, void* data) {
  if (base != WIFI_PROV_EVENT) return;
  if (id == WIFI_PROV_CRED_SUCCESS) {
    auto* cfg = static_cast<wifi_sta_config_t*>(data);
    s_creds = *cfg;
    s_creds_ok = true;
    xEventGroupSetBits(s_events, kCredBit);
    ESP_LOGI(TAG, "credentials received for SSID %.32s", reinterpret_cast<const char*>(s_creds.ssid));
  } else if (id == WIFI_PROV_END) {
    xEventGroupSetBits(s_events, kEndBit);
  }
}
#endif

}  // namespace

esp_err_t wifi_prov_if_unconfigured(const std::string& ssid, const std::string& password,
                                    std::string* out_ssid, std::string* out_password,
                                    std::int32_t timeout_ms) {
  if (!ssid.empty()) {  // already configured (Kconfig or NVS)
    if (out_ssid != nullptr) *out_ssid = ssid;
    if (out_password != nullptr) *out_password = password;
    return ESP_OK;
  }
#if !FZ_WIFI_PROV_IMPL
  ESP_LOGW(TAG, "BLE provisioning unavailable on hosted Wi-Fi target (wifi_provisioning is header-only)");
  return ESP_ERR_NOT_SUPPORTED;
#else
  ESP_LOGI(TAG, "no Wi-Fi credentials; starting BLE provisioning (service prefix \"%s\")",
           CONFIG_FZ_WIFI_PROV_PREFIX);
  esp_err_t err = ensure_netif();
  if (err != ESP_OK) return err;
  wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
  err = esp_wifi_init(&init_cfg);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

  s_events = xEventGroupCreate();
  s_creds_ok = false;
  err = esp_event_handler_register(WIFI_PROV_EVENT, ESP_EVENT_ANY_ID, &on_prov_event, nullptr);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

  wifi_prov_mgr_config_t mgr_cfg = {};
  mgr_cfg.scheme = wifi_prov_scheme_ble;
  mgr_cfg.app_event_handler = WIFI_PROV_EVENT_HANDLER_NONE;
  err = wifi_prov_mgr_init(mgr_cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "prov mgr init: %s", esp_err_to_name(err));
    return err;
  }

  // Service name: <prefix>-<last 6 of the MAC>, so several panels are distinguishable in the app.
  uint8_t mac[6] = {};
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  char service_name[32];
  std::snprintf(service_name, sizeof(service_name), "%s-%02x%02x%02x", CONFIG_FZ_WIFI_PROV_PREFIX,
                mac[3], mac[4], mac[5]);
  err = wifi_prov_mgr_start_provisioning(WIFI_PROV_SECURITY_1, nullptr, service_name, nullptr);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "prov start: %s", esp_err_to_name(err));
    wifi_prov_mgr_deinit();
    return err;
  }
  ESP_LOGI(TAG, "provisioning as \"%s\"; use the provisioning app (Improv/BLE)", service_name);

  EventBits_t bits = xEventGroupWaitBits(s_events, kCredBit | kEndBit, pdFALSE, pdFALSE,
                                         pdMS_TO_TICKS(timeout_ms));
  wifi_prov_mgr_deinit();
  if (!(bits & kCredBit) || !s_creds_ok) {
    ESP_LOGW(TAG, "provisioning did not deliver credentials");
    return ESP_ERR_TIMEOUT;
  }
  if (out_ssid != nullptr) {
    *out_ssid = reinterpret_cast<const char*>(s_creds.ssid);
    *out_password = reinterpret_cast<const char*>(s_creds.password);
  }
  return ESP_OK;
#endif
}

}  // namespace fz::net
