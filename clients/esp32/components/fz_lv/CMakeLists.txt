# fz_lv: the panel built from LVGL objects (docs/esp32-rendering.md). Like fz_ui it uses only LVGL,
# so the host build (../../host) compiles and tests it too.
if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core fz_ui lvgl__lvgl)
  return()
endif()

file(GLOB FZ_LV_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/src/*.cpp")

if(ESP_PLATFORM)
  idf_component_register(SRCS ${FZ_LV_SOURCES} INCLUDE_DIRS "include" REQUIRES fz_core fz_ui lvgl__lvgl)
else()
  add_library(fz_lv STATIC ${FZ_LV_SOURCES})
  target_include_directories(fz_lv PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
  target_link_libraries(fz_lv PUBLIC fz_ui)
endif()
