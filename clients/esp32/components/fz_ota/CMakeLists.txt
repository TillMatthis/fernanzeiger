# fz_ota: polls the hub's /api/v1/firmware/<board> and flashes the other OTA slot when the
# hub's version is newer (E6). ESP-IDF only.
if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core fz_net esp_http_client app_update)
  return()
endif()

idf_component_register(
  SRCS src/ota.cpp
  INCLUDE_DIRS include
  REQUIRES fz_core fz_net esp_http_client app_update esp_timer log)
