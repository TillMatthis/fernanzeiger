// LVGL with the functions fz_ui calls that newer LVGL keeps in private headers (lv_text_get_width,
// lv_image_cache_drop). The host build pins LVGL 9.2.2, which has them in the public ones; the
// board runs the registry's 9.5.0.
#pragma once

#include <cstdint>

#include "lvgl.h"

#if defined(__has_include)
#if __has_include("src/lvgl_private.h")
#include "src/lvgl_private.h"
#endif
#endif

namespace fz::ui {

// The width in px of `length` bytes of UTF-8 `text`, with `letter_space` px between letters. LVGL 9.3
// replaced the last argument of lv_text_get_width by a struct of text attributes.
inline std::int32_t text_width(const char* text, std::uint32_t length, const lv_font_t* font, std::int32_t letter_space) {
#if LVGL_VERSION_MAJOR > 9 || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
  lv_text_attributes_t attributes;
  lv_text_attributes_init(&attributes);
  attributes.letter_space = letter_space;
  return lv_text_get_width(text, length, font, &attributes);
#else
  return lv_text_get_width(text, length, font, letter_space);
#endif
}

}  // namespace fz::ui
