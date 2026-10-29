#include "fz/ui/fonts.h"

#include "fz/ui/lvgl_private.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(ESP_PLATFORM)
#include "fz_bitmap_fonts.h"
#endif

namespace fz::ui {

#if defined(ESP_PLATFORM)

Fonts::Fonts(std::vector<std::uint8_t> files[5]) {
  // Bitmaps are linked from generated/; TTF files are no longer embedded on ESP.
  (void)files;
}

Fonts::~Fonts() = default;

bool Fonts::complete() const { return true; }

const lv_font_t* Fonts::get(theme::Face face, int px) {
  return fz_bitmap_font_get(static_cast<int>(face), std::max(1, px));
}

void Fonts::prewarm(const theme::TypeScale&) {
  // Flash bitmaps need no cache fill.
}

#else

namespace {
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

void Fonts::prewarm(const theme::TypeScale& type) {
  static constexpr const char* kDigits = "0123456789:.,-+/%\xC2\xB0";
  static constexpr const char* kText =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
      "\xC3\x84\xC3\x96\xC3\x9C\xC3\xA4\xC3\xB6\xC3\xBC\xC3\x9F ";
  auto warm = [&](theme::Face face, float size, const char* sample) {
    int px = std::max(1, static_cast<int>(std::lround(size)));
    const lv_font_t* font = get(face, px);
    if (font == nullptr || sample == nullptr) return;
    (void)text_width(sample, static_cast<std::uint32_t>(std::strlen(sample)), font, 0);
  };
  warm(theme::Face::Display, type.clock, kDigits);
  warm(theme::Face::Display, type.clock_night, kDigits);
  warm(theme::Face::Display, type.clock_l, kDigits);
  warm(theme::Face::Mono, type.clock_m, kDigits);
  warm(theme::Face::Display, type.title, kText);
  warm(theme::Face::Regular, type.body, kText);
  warm(theme::Face::Regular, type.value, kDigits);
  warm(theme::Face::Semi, type.name, kText);
  warm(theme::Face::Semi, type.overview_name, kText);
  warm(theme::Face::Bold, type.label, kText);
  warm(theme::Face::Bold, type.rail_label, kText);
  warm(theme::Face::Bold, type.button, kText);
}

#endif

}  // namespace fz::ui
