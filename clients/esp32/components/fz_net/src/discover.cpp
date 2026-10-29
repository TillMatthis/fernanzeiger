#include "fz/net/discover.h"

#include <cstring>

#include "esp_log.h"
#include "fz/hub_address.h"
#include "fz/net/mem_budget.h"
#include "mdns.h"

namespace fz::net {
namespace {

const char* const TAG = "fz_mdns";

std::string path_from_txt(const mdns_result_t* result) {
  for (std::size_t i = 0; i < result->txt_count; ++i) {
    if (result->txt[i].key != nullptr && std::strcmp(result->txt[i].key, "path") == 0 &&
        result->txt[i].value != nullptr) {
      return result->txt[i].value;
    }
  }
  return fz::hub::kDefaultPath;
}

std::string url_from_result(const mdns_result_t* result) {
  if (result == nullptr) return {};
  std::string path = path_from_txt(result);
  int port = result->port > 0 ? result->port : fz::hub::kDefaultPort;

  // Prefer IPv4 on the LAN; IPv6 link-local is awkward without a zone id on the board.
  for (mdns_ip_addr_t* a = result->addr; a != nullptr; a = a->next) {
    if (a->addr.type == ESP_IPADDR_TYPE_V4) {
      char buf[16];
      esp_ip4addr_ntoa(&a->addr.u_addr.ip4, buf, sizeof(buf));
      return fz::hub::websocket_url(buf, port, path);
    }
  }
  if (result->hostname != nullptr && result->hostname[0] != '\0') {
    std::string host = result->hostname;
    if (host.find(".local") == std::string::npos) host += ".local";
    return fz::hub::websocket_url(host, port, path);
  }
  return {};
}

}  // namespace

std::string discover_hub(std::int32_t timeout_ms) {
  if (!mem_allows_mdns()) {
    mem_log("mdns-skip");
    ESP_LOGW(TAG,
             "skipping mDNS: below Phase E floor — set Fernanzeiger > Hub URL "
             "(ws://…/frame) to join the hub without discovery");
    return {};
  }

  esp_err_t err = mdns_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    ESP_LOGE(TAG, "mdns_init: %s", esp_err_to_name(err));
    return {};
  }

  // Tear down mDNS when we leave: its RX path keeps allocating small internal buffers and fights
  // the C6 SDIO DMA pool once the panel is up (mdns_networking: Cannot allocate memory).
  auto finish = [](std::string url) {
    mdns_free();
    return url;
  };

  mdns_result_t* results = nullptr;
  err = mdns_query_ptr("_fernanzeiger", "_tcp", timeout_ms > 0 ? timeout_ms : 5000, 8, &results);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "query failed: %s", esp_err_to_name(err));
    return finish({});
  }
  if (results == nullptr) {
    ESP_LOGW(TAG, "no _fernanzeiger._tcp on the LAN");
    return finish({});
  }

  std::string url;
  for (mdns_result_t* r = results; r != nullptr; r = r->next) {
    url = url_from_result(r);
    if (!url.empty()) {
      ESP_LOGI(TAG, "found hub at %s", url.c_str());
      break;
    }
  }
  mdns_query_results_free(results);
  return finish(std::move(url));
}

}  // namespace fz::net
