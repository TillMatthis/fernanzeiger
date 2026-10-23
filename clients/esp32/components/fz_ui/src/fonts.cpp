#include "fz/ui/fonts.h"

#include <algorithm>

namespace fz::ui {

namespace {
// Glyphs kept per font. The panel uses a few dozen characters per size.
constexpr std::size_t kGlyphCache = 96;

// LVGL 9.2's stb_truetype reads past the end of Libre Franklin's GPOS table when it looks for
// pair kerning (and it looks even with kerning off). Renaming the table in our copy of the file
// hides it: glyphs and metrics are unchanged, only GPOS kerning is gone.
void hide_gpos(std::vector<std::uint8_t>& file) {
  if (file.size() < 12) return;
  std::size_t tables = static_cast<std::size_t>(file[4]) << 8 | file[5];
  for (std::size_t i = 0; i < tables && 12 + i * 16 + 4 <= file.size(); ++i) {
    std::uint8_t* tag = &file[12 + i * 16];
    if (tag[0] == 'G' && tag[1] == 'P' && tag[2] == 'O' && tag[3] == 'S') tag[0] = 'g';
  }
}

}  // namespace

Fonts::Fonts(std::vector<std::uint8_t> files[5]) {
  for (int i = 0; i < 5; ++i) {
    files_[i] = std::move(files[i]);
    hide_gpos(files_[i]);
  }
}

Fonts::~Fonts() {
  for (auto& entry : cache_) lv_tiny_ttf_destroy(entry.second);
}

bool Fonts::complete() const {
  return std::all_of(std::begin(files_), std::end(files_), [](const auto& f) { return !f.empty(); });
}

const lv_font_t* Fonts::get(theme::Face face, int px) {
  int index = static_cast<int>(face);
  px = std::max(1, px);
  auto key = std::make_pair(index, px);
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second;
  const std::vector<std::uint8_t>& file = files_[index];
  if (file.empty()) return nullptr;
  lv_font_t* font = lv_tiny_ttf_create_data_ex(file.data(), file.size(), px, LV_FONT_KERNING_NONE, kGlyphCache);
  if (font != nullptr) cache_[key] = font;
  return font;
}

}  // namespace fz::ui
