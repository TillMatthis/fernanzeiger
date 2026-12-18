#include "fz/crash.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "esp_core_dump.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "fz/hub_address.h"
#include "fz/net/net.h"
#include "fz/net/wifi.h"

namespace fz::crash {
namespace {

const char* const TAG = "fz_crash";

constexpr int kLogLines = 24;
constexpr int kLogLineLen = 200;

Config g_cfg{};
volatile bool g_started = false;

// Ring buffer with the last log lines, filled by the vprintf hook below.
char g_log_ring[kLogLines][kLogLineLen];
int g_log_head = 0;   // next write position
int g_log_count = 0;  // total lines seen (capped at kLogLines)
portMUX_TYPE g_log_mux = portMUX_INITIALIZER_UNLOCKED;

std::string format_log_line(const char* fmt, va_list args) {
  char buf[kLogLineLen];
  std::vsnprintf(buf, sizeof(buf), fmt, args);
  return std::string(buf);
}

int vprintf_hook(const char* fmt, va_list args) {
  std::string line = format_log_line(fmt, args);
  portENTER_CRITICAL(&g_log_mux);
  std::strncpy(g_log_ring[g_log_head], line.c_str(), kLogLineLen - 1);
  g_log_ring[g_log_head][kLogLineLen - 1] = '\0';
  g_log_head = (g_log_head + 1) % kLogLines;
  if (g_log_count < kLogLines) ++g_log_count;
  portEXIT_CRITICAL(&g_log_mux);
  return vprintf(fmt, args);
}

std::string collect_logs() {
  std::string out;
  portENTER_CRITICAL(&g_log_mux);
  int start = (g_log_head - g_log_count + kLogLines) % kLogLines;
  for (int i = 0; i < g_log_count; ++i) {
    out += g_log_ring[(start + i) % kLogLines];
    out += '\n';
  }
  portEXIT_CRITICAL(&g_log_mux);
  return out;
}

std::string http_base(const std::string& ws_url) {
  fz::hub::ParsedUrl parsed;
  if (!fz::hub::parse_ws_url(ws_url, &parsed)) return {};
  std::string host = parsed.host;
  if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
  return std::string(parsed.tls ? "https://" : "http://") + host + ":" + std::to_string(parsed.port);
}

std::string b64_encode(const uint8_t* data, std::size_t len) {
  std::size_t out_len = 0;
  std::string out;
  out.resize(((len + 2) / 3) * 4 + 1);
  if (mbedtls_base64_encode(reinterpret_cast<unsigned char*>(out.data()), out.size(), &out_len, data, len) != 0)
    return {};
  out.resize(out_len);
  return out;
}

std::string json_escape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char tmp[8];
          std::snprintf(tmp, sizeof(tmp), "\\u%04x", c);
          out += tmp;
        } else {
          out += c;
        }
    }
  }
  return out;
}

// POSTs the crash report as JSON to the hub. Returns true when the hub accepted it (HTTP 200),
// so the local dump can be erased.
bool upload_crash(const uint8_t* dump, std::size_t dump_len) {
  auto ws = fz::net::hub_url();
  std::string base = ws ? http_base(*ws) : http_base(g_cfg.hub_url);
  if (base.empty()) {
    ESP_LOGW(TAG, "no hub url; keeping crash dump for next boot");
    return false;
  }
  const std::string url = base + "/api/v1/frames/" + g_cfg.frame_id + "/crash";
  const std::string body = std::string("{\"app_version\":\"") + json_escape(g_cfg.app_version) +
                           "\",\"logs\":\"" + json_escape(collect_logs()) +
                           "\",\"coredump_b64\":\"" + b64_encode(dump, dump_len) + "\"}";
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.method = HTTP_METHOD_POST;
  cfg.timeout_ms = 20000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 16384;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) return false;
  esp_http_client_set_header(client, "Content-Type", "application/json");
  if (!g_cfg.api_token.empty()) {
    std::string auth = "Bearer " + g_cfg.api_token;
    esp_http_client_set_header(client, "Authorization", auth.c_str());
  }
  esp_err_t err = esp_http_client_set_post_field(client, body.c_str(), static_cast<int>(body.size()));
  if (err == ESP_OK) err = esp_http_client_perform(client);
  int status = esp_http_client_get_status_code(client);
  esp_http_client_cleanup(client);
  if (err != ESP_OK || status != 200) {
    ESP_LOGW(TAG, "crash upload failed (HTTP %d); keeping dump", status);
    return false;
  }
  ESP_LOGI(TAG, "crash report uploaded (%u bytes dump)", static_cast<unsigned>(dump_len));
  return true;
}

void crash_task(void*) {
  // Wait for Wi-Fi so the upload can go out.
  for (int i = 0; i < 120 && !fz::net::wifi_sta_up(); ++i) vTaskDelay(pdMS_TO_TICKS(1000));
  void* dump_addr = nullptr;
  std::size_t dump_size = 0;
  if (esp_core_dump_image_get(&dump_addr, &dump_size) == ESP_OK && dump_size > 0) {
    ESP_LOGI(TAG, "found coredump (%u bytes), uploading", static_cast<unsigned>(dump_size));
    if (upload_crash(static_cast<const uint8_t*>(dump_addr), dump_size)) {
      esp_core_dump_image_erase();
      ESP_LOGI(TAG, "coredump erased after upload");
    }
  } else {
    ESP_LOGI(TAG, "no coredump pending");
  }
  vTaskDelete(nullptr);
}

}  // namespace

void start(const Config& config) {
  if (g_started) return;
  if (config.hub_url.empty() && !fz::net::hub_url().has_value()) {
    // hub_url may be discovered later via mDNS; still start, the task re-reads it.
  }
  if (config.frame_id.empty()) {
    ESP_LOGI(TAG, "frame_id empty; crash upload off");
    return;
  }
  g_cfg = config;
  esp_log_set_vprintf(vprintf_hook);
  if (xTaskCreatePinnedToCore(crash_task, "fz_crash", 8192, nullptr, 3, nullptr, 0) != pdPASS) {
    ESP_LOGE(TAG, "task create failed");
    return;
  }
  g_started = true;
  ESP_LOGI(TAG, "crash upload on: frame_id=%s", g_cfg.frame_id.c_str());
}

}  // namespace fz::crash
