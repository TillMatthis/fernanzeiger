// An LVGL display with no screen: frames are rendered into memory and can be read back as an
// image. For the image tests and the screenshot tool.
#pragma once

#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "fz/theme.h"
#include "fz/ui/fonts.h"
#include "lvgl.h"
#include "png_io.h"

namespace host {

// lv_init once per process.
inline void lvgl_up() {
  static bool up = false;
  if (!up) {
    lv_init();
    up = true;
  }
}

class Headless {
 public:
  Headless(int width, int height) : width_(width), height_(height) {
    lvgl_up();
    buffer_.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    display_ = lv_display_create(width, height);
    lv_display_set_color_format(display_, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display_, buffer_.data(), nullptr, static_cast<std::uint32_t>(buffer_.size() * 4),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_user_data(display_, this);
    lv_display_set_flush_cb(display_, [](lv_display_t* d, const lv_area_t* area, std::uint8_t*) {
      auto* self = static_cast<Headless*>(lv_display_get_user_data(d));
      self->flushed_.push_back(*area);
      lv_display_flush_ready(d);
    });
    lv_display_set_default(display_);
  }
  ~Headless() { lv_display_delete(display_); }
  Headless(const Headless&) = delete;
  Headless& operator=(const Headless&) = delete;

  lv_obj_t* screen() { return lv_display_get_screen_active(display_); }
  void render() {
    lv_obj_invalidate(screen());
    lv_refr_now(display_);
  }
  // Draw only what has been invalidated, over the pixels of the last frame, as the board does.
  void refresh() { lv_refr_now(display_); }
  // The areas drawn since the last call: what the board would have rendered and sent to the panel.
  std::vector<lv_area_t> take_flushed() {
    std::vector<lv_area_t> out;
    out.swap(flushed_);
    return out;
  }
  pngio::Image image() const {
    pngio::Image out;
    out.width = width_;
    out.height = height_;
    out.rgb.resize(buffer_.size() * 3);
    for (std::size_t i = 0; i < buffer_.size(); ++i) {
      std::uint32_t p = buffer_[i];
      out.rgb[i * 3] = static_cast<std::uint8_t>(p >> 16);
      out.rgb[i * 3 + 1] = static_cast<std::uint8_t>(p >> 8);
      out.rgb[i * 3 + 2] = static_cast<std::uint8_t>(p);
    }
    return out;
  }

 private:
  int width_, height_;
  std::vector<std::uint32_t> buffer_;
  lv_display_t* display_ = nullptr;
  std::vector<lv_area_t> flushed_;
};

inline std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// The fonts of design/fonts under `repo`.
inline std::unique_ptr<fz::ui::Fonts> load_fonts(const std::string& repo) {
  const fz::theme::Theme& t = fz::theme::builtin();
  std::vector<std::uint8_t> files[5];
  for (int i = 0; i < 5; ++i) files[i] = read_file(repo + "/design/fonts/" + t.font(static_cast<fz::theme::Face>(i)));
  return std::make_unique<fz::ui::Fonts>(files);
}

}  // namespace host
