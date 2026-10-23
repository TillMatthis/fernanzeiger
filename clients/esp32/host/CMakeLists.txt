# Host build of fz_core and its tests. No board needed.
#
#   cmake -S clients/esp32/host -B build/esp32-host
#   cmake --build build/esp32-host
#   ctest --test-dir build/esp32-host --output-on-failure
#
# -DFZ_SANITIZE=ON adds AddressSanitizer and UndefinedBehaviorSanitizer.
cmake_minimum_required(VERSION 3.16)
project(fz_host LANGUAGES CXX)

option(FZ_SANITIZE "Build with ASan and UBSan" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
if(FZ_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

get_filename_component(FZ_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/fz_core" fz_core)

file(GLOB FZ_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/tests/*.cpp")
add_executable(fz_tests ${FZ_TESTS})
target_link_libraries(fz_tests PRIVATE fz_core)
target_include_directories(fz_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/third_party/doctest")
target_compile_definitions(fz_tests PRIVATE FZ_REPO_ROOT="${FZ_REPO_ROOT}")

enable_testing()
add_test(NAME fz_tests COMMAND fz_tests)

# End-to-end check against a real hub (see e2e/run.sh). Not a unit test: it needs the hub binary.
add_executable(fz_e2e "${CMAKE_CURRENT_LIST_DIR}/e2e/e2e_main.cpp")
target_link_libraries(fz_e2e PRIVATE fz_core)
