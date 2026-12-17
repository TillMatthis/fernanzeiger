# fz_assets: asset bundle updates from the hub into the `assets` SPIFFS partition (E6).
if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core nvs_flash esp_http_client wear_levelling)
  return()
endif()

idf_component_register(
  SRCS src/assets.cpp
  INCLUDE_DIRS include
  REQUIRES fz_core nvs_flash esp_http_client wear_levelling mbedtls esp_timer
  PRIV_REQUIRES esp_partition spi_flash
)
