// One panel on the host with no screen: a headless display, a session greeted by the demo hub,
// the fonts, and the app on top, with a clock the caller moves. Shared by fz_shots and the image
// tests.
#pragma once

#include <memory>
#include <string>

#include "demo.h"
#include "fz/motion_doc.h"
#include "fz/lv/native.h"
#include "fz/ui/app.h"
#include "headless.h"

namespace host {

class Stage {
 public:
  // `native`: the panel built from LVGL objects (fz_lv) instead of drawn by the app (fz_ui).
  Stage(const std::string& repo, const std::string& template_path, const std::string& frame_id, const std::string& profile_id,
        bool native = false)
      : repo_(repo) {
    const fz::model::Profile* profile = fz::model::Profiles::builtin().find(profile_id);
    width_ = profile->width;
    height_ = profile->height;
    display_ = std::make_unique<Headless>(width_, height_);
    fonts_ = load_fonts(repo);
    session_ = std::make_unique<fz::client::Session>(demo::panel(frame_id, width_, height_));
    std::vector<std::uint8_t> text = read_file(template_path);
    demo::greet(*session_, hub_, std::string(text.begin(), text.end()), profile_id);
    std::vector<std::uint8_t> motion = read_file(repo + "/design/motion/assistant-motion.json");
    app_ = std::make_unique<fz::ui::App>(*session_, *fonts_,
                                          fz::motion::load_motion(std::string(motion.begin(), motion.end())), demo::zone());
    app_->set_idle_motion(false);
    if (native) {
      native_ = std::make_unique<fz::lv::Native>(*fonts_);
      app_->set_renderer(native_.get());
    }
    app_->attach(display_->screen());
    settle(600);
  }

  fz::ui::App& app() { return *app_; }
  fz::lv::Native* native() { return native_.get(); }
  fz::client::Session& session() { return *session_; }
  demo::Hub& hub() { return hub_; }
  std::int64_t now() const { return now_; }
  int width() const { return width_; }
  int height() const { return height_; }

  // Let `ms` pass in frames of 33 ms.
  void settle(std::int64_t ms) {
    std::int64_t end = now_ + ms;
    do {
      app_->tick(now_, wall());
      now_ += 33;
    } while (now_ < end);
    app_->tick(now_, wall());
  }
  std::int64_t wall() const { return demo::wall() + (now_ - kStart); }

  void tap(float x, float y) {
    app_->touch_down(x, y, now_);
    settle(60);
    app_->touch_up(x, y, false, now_);
    settle(400);
  }
  void long_press(float x, float y) {
    app_->touch_down(x, y, now_);
    settle(500);
    app_->touch_long(now_);
    app_->touch_up(x, y, false, now_);
    settle(400);
  }
  // The centre of a cell span on this profile.
  std::pair<float, float> cell(int col, int row, int w = 1, int h = 1) const {
    fz::model::Rect r = app_->view().profile().rect(col, row, w, h);
    return {(r.left + r.right) / 2.0f, (r.top + r.bottom) / 2.0f};
  }
  fz::model::Rect rect(int col, int row, int w, int h) const { return app_->view().profile().rect(col, row, w, h); }

  // One frame of 33 ms drawn on top of the last one: only the areas the app invalidated are drawn again.
  void frame() {
    app_->tick(now_, wall());
    display_->refresh();
    now_ += 33;
  }
  // Mark a rectangle of the screen (px, edges included) to be drawn again, and draw only that.
  void redraw_area(int x1, int y1, int x2, int y2) {
    lv_area_t a{x1, y1, x2, y2};
    lv_obj_invalidate_area(app_->object(), &a);
    display_->refresh();
  }
  // The areas drawn since the last call (see Headless::take_flushed).
  std::vector<lv_area_t> take_flushed() { return display_->take_flushed(); }
  // The pixels as they are, without drawing again.
  pngio::Image image() const { return display_->image(); }

  pngio::Image shoot() {
    app_->tick(now_, wall());
    display_->render();
    return display_->image();
  }

 private:
  static constexpr std::int64_t kStart = 10000;
  std::string repo_;
  int width_ = 0, height_ = 0;
  std::unique_ptr<Headless> display_;
  std::unique_ptr<fz::ui::Fonts> fonts_;
  std::unique_ptr<fz::client::Session> session_;
  demo::Hub hub_;
  std::unique_ptr<fz::lv::Native> native_;
  std::unique_ptr<fz::ui::App> app_;
  std::int64_t now_ = kStart;
};

}  // namespace host
