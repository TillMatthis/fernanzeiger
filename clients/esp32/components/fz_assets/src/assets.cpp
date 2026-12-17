#include "fz/assets.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/md.h"
#include "nvs_flash.h"
#include "wear_levelling.h"
#include "fz/hub_address.h"
#include "fz/json.h"
#include "fz/net/net.h"
#include "fz/net/wifi.h"
#include "fz/version.h"

namespace fz::assets {
namespace {

const char* const TAG = "fz_assets";

constexpr const char* kMountPoint = "/assets";
constexpr const char* kPartitionLabel = "assets";
constexpr const char* kNvsNamespace = "fz";
constexpr const char* kNvsVersionKey = "assets_ver";

Config g_cfg{};
volatile bool g_started = false;
volatile bool g_busy = false;
bool s_mounted = false;

std::string http_base(const std::string& ws_url) {
  fz::hub::ParsedUrl parsed;
  if (!fz::hub::parse_ws_url(ws_url, &parsed)) return {};
  std::string host = parsed.host;
  if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
  return std::string(parsed.tls ? "https://" : "http://") + host + ":" + std::to_string(parsed.port);
}

void set_auth(esp_http_client_handle_t client) {
  if (!g_cfg.api_token.empty()) {
    std::string auth = "Bearer " + g_cfg.api_token;
    esp_http_client_set_header(client, "Authorization", auth.c_str());
  }
}

// GETs `url` into `out` (small documents only: the asset manifest). False on any failure.
bool http_get_text(const std::string& url, std::string* out) {
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.timeout_ms = 10000;
  cfg.buffer_size = 1024;
  cfg.buffer_size_tx = 1024;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) return false;
  set_auth(client);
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
    if (out->size() > 64 * 1024) break;  // manifest only, never a file
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return true;
}

bool mount_spiffs() {
  if (s_mounted) return true;
  wl_handle_t wl = WL_INVALID_HANDLE;
  esp_vfs_spiffs_conf_t conf = {};
  conf.base_path = kMountPoint;
  conf.partition_label = kPartitionLabel;
  conf.max_files = 8;
  conf.format_if_mount_failed = true;
  esp_err_t err = esp_vfs_spiffs_register(&conf);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "spiffs mount (%s): %s", kPartitionLabel, esp_err_to_name(err));
    return false;
  }
  s_mounted = true;
  return true;
}

std::string stored_version() {
  nvs_handle_t nvs = 0;
  if (nvs_open(kNvsNamespace, NVS_READONLY, &nvs) != ESP_OK) return {};
  char buf[32] = {};
  std::size_t len = sizeof(buf);
  esp_err_t err = nvs_get_str(nvs, kNvsVersionKey, buf, &len);
  nvs_close(nvs);
  if (err != ESP_OK) return {};
  return std::string(buf);
}

bool store_version(const std::string& version) {
  nvs_handle_t nvs = 0;
  if (nvs_open(kNvsNamespace, NVS_READWRITE, &nvs) != ESP_OK) return false;
  esp_err_t err = nvs_set_str(nvs, kNvsVersionKey, version.c_str());
  if (err == ESP_OK) err = nvs_commit(nvs);
  nvs_close(nvs);
  return err == ESP_OK;
}

std::string hex(const unsigned char* digest, std::size_t len) {
  std::string out;
  out.reserve(len * 2);
  for (std::size_t i = 0; i < len; ++i) {
    char tmp[3];
    std::snprintf(tmp, sizeof(tmp), "%02x", digest[i]);
    out += tmp;
  }
  return out;
}

// Streams `url` into `<mount>/<name>`, verifying the SHA-256 against `expected_hex` while writing.
// On mismatch the partial file is removed and false is returned.
bool download_file(const std::string& url, const std::string& name, const std::string& expected_hex) {
  if (name.find('/') != std::string::npos || name.empty()) {
    ESP_LOGE(TAG, "bad asset name %s", name.c_str());
    return false;
  }
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.timeout_ms = 20000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 4096;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) return false;
  set_auth(client);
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
  const std::string path = std::string(kMountPoint) + "/" + name;
  FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) {
    ESP_LOGE(TAG, "cannot open %s", path.c_str());
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return false;
  }
  mbedtls_md_context_t md{};
  mbedtls_md_init(&md);
  mbedtls_md_setup(&md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(&md);
  char buf[4096];
  bool ok = true;
  for (;;) {
    int n = esp_http_client_read(client, buf, sizeof(buf));
    if (n < 0) {
      ESP_LOGE(TAG, "read error on %s", name.c_str());
      ok = false;
      break;
    }
    if (n == 0) break;
    if (std::fwrite(buf, 1, static_cast<std::size_t>(n), f) != static_cast<std::size_t>(n)) {
      ok = false;
      break;
    }
    mbedtls_md_update(&md, reinterpret_cast<const unsigned char*>(buf), static_cast<std::size_t>(n));
  }
  std::fclose(f);
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  unsigned char digest[32] = {};
  if (ok) mbedtls_md_finish(&md, digest);
  mbedtls_md_free(&md);
  if (!ok) {
    std::remove(path.c_str());
    return false;
  }
  if (!expected_hex.empty()) {
    const std::string actual = hex(digest, sizeof(digest));
    if (actual != expected_hex) {
      ESP_LOGE(TAG, "sha256 mismatch for %s: %s != %s", name.c_str(), actual.c_str(), expected_hex.c_str());
      std::remove(path.c_str());
      return false;
    }
  }
  return true;
}

