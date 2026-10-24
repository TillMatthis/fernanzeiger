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

project(fernanzeiger)
