// The five faces of design/tokens.json as LVGL fonts, rendered from their TrueType files at run
// time (tiny_ttf), so a font change is an asset change and not a firmware one. One LVGL font per
// face and pixel size, made on first use and kept.
#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "fz/theme.h"
#include "fz/ui/lvgl_private.h"

namespace fz::ui {

class Fonts {
 public:
  // The file contents for each face, in the order of theme::Face. They stay owned here.
  explicit Fonts(std::vector<std::uint8_t> files[5]);
  ~Fonts();
  Fonts(const Fonts&) = delete;
  Fonts& operator=(const Fonts&) = delete;

  // The face at `px` pixels (at least 1). Null when the face has no file.
  const lv_font_t* get(theme::Face face, int px);
  bool complete() const;
  // Create the type-scale faces and pull digits / clock glyphs into the tiny_ttf cache (PSRAM
  // bitmaps) so the first page and overview do not allocate font-cache locks under load.
  void prewarm(const theme::TypeScale& type);

 private:
  std::vector<std::uint8_t> files_[5];
  std::map<std::pair<int, int>, lv_font_t*> cache_;
};

}  // namespace fz::ui
