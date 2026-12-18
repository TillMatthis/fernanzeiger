# fz_crash: uploads the core dump + last log lines to the hub after a crash (E6).
if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core esp_http_client espcoredump)
  return()
endif()

idf_component_register(
  SRCS src/crash.cpp
  INCLUDE_DIRS include
  REQUIRES fz_core esp_http_client espcoredump esp_timer
  PRIV_REQUIRES nvs_flash mbedtls
)
