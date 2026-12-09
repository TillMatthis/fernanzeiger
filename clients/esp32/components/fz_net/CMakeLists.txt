# fz_net: Wi-Fi (C6 via esp_wifi_remote / esp-hosted), mDNS, WebSocket to the hub.
# ESP-IDF only. Portable address helpers live in fz_core (fz/hub_address.h).
# Managed-component names use `__` (see main/idf_component.yml).
if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core nvs_flash esp_wifi esp_event esp_netif espressif__mdns espressif__esp_wifi_prov
                                   espressif__esp_websocket_client esp_timer lwip)
  return()
endif()

idf_component_register(
  SRCS src/config.cpp src/wifi.cpp src/wifi_prov.cpp src/discover.cpp src/hub_link.cpp src/audio_link.cpp src/net.cpp
       src/mem_budget.cpp
  INCLUDE_DIRS include
  REQUIRES fz_core nvs_flash esp_wifi esp_event esp_netif espressif__mdns espressif__esp_wifi_prov
           espressif__esp_websocket_client esp_timer lwip heap)
