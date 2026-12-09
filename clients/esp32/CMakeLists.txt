# The ESP32 firmware. Build with ESP-IDF v5.5.5 for the ESP32-P4 (docs/esp32-board-7b.md):
#   idf.py set-target esp32p4 && idf.py build        (see "The firmware" in README.md)
# components/fz_core and components/fz_ui are the same sources the host build in host/ compiles.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The display freezes when ESP-IDF's PPA driver runs the adapter's rotation with the geometry that its
# "DIG-734" workaround gets wrong (docs/esp32-rendering.md, "The display freeze"). Refuse to build with
# an ESP-IDF that has not been patched, because the firmware then looks fine until it hangs.
set(FZ_PPA_SRM "$ENV{IDF_PATH}/components/esp_driver_ppa/src/ppa_srm.c")
if(EXISTS "${FZ_PPA_SRM}")
  file(READ "${FZ_PPA_SRM}" FZ_PPA_SRC)
  string(FIND "${FZ_PPA_SRC}" "ppa_ll_srm_bypass_mb_order(platform->hal.dev, true);" FZ_PPA_FIXED)
  if(FZ_PPA_FIXED EQUAL -1)
    message(FATAL_ERROR "ESP-IDF's PPA driver is not patched: the display would freeze in rotation. "
                        "Run patches/apply-idf-patches.sh (in clients/esp32) after sourcing export.sh.")
  endif()
endif()

# The code is C++17 without exceptions or RTTI (docs/esp32-plan.md); ESP-IDF 5.5 defaults to C++23.
idf_build_set_property(CXX_COMPILE_OPTIONS "-std=gnu++17" APPEND)

# sdkconfig.defaults only fills *missing* keys. An old sdkconfig keeps 32 KB DMA reserve and the
# board reboot-loops once Wi-Fi + MIPI share internal RAM (sdio_rx_get_buffer / mdns OOM).
set(FZ_SDKCONFIG "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
if(EXISTS "${FZ_SDKCONFIG}")
  file(STRINGS "${FZ_SDKCONFIG}" FZ_RESERVE_LINE REGEX "^CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=")
  if(FZ_RESERVE_LINE)
    string(REGEX REPLACE "^CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=" "" FZ_RESERVE_VAL "${FZ_RESERVE_LINE}")
    if(FZ_RESERVE_VAL LESS 131072)
      message(FATAL_ERROR
        "CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL is ${FZ_RESERVE_VAL} (need >= 131072 for C6 SDIO + panel).\n"
        "sdkconfig.defaults does not override an existing sdkconfig. On macOS:\n"
        "  sed -i '' 's/^CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=.*/CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=131072/' sdkconfig\n"
        "  sed -i '' 's/^CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=.*/CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=256/' sdkconfig\n"
        "  grep -q '^CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y' sdkconfig || echo 'CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y' >> sdkconfig\n"
        "Then: idf.py reconfigure build")
    endif()
  endif()
endif()

project(fernanzeiger VERSION 0.1.0)
