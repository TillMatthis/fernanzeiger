/* LVGL configuration of the host build: the tests, the screenshot tool and the simulator.
 * Everything not set here keeps LVGL's default (lv_conf_internal.h). The board build has its own
 * configuration through ESP-IDF. */
#ifndef LV_CONF_H
#define LV_CONF_H

/* 32 bit on the host so a frame is written to PNG as it is; the board decides its own depth. */
#define LV_COLOR_DEPTH 32

#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE

/* Fonts are the TrueType files of design/fonts, rendered at run time. */
#define LV_USE_TINY_TTF 1
#define LV_USE_SNAPSHOT 1  // the overview's page pictures (fz_lv)
#define LV_TINY_TTF_FILE_SUPPORT 0

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* The simulator window. Set by CMake when SDL2 is found. */
#ifndef FZ_LV_USE_SDL
#define FZ_LV_USE_SDL 0
#endif
#define LV_USE_SDL FZ_LV_USE_SDL
#define LV_SDL_INCLUDE_PATH <SDL2/SDL.h>
#define LV_SDL_RENDER_MODE LV_DISPLAY_RENDER_MODE_DIRECT
#define LV_SDL_BUF_COUNT 1
#define LV_SDL_FULLSCREEN 0
#define LV_SDL_DIRECT_EXIT 1

/* Not used: the panel draws itself. */
#define LV_USE_DEMO_WIDGETS 0
#define LV_BUILD_EXAMPLES 0

#endif
