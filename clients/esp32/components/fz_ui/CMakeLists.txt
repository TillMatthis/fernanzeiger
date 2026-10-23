# fz_ui: the panel drawn with LVGL. Portable across the board and the host: it uses LVGL's draw
# API and nothing of ESP-IDF. The host build (../../host) links it against a fetched LVGL.
# ESP-IDF reads this file once in script mode to learn the requirements (the LVGL component of the
# registry is called lvgl__lvgl).
if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core lvgl__lvgl)
  return()
endif()

file(GLOB FZ_UI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/src/*.cpp")

if(ESP_PLATFORM)
  idf_component_register(SRCS ${FZ_UI_SOURCES} INCLUDE_DIRS "include" REQUIRES fz_core lvgl__lvgl)
else()
  add_library(fz_ui STATIC ${FZ_UI_SOURCES})
  target_include_directories(fz_ui PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
  target_link_libraries(fz_ui PUBLIC fz_core lvgl)
endif()
