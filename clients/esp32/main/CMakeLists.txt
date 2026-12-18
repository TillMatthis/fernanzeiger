# Design assets the firmware carries until the hub sends its own.
# Fonts are baked LVGL bitmaps in fz_ui/generated (docs/esp32-memory-architecture.md); TTFs stay in
# design/fonts for the host and for regenerating bitmaps.
set(FZ_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(FZ_EMBED
  "${FZ_ROOT}/design/motion/assistant-motion.json"
  "${FZ_ROOT}/protocol/templates/wand-7zoll-hochkant.json")

# WHOLE_ARCHIVE: LVGL calls the allocator in lv_mem_psram.cpp, which nothing in main calls.
idf_component_register(
  SRCS main.cpp lv_mem_psram.cpp board_audio.cpp voice_task.cpp
  INCLUDE_DIRS "." "${FZ_ROOT}/clients/esp32/host/ui"
  REQUIRES esp32_p4_wifi6_touch_lcd_7b lvgl__lvgl fz_core fz_ui fz_lv fz_net fz_audio fz_ota fz_assets fz_crash
           nvs_flash esp_timer log heap
  EMBED_FILES ${FZ_EMBED}
  WHOLE_ARCHIVE)

idf_component_get_property(LVGL_LIB lvgl__lvgl COMPONENT_LIB)
target_compile_options(${LVGL_LIB} PRIVATE -DLV_LVGL_H_INCLUDE_SIMPLE)
