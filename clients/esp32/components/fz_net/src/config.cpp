#include "fz/net/config.h"

#include <cstdint>
#include <cstring>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace fz::net {
namespace {

const char* const TAG = "fz_net";
const char* const kNamespace = "fz";

#ifdef CONFIG_FZ_WIFI_SSID
constexpr const char* kDefaultSsid = CONFIG_FZ_WIFI_SSID;
#else
constexpr const char* kDefaultSsid = "";
#endif
#ifdef CONFIG_FZ_WIFI_PASSWORD
constexpr const char* kDefaultPassword = CONFIG_FZ_WIFI_PASSWORD;
#else
constexpr const char* kDefaultPassword = "";
#endif
#ifdef CONFIG_FZ_HUB_URL
constexpr const char* kDefaultHubUrl = CONFIG_FZ_HUB_URL;
#else
constexpr const char* kDefaultHubUrl = "";
#endif
#ifdef CONFIG_FZ_FRAME_ID
constexpr const char* kDefaultFrameId = CONFIG_FZ_FRAME_ID;
#else
constexpr const char* kDefaultFrameId = "wand-7zoll-hochkant";
#endif
#ifdef CONFIG_FZ_NET_ENABLE
constexpr bool kDefaultNetEnabled = true;
#else
constexpr bool kDefaultNetEnabled = false;
#endif
#ifdef CONFIG_FZ_AUDIO_TOKEN
constexpr const char* kDefaultAudioToken = CONFIG_FZ_AUDIO_TOKEN;
#else
constexpr const char* kDefaultAudioToken = "";
#endif
#ifdef CONFIG_FZ_API_TOKEN
constexpr const char* kDefaultApiToken = CONFIG_FZ_API_TOKEN;
#else
constexpr const char* kDefaultApiToken = "";
#endif
#ifdef CONFIG_FZ_AUDIO_LISTEN_MS
constexpr int kDefaultAudioListenMs = CONFIG_FZ_AUDIO_LISTEN_MS;
#else
constexpr int kDefaultAudioListenMs = 8000;
#endif

std::string get_str(nvs_handle_t handle, const char* key, const char* fallback) {
  size_t size = 0;
  if (nvs_get_str(handle, key, nullptr, &size) != ESP_OK || size == 0) return fallback;
  std::string out(size, '\0');
  if (nvs_get_str(handle, key, out.data(), &size) != ESP_OK) return fallback;
  if (!out.empty() && out.back() == '\0') out.pop_back();
  return out;
}

}  // namespace

DeviceConfig load_config() {
  DeviceConfig config;
  config.wifi_ssid = kDefaultSsid;
  config.wifi_password = kDefaultPassword;
  config.hub_url = kDefaultHubUrl;
  config.frame_id = kDefaultFrameId;
  config.frame_token = "";
  config.audio_token = kDefaultAudioToken;
  config.api_token = kDefaultApiToken;
  config.audio_listen_ms = kDefaultAudioListenMs;
  config.net_enabled = kDefaultNetEnabled;

  nvs_handle_t handle = 0;
  esp_err_t err = nvs_open(kNamespace, NVS_READONLY, &handle);
  if (err != ESP_OK) {
    ESP_LOGI(TAG, "nvs: no saved settings (%s); using Kconfig defaults", esp_err_to_name(err));
    return config;
  }
  config.wifi_ssid = get_str(handle, "wifi_ssid", config.wifi_ssid.c_str());
  config.wifi_password = get_str(handle, "wifi_pass", config.wifi_password.c_str());
  config.hub_url = get_str(handle, "hub_url", config.hub_url.c_str());
  config.frame_id = get_str(handle, "frame_id", config.frame_id.c_str());
  config.frame_token = get_str(handle, "frame_tok", config.frame_token.c_str());
  config.audio_token = get_str(handle, "audio_tok", config.audio_token.c_str());
  config.api_token = get_str(handle, "api_tok", config.api_token.c_str());
  std::int32_t listen_ms = config.audio_listen_ms;
  if (nvs_get_i32(handle, "audio_ms", &listen_ms) == ESP_OK) config.audio_listen_ms = listen_ms;
  std::int32_t bright = config.brightness;
  if (nvs_get_i32(handle, "bright", &bright) == ESP_OK && bright >= 0 && bright <= 100) {
    config.brightness = bright;
  }
  std::uint8_t net = config.net_enabled ? 1 : 0;
  if (nvs_get_u8(handle, "net_en", &net) == ESP_OK) config.net_enabled = net != 0;
  nvs_close(handle);
  ESP_LOGI(TAG, "config: ssid=%s hub=%s frame=%s net=%s voice=%s",
           config.wifi_ssid.empty() ? "(none)" : config.wifi_ssid.c_str(),
           config.hub_url.empty() ? "(mdns)" : config.hub_url.c_str(), config.frame_id.c_str(),
           config.net_enabled ? "on" : "off", config.audio_token.empty() ? "off" : "on");
  return config;
}

bool save_config(const DeviceConfig& config) {
  nvs_handle_t handle = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
  bool ok = true;
  auto put = [&](const char* key, const std::string& value) {
    if (value.empty()) {
      nvs_erase_key(handle, key);
      return;
    }
    if (nvs_set_str(handle, key, value.c_str()) != ESP_OK) ok = false;
  };
  put("wifi_ssid", config.wifi_ssid);
  put("wifi_pass", config.wifi_password);
  put("hub_url", config.hub_url);
  put("frame_id", config.frame_id);
  put("frame_tok", config.frame_token);
  put("audio_tok", config.audio_token);
  put("api_tok", config.api_token);
  if (nvs_set_i32(handle, "audio_ms", config.audio_listen_ms) != ESP_OK) ok = false;
  if (nvs_set_i32(handle, "bright", config.brightness) != ESP_OK) ok = false;
  if (nvs_set_u8(handle, "net_en", config.net_enabled ? 1 : 0) != ESP_OK) ok = false;
  if (ok && nvs_commit(handle) != ESP_OK) ok = false;
  nvs_close(handle);
  return ok;
}

bool clear_wifi_config() {
  nvs_handle_t handle = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
  bool ok = true;
  for (const char* key : {"wifi_ssid", "wifi_pass", "hub_url"}) {
    if (nvs_erase_key(handle, key) != ESP_OK) ok = false;
  }
  if (ok && nvs_commit(handle) != ESP_OK) ok = false;
  nvs_close(handle);
  return ok;
}

}  // namespace fz::net