void check_once() {
  auto ws = fz::net::hub_url();
  if (!ws) {
    ESP_LOGI(TAG, "no hub url yet; skip assets check");
    return;
  }
  std::string base = http_base(*ws);
  if (base.empty()) return;
  const std::string meta_url = base + "/api/v1/assets/" + g_cfg.board;
  std::string body;
  if (!http_get_text(meta_url, &body)) return;
  fz::json::ParseResult doc = fz::json::parse(body);
  if (!doc.ok || !doc.value.is_object()) {
    ESP_LOGW(TAG, "assets manifest does not read");
    return;
  }
  const fz::json::Value* version = doc.value.find("version");
  if (version == nullptr || !version->is_string()) return;
  const std::string remote = fz::to_std(version->as_string());
  const std::string current = stored_version();
  if (!fz::version_newer(remote, current)) {
    ESP_LOGI(TAG, "assets up to date (%s)", current.c_str());
    return;
  }
  const fz::json::Value* files = doc.value.find("files");
  if (files == nullptr || !files->is_array()) {
    ESP_LOGW(TAG, "manifest has no files array");
    return;
  }
  if (!mount_spiffs()) return;
  ESP_LOGI(TAG, "assets update: %s -> %s (%u files)", current.c_str(), remote.c_str(),
           static_cast<unsigned>(files->items().size()));
  g_busy = true;
  bool ok = true;
  for (const fz::json::Value& file : files->items()) {
    const fz::json::Value* name = file.find("name");
    const fz::json::Value* url = file.find("url");
    const fz::json::Value* sha = file.find("sha256");
    if (name == nullptr || !name->is_string() || url == nullptr || !url->is_string()) {
      ok = false;
      break;
    }
    const std::string fname = fz::to_std(name->as_string());
    const std::string furl = base + fz::to_std(url->as_string());
    const std::string fsha = (sha != nullptr && sha->is_string()) ? fz::to_std(sha->as_string()) : "";
    ESP_LOGI(TAG, "asset %s <- %s", fname.c_str(), furl.c_str());
    if (!download_file(furl, fname, fsha)) {
      ok = false;
      break;
    }
  }
  g_busy = false;
  if (ok && store_version(remote)) {
    ESP_LOGI(TAG, "assets now at %s", remote.c_str());
  } else if (ok) {
    ESP_LOGE(TAG, "files written but version not stored; will retry next poll");
  }
}

void assets_task(void*) {
  vTaskDelay(pdMS_TO_TICKS(g_cfg.first_poll_ms));
  for (;;) {
    if (fz::net::wifi_sta_up()) {
      check_once();
    } else {
      ESP_LOGI(TAG, "wifi down; skip assets check");
    }
    vTaskDelay(pdMS_TO_TICKS(g_cfg.poll_interval_ms));
  }
}

}  // namespace

void start(const Config& config) {
  if (g_started) return;
  if (config.hub_url.empty() || config.board.empty()) {
    ESP_LOGI(TAG, "hub_url/board empty; assets off");
    return;
  }
  g_cfg = config;
  if (g_cfg.poll_interval_ms < 60 * 1000) g_cfg.poll_interval_ms = 60 * 1000;
  if (xTaskCreatePinnedToCore(assets_task, "fz_assets", 8192, nullptr, 3, nullptr, 0) != pdPASS) {
    ESP_LOGE(TAG, "task create failed");
    return;
  }
  g_started = true;
  ESP_LOGI(TAG, "assets on: board=%s stored_version=%s", g_cfg.board.c_str(), stored_version().c_str());
}

bool busy() { return g_busy; }

}  // namespace fz::assets
