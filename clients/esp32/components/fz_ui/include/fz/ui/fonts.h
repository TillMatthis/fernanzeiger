// The five faces of design/tokens.json as LVGL fonts.
//
// On ESP: flash-const bitmap fonts baked at build time from design/fonts (see
// docs/esp32-memory-architecture.md). No runtime tiny_ttf.
// On host: TrueType via tiny_ttf so look tests can iterate without regenerating bitmaps.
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
  // The file contents for each face, in the order of theme::Face. Used on the host (tiny_ttf).
  // On ESP the buffers are ignored; bitmaps are linked in.
  explicit Fonts(std::vector<std::uint8_t> files[5]);
  ~Fonts();
  Fonts(const Fonts&) = delete;
  Fonts& operator=(const Fonts&) = delete;

  // The face at `px` pixels (at least 1). On ESP, snaps to the nearest baked size.
  // Null when the face has no file (host) or no table entry (ESP).
  const lv_font_t* get(theme::Face face, int px);
  bool complete() const;
  // Host: create type-scale faces and pull common glyphs into the tiny_ttf cache.
  // ESP: no-op (bitmaps are already in flash).
  void prewarm(const theme::TypeScale& type);

 private:
#if !defined(ESP_PLATFORM)
  std::vector<std::uint8_t> files_[5];
  std::map<std::pair<int, int>, lv_font_t*> cache_;
#endif
};

}  // namespace fz::ui
