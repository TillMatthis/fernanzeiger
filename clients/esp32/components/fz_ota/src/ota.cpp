#include "fz/ota.h"

#include <cstring>
#include <string>

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fz/hub_address.h"
#include "fz/json.h"
#include "fz/net/net.h"
#include "fz/net/wifi.h"
#include "fz/version.h"

namespace fz::ota {
namespace {

const char* const TAG = "fz_ota";

Config g_cfg{};
volatile bool g_started = false;
volatile bool g_busy = false;

std::string http_base(const std::string& ws_url) {
  fz::hub::ParsedUrl parsed;
  if (!fz::hub::parse_ws_url(ws_url, &parsed)) return {};
  std::string host = parsed.host;
  if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
  return std::string(parsed.tls ? "https://" : "http://") + host + ":" + std::to_string(parsed.port);
}

// GETs `url` into `out` (small documents only: the firmware metadata). False on any failure.
bool http_get_text(const std::string& url, std::string* out) {
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.timeout_ms = 10000;
  cfg.buffer_size = 1024;
  cfg.buffer_size_tx = 1024;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) return false;
  if (!g_cfg.api_token.empty()) {
    std::string auth = "Bearer " + g_cfg.api_token;
    esp_http_client_set_header(client, "Authorization", auth.c_str());
  }
  esp_err_t err = esp_http_client_open(client, 0);
  if (err != ESP_OK) {
    esp_http_client_cleanup(client);
    return false;
  }
  int status = esp_http_client_fetch_headers(client);
  if (status != 200) {
    ESP_LOGW(TAG, "GET %s -> HTTP %d", url.c_str(), status);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return false;
  }
  out->clear();
  char buf[1024];
  for (;;) {
    int n = esp_http_client_read(client, buf, sizeof(buf));
    if (n < 0) {
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      return false;
    }
    if (n == 0) break;
    out->append(buf, static_cast<std::size_t>(n));
    if (out->size() > 64 * 1024) break;  // metadata only, never an image
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return true;
}

// Streams `url` into the OTA partition. False on any failure; the slot is left invalid, so the
// current app keeps booting.
bool download_and_flash(const std::string& url) {
  const esp_partition_t* update = esp_ota_get_next_update_partition(nullptr);
  if (update == nullptr) {
    ESP_LOGE(TAG, "no OTA slot (single-factory partition table?)");
    return false;
  }
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 4096;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) return false;
  if (!g_cfg.api_token.empty()) {
    std::string auth = "Bearer " + g_cfg.api_token;
    esp_http_client_set_header(client, "Authorization", auth.c_str());
  }
  if (esp_http_client_open(client, 0) != ESP_OK) {
    esp_http_client_cleanup(client);
    return false;
  }
  if (esp_http_client_fetch_headers(client) != 200) {
    ESP_LOGE(TAG, "GET %s: bad status", url.c_str());
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return false;
  }
  esp_ota_handle_t handle = 0;
  esp_err_t err = esp_ota_begin(update, OTA_SIZE_UNKNOWN, &handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_begin: %s", esp_err_to_name(err));
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return false;
  }
  char buf[4096];
  std::size_t total = 0;
  bool ok = true;
  for (;;) {
    int n = esp_http_client_read(client, buf, sizeof(buf));
    if (n < 0) {
      ESP_LOGE(TAG, "read error after %u bytes", static_cast<unsigned>(total));
      ok = false;
      break;
    }
    if (n == 0) break;
    if (esp_ota_write(handle, buf, static_cast<std::size_t>(n)) != ESP_OK) {
      ESP_LOGE(TAG, "esp_ota_write failed after %u bytes", static_cast<unsigned>(total));
      ok = false;
      break;
    }
    total += static_cast<std::size_t>(n);
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  if (ok) err = esp_ota_end(handle);
  else {
    esp_ota_abort(handle);
    err = ESP_FAIL;
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_end: %s (%u bytes written)", esp_err_to_name(err), static_cast<unsigned>(total));
    return false;
  }
  if (esp_ota_set_boot_partition(update) != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_set_boot_partition failed");
    return false;
  }
  ESP_LOGI(TAG, "flashed %u bytes to %s; rebooting", static_cast<unsigned>(total), update->label);
  return true;
}

void check_once() {
  auto ws = fz::net::hub_url();
  if (!ws) {
    ESP_LOGI(TAG, "no hub url yet; skip OTA check");
    return;
  }
  std::string base = http_base(*ws);
  if (base.empty()) return;
  const std::string meta_url = base + "/api/v1/firmware/" + g_cfg.board;
  std::string body;
  if (!http_get_text(meta_url, &body)) return;
  fz::json::ParseResult doc = fz::json::parse(body);
  if (!doc.ok || !doc.value.is_object()) {
    ESP_LOGW(TAG, "firmware meta does not read");
    return;
  }
  const fz::json::Value* version = doc.value.find("version");
  if (version == nullptr || !version->is_string()) return;
  const std::string remote = fz::to_std(version->as_string());
  if (!fz::version_newer(remote, g_cfg.current_version)) {
    ESP_LOGI(TAG, "firmware up to date (%s)", g_cfg.current_version.c_str());
    return;
  }
  ESP_LOGI(TAG, "update available: %s -> %s", g_cfg.current_version.c_str(), remote.c_str());
  g_busy = true;
  const std::string bin_url = base + "/api/v1/firmware/" + g_cfg.board + "/bin";
  if (download_and_flash(bin_url)) {
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
  }
  g_busy = false;
}

void ota_task(void*) {
  vTaskDelay(pdMS_TO_TICKS(g_cfg.first_poll_ms));
  for (;;) {
    if (fz::net::wifi_sta_up()) {
      check_once();
    } else {
      ESP_LOGI(TAG, "wifi down; skip OTA check");
    }
    vTaskDelay(pdMS_TO_TICKS(g_cfg.poll_interval_ms));
  }
}

}  // namespace

void start(const Config& config) {
  if (g_started) return;
  if (config.board.empty()) {
    ESP_LOGI(TAG, "board empty; OTA off");
    return;
  }
  g_cfg = config;
  if (g_cfg.poll_interval_ms < 60 * 1000) g_cfg.poll_interval_ms = 60 * 1000;
  if (xTaskCreatePinnedToCore(ota_task, "fz_ota", 8192, nullptr, 3, nullptr, 0) != pdPASS) {
    ESP_LOGE(TAG, "task create failed");
    return;
  }
  g_started = true;
  ESP_LOGI(TAG, "OTA on: board=%s version=%s", g_cfg.board.c_str(), g_cfg.current_version.c_str());
}

bool busy() { return g_busy; }

}  // namespace fz::ota
