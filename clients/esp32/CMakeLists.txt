# The ESP32 firmware. Build with ESP-IDF v5.5.5 for the ESP32-P4 (docs/esp32-board-7b.md):
#   idf.py set-target esp32p4 && idf.py build        (see "The firmware" in README.md)
# components/fz_core and components/fz_ui are the same sources the host build in host/ compiles.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The code is C++17 without exceptions or RTTI (docs/esp32-plan.md); ESP-IDF 5.5 defaults to C++23.
idf_build_set_property(CXX_COMPILE_OPTIONS "-std=gnu++17" APPEND)

project(fernanzeiger)
