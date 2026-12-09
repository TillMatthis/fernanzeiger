#include "fz/net/net.h"

#include <mutex>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "fz/hub_address.h"
#include "fz/net/discover.h"
#include "fz/net/wifi.h"

namespace fz::net {
namespace {

const char* const TAG = "fz_net";

struct State {
  DeviceConfig config;
  Phase phase = Phase::Idle;
  HubLink link;
  std::string hub_url;
  std::mutex mutex;
  std::deque<NetEvent> events;
  bool dial_requested = false;
  bool started = false;
};

State* g = nullptr;

void push(NetEvent e) {
  if (g == nullptr) return;
  std::lock_guard<std::mutex> lock(g->mutex);
  g->events.push_back(std::move(e));
}

void set_phase(Phase next) {
  if (g == nullptr) return;
  g->phase = next;
  push(NetEvent{NetEvent::Kind::Phase, next, {}});
}

std::string resolve_hub_url() {
  std::string manual = fz::hub::trim(g->config.hub_url);
  if (!manual.empty()) {
    if (!fz::hub::is_manual_url(manual)) {
      ESP_LOGW(TAG, "hub_url must be ws:// or wss://; ignoring %s", manual.c_str());
    } else {
      ESP_LOGI(TAG, "using configured hub %s (skipping mDNS)", manual.c_str());
      return manual;
    }
  }
  set_phase(Phase::Discovering);
  return discover_hub(5000);
}

void dial_url(const std::string& url) {
  if (url.empty()) {
    ESP_LOGW(TAG, "no hub url; staying on the demo template");
    set_phase(Phase::WifiFailed);
    return;
  }
  g->hub_url = url;
  set_phase(Phase::Dialing);
  esp_err_t err = g->link.dial(url);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "dial failed: %s", esp_err_to_name(err));
    set_phase(Phase::Disconnected);
  }
}

void drain_link() {
  for (HubLink::Heard& h : g->link.take()) {
    if (h.kind == HubLink::Heard::Kind::Opened) {
      set_phase(Phase::Connected);
      push(NetEvent{NetEvent::Kind::HubOpened, Phase::Connected, {}});
    } else if (h.kind == HubLink::Heard::Kind::Text) {
      push(NetEvent{NetEvent::Kind::HubText, Phase::Connected, std::move(h.text)});
    } else if (h.kind == HubLink::Heard::Kind::Binary) {
      push(NetEvent{NetEvent::Kind::HubBinary, Phase::Connected, {}, std::move(h.bytes)});
    } else {
      set_phase(Phase::Disconnected);
      push(NetEvent{NetEvent::Kind::HubClosed, Phase::Disconnected, {}});
    }
  }
}

void net_task(void*) {
  set_phase(Phase::WifiConnecting);
  esp_err_t err = ESP_OK;
  if (wifi_sta_up()) {
    ESP_LOGI(TAG, "Wi-Fi already up from early bring-up");
  } else {
    std::string ssid = g->config.wifi_ssid;
    std::string password = g->config.wifi_password;
    if (ssid.empty()) {
      // No stored credentials: Improv/BLE provisioning first, then persist and connect.
      err = wifi_prov_if_unconfigured(ssid, password, &ssid, &password);
      if (err == ESP_OK) {
        DeviceConfig updated = g->config;
        updated.wifi_ssid = ssid;
        updated.wifi_password = password;
        if (save_config(updated)) {
          ESP_LOGI(TAG, "provisioned credentials saved to NVS");
        } else {
          ESP_LOGW(TAG, "could not save provisioned credentials to NVS");
        }
      }
    }
    if (err == ESP_OK) {
      err = wifi_start_sta(ssid, password, 30000);
    }
  }
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Wi-Fi failed (%s); keeping the demo template", esp_err_to_name(err));
    set_phase(Phase::WifiFailed);
    vTaskDelete(nullptr);
    return;
  }
  WifiStatus st = wifi_status();
  ESP_LOGI(TAG, "Wi-Fi up %s rssi %d", st.ip.c_str(), st.rssi);
  sntp_start();

  std::string url = resolve_hub_url();
  if (!url.empty()) {
    dial_url(url);
  } else {
    ESP_LOGW(TAG, "no hub found; keeping the demo template (set Fernanzeiger > Hub URL or start the hub with mDNS)");
    set_phase(Phase::WifiFailed);
  }

  bool announced_time = false;
  for (;;) {
    drain_link();
    if (!announced_time && time_synced()) {
      announced_time = true;
      push(NetEvent{NetEvent::Kind::TimeSynced, g->phase, {}});
      ESP_LOGI(TAG, "time synced");
    }
    bool dial = false;
    {
      std::lock_guard<std::mutex> lock(g->mutex);
      dial = g->dial_requested;
      g->dial_requested = false;
    }
    if (dial && !g->hub_url.empty()) {
      ESP_LOGI(TAG, "redial %s", g->hub_url.c_str());
      dial_url(g->hub_url);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

}  // namespace

void start(const DeviceConfig& config) {
  if (g != nullptr) return;
  g = new State();
  g->config = config;
  if (!config.net_enabled) {
    ESP_LOGI(TAG, "networking off (FZ_NET_ENABLE / nvs net_en); demo template only");
    g->phase = Phase::Idle;
    return;
  }
  if (config.wifi_ssid.empty()) {
#if CONFIG_FZ_WIFI_PROV_ENABLE
    ESP_LOGI(TAG, "no Wi-Fi SSID; the net task will offer BLE provisioning (Improv) first");
#else
    ESP_LOGI(TAG, "no Wi-Fi SSID (menuconfig Fernanzeiger > WiFi SSID, or NVS fz/wifi_ssid); demo template only");
    g->phase = Phase::Idle;
    return;
#endif
  }
  g->started = true;
  // Core 0: plan docs/esp32-plan.md. Stack for Wi-Fi + mDNS + WS bookkeeping.
  xTaskCreatePinnedToCore(&net_task, "fz_net", 8 * 1024, nullptr, 5, nullptr, 0);
}

Phase phase() { return g == nullptr ? Phase::Idle : g->phase; }

std::optional<std::string> hub_url() {
  if (g == nullptr || g->hub_url.empty()) return std::nullopt;
  return g->hub_url;
}

std::deque<NetEvent> take_events() {
  if (g == nullptr) return {};
  std::lock_guard<std::mutex> lock(g->mutex);
  std::deque<NetEvent> out;
  out.swap(g->events);
  return out;
}

void send_text(const std::string& text) {
  if (g == nullptr) return;
  g->link.send(text);
}

void hang_up() {
  if (g == nullptr) return;
  g->link.hang_up();
}

void dial_now() {
  if (g == nullptr) return;
  std::lock_guard<std::mutex> lock(g->mutex);
  g->dial_requested = true;
}

}  // namespace fz::net
