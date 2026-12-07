# Host build of fz_core and its tests. No board needed.
#
#   cmake -S clients/esp32/host -B build/esp32-host
#   cmake --build build/esp32-host
#   ctest --test-dir build/esp32-host --output-on-failure
#
# -DFZ_SANITIZE=ON adds AddressSanitizer and UndefinedBehaviorSanitizer.
# -DFZ_UI=OFF leaves out LVGL and everything that draws (fz_ui, the image tests, the simulator).
cmake_minimum_required(VERSION 3.16)
project(fz_host LANGUAGES C CXX)

option(FZ_SANITIZE "Build with ASan and UBSan" OFF)
option(FZ_UI "Build fz_ui with LVGL, its image tests, fz_shots and the SDL simulator" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

if(FZ_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# LVGL is third-party C: it gets the sanitizers but not our warning flags.
if(FZ_UI)
  include(FetchContent)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(SDL2 QUIET IMPORTED_TARGET sdl2)
  endif()
  set(LV_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lvgl/lv_conf.h" CACHE STRING "" FORCE)
  set(LV_CONF_BUILD_DISABLE_EXAMPLES ON CACHE BOOL "" FORCE)
  set(LV_CONF_BUILD_DISABLE_DEMOS ON CACHE BOOL "" FORCE)
  set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)
  # Pinned. Set FETCHCONTENT_SOURCE_DIR_LVGL to use a checkout you already have.
  FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.2.2 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(lvgl)
  if(SDL2_FOUND)
    target_compile_definitions(lvgl PUBLIC FZ_LV_USE_SDL=1)
    target_link_libraries(lvgl PUBLIC PkgConfig::SDL2)
  endif()
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

get_filename_component(FZ_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/fz_core" fz_core)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/fz_audio" fz_audio)

file(GLOB FZ_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/tests/*.cpp")
add_executable(fz_tests ${FZ_TESTS})
target_link_libraries(fz_tests PRIVATE fz_core fz_audio)
target_include_directories(fz_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/third_party/doctest")
target_compile_definitions(fz_tests PRIVATE FZ_REPO_ROOT="${FZ_REPO_ROOT}")

enable_testing()
add_test(NAME fz_tests COMMAND fz_tests)

# End-to-end check against a real hub (see e2e/run.sh). Not a unit test: it needs the hub binary.
add_executable(fz_e2e "${CMAKE_CURRENT_LIST_DIR}/e2e/e2e_main.cpp")
target_link_libraries(fz_e2e PRIVATE fz_core)

# The panel drawn with LVGL: the image tests, the screenshot tool and the simulator.
if(FZ_UI)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/fz_ui" fz_ui)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/fz_lv" fz_lv)
  find_package(ZLIB REQUIRED)

  # Pictures of every scene for people to look at: fz_shots <out_dir>.
  add_executable(fz_shots "${CMAKE_CURRENT_LIST_DIR}/ui/shots_main.cpp")
  target_link_libraries(fz_shots PRIVATE fz_ui fz_lv ZLIB::ZLIB)
  target_compile_definitions(fz_shots PRIVATE FZ_REPO_ROOT="${FZ_REPO_ROOT}")

  # The frames of a short film of the panel, for the README: fz_reel <out_dir>.
  add_executable(fz_reel "${CMAKE_CURRENT_LIST_DIR}/ui/reel_main.cpp")
  target_link_libraries(fz_reel PRIVATE fz_ui fz_lv ZLIB::ZLIB)
  target_compile_definitions(fz_reel PRIVATE FZ_REPO_ROOT="${FZ_REPO_ROOT}")

  # Image tests: the panel rendered headless against pictures in ui/golden/.
  file(GLOB FZ_UI_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/ui/tests/*.cpp")
  add_executable(fz_ui_tests ${FZ_UI_TESTS})
  target_link_libraries(fz_ui_tests PRIVATE fz_ui fz_lv ZLIB::ZLIB)
  target_include_directories(fz_ui_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/third_party/doctest")
  target_compile_definitions(fz_ui_tests PRIVATE FZ_REPO_ROOT="${FZ_REPO_ROOT}")
  add_test(NAME fz_ui_tests COMMAND fz_ui_tests)

  # The panel in a window, against a real hub or the demo hub. Needs SDL2.
  if(SDL2_FOUND)
    find_package(Threads REQUIRED)
    add_executable(fz_sim "${CMAKE_CURRENT_LIST_DIR}/sim/sim_main.cpp")
    target_link_libraries(fz_sim PRIVATE fz_ui fz_lv ZLIB::ZLIB Threads::Threads)
    target_compile_definitions(fz_sim PRIVATE FZ_REPO_ROOT="${FZ_REPO_ROOT}")
  else()
    message(STATUS "SDL2 not found: fz_sim is not built")
  endif()
endif()
