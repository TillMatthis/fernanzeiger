#include "fz/net/wifi.h"

#include <cstring>
#include <ctime>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

namespace fz::net {
namespace {

const char* const TAG = "fz_wifi";
constexpr int kConnectedBit = BIT0;
constexpr int kFailBit = BIT1;

EventGroupHandle_t s_events = nullptr;
int s_retries = 0;
constexpr int kMaxRetries = 8;
WifiStatus s_status;

void on_wifi(void*, esp_event_base_t base, std::int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    s_status.connected = false;
    s_status.ip.clear();
    if (s_retries < kMaxRetries) {
      esp_wifi_connect();
      ++s_retries;
      ESP_LOGI(TAG, "retry %d/%d", s_retries, kMaxRetries);
    } else if (s_events != nullptr) {
      xEventGroupSetBits(s_events, kFailBit);
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    auto* event = static_cast<ip_event_got_ip_t*>(data);
    char buf[16];
    esp_ip4addr_ntoa(&event->ip_info.ip, buf, sizeof(buf));
    s_status.connected = true;
    s_status.ip = buf;
    wifi_ap_record_t ap{};
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) s_status.rssi = ap.rssi;
    s_retries = 0;
    ESP_LOGI(TAG, "got ip %s rssi %d", s_status.ip.c_str(), s_status.rssi);
    if (s_events != nullptr) xEventGroupSetBits(s_events, kConnectedBit);
  }
}

}  // namespace

bool s_netif_ready = false;

esp_err_t ensure_netif() {
  if (s_netif_ready) return ESP_OK;
  esp_err_t err = esp_netif_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
  err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
  if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") == nullptr) {
    esp_netif_create_default_wifi_sta();
  }
  s_netif_ready = true;
  return ESP_OK;
}

namespace {

esp_err_t wifi_start_sta(const std::string& ssid, const std::string& password, std::int32_t timeout_ms) {
  if (ssid.empty()) return ESP_ERR_INVALID_ARG;
  esp_err_t err = ensure_netif();
  if (err != ESP_OK) return err;

  if (s_events == nullptr) s_events = xEventGroupCreate();
  xEventGroupClearBits(s_events, kConnectedBit | kFailBit);
  s_retries = 0;
  s_status = WifiStatus{};

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  err = esp_wifi_init(&cfg);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

  err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi, nullptr);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
  err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi, nullptr);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

  wifi_config_t wifi_config = {};
  std::strncpy(reinterpret_cast<char*>(wifi_config.sta.ssid), ssid.c_str(), sizeof(wifi_config.sta.ssid) - 1);
  std::strncpy(reinterpret_cast<char*>(wifi_config.sta.password), password.c_str(),
               sizeof(wifi_config.sta.password) - 1);
  wifi_config.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;

  err = esp_wifi_set_mode(WIFI_MODE_STA);
  if (err != ESP_OK) return err;
  err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
  if (err != ESP_OK) return err;
  err = esp_wifi_start();
  if (err != ESP_OK) return err;
  ESP_LOGI(TAG, "connecting to %s", ssid.c_str());

  EventBits_t bits = xEventGroupWaitBits(s_events, kConnectedBit | kFailBit, pdFALSE, pdFALSE,
                                         pdMS_TO_TICKS(timeout_ms > 0 ? timeout_ms : 30000));
  if (bits & kConnectedBit) return ESP_OK;
  if (bits & kFailBit) return ESP_FAIL;
  return ESP_ERR_TIMEOUT;
}

WifiStatus wifi_status() { return s_status; }

bool wifi_sta_up() { return s_status.connected; }

void sntp_start() {
  if (esp_sntp_enabled()) return;
  ESP_LOGI(TAG, "sntp start");
  esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
  esp_sntp_setservername(0, "pool.ntp.org");
  esp_sntp_init();
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
}

bool time_synced() {
  std::time_t now = std::time(nullptr);
  std::tm tm{};
  gmtime_r(&now, &tm);
  return tm.tm_year + 1900 >= 2024;
}

}  // namespace

}  // namespace fz::net
