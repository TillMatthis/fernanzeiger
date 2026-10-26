# The design files and the template the firmware carries until the hub sends its own.
set(FZ_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(FZ_EMBED
  "${FZ_ROOT}/design/fonts/gravitas-one/GravitasOne-Regular.ttf"
  "${FZ_ROOT}/design/fonts/libre-franklin/LibreFranklin-Regular.ttf"
  "${FZ_ROOT}/design/fonts/libre-franklin/LibreFranklin-SemiBold.ttf"
  "${FZ_ROOT}/design/fonts/libre-franklin/LibreFranklin-Bold.ttf"
  "${FZ_ROOT}/design/fonts/source-code-pro/SourceCodePro-Bold.ttf"
  "${FZ_ROOT}/design/motion/assistant-motion.json"
  "${FZ_ROOT}/protocol/templates/wand-7zoll-hochkant.json")

# WHOLE_ARCHIVE: LVGL calls the allocator in lv_mem_psram.cpp, which nothing in main calls.
idf_component_register(
  SRCS main.cpp lv_mem_psram.cpp
  INCLUDE_DIRS "." "${FZ_ROOT}/clients/esp32/host/ui"
  REQUIRES esp32_p4_wifi6_touch_lcd_7b lvgl__lvgl fz_core fz_ui fz_lv fz_net nvs_flash esp_timer log heap
  EMBED_FILES ${FZ_EMBED}
  WHOLE_ARCHIVE)

idf_component_get_property(LVGL_LIB lvgl__lvgl COMPONENT_LIB)
target_compile_options(${LVGL_LIB} PRIVATE -DLV_LVGL_H_INCLUDE_SIMPLE)
