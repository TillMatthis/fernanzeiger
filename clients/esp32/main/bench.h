// The bench: after boot the firmware taps through every page by itself, three times, and prints one
// summary to compare with the budgets of docs/esp32-rendering.md. It runs on the LVGL task (from the
// app's timer and LVGL's render events), so it needs no lock. Touches are fed to the app as a finger
// would; the measurements are LVGL's own render times and the app's eye times.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fz/panel.h"
#include "fz/lv/native.h"
#include "fz/ui/app.h"

namespace bench {

// Count, sum and maximum of a series of milliseconds.
struct Series {
  int count = 0;
  double sum = 0, max = 0;
  void add(double ms) {
    ++count;
    sum += ms;
    max = std::max(max, ms);
  }
  double avg() const { return count ? sum / count : 0; }
};

class Bench {
 public:
  static constexpr int kCycles = 3;
  static constexpr std::int64_t kSettleMs = 4000;  // after boot, before the first tap
  static constexpr std::int64_t kDwellMs = 2500;   // on each page
  static constexpr std::int64_t kPressMs = 80;     // finger down to up

  // `half_eyes` switches the eyes to half resolution and back (native renderer), for the last phase;
  // afterwards they are as configured (`half_default`).
  explicit Bench(fz::ui::App& app, std::function<void(bool)> half_eyes = {}, bool half_default = false)
      : app_(app), half_eyes_(std::move(half_eyes)), half_default_(half_default) {}

  bool running() const { return phase_ != Phase::Done; }

  // From the app's timer, before the app ticks.
  void tick(std::int64_t now) {
    if (phase_ == Phase::Done) return;
    sample_ram();
    if (phase_ == Phase::Boot) {
      if (start_ == 0) start_ = now;
      if (now - start_ < kSettleMs) return;
      build_script();
      ram_start_kb_ = free_internal_kb();
      phase_ = Phase::Run;
      step_at_ = now;
    }
    if (step_ >= steps_.size()) {
      if (half_eyes_) half_eyes_(half_default_);
      report();
      phase_ = Phase::Done;
      return;
    }
    Step& s = steps_[step_];
    std::int64_t elapsed = now - step_at_;
    if (!s.pressed) {
      if (s.eyes != nullptr) {
        eyes_now_ = s.eyes;
        if (half_eyes_) half_eyes_(s.eyes == &eyes_half_);
      }
      app_.touch_down(s.x, s.y, now);
      s.pressed = true;
      down_us_ = esp_timer_get_time();
      waiting_press_ = s.feedback;
      return;
    }
    if (!s.released && elapsed >= kPressMs) {
      app_.touch_up(s.x, s.y, false, now);
      s.released = true;
      up_us_ = esp_timer_get_time();
      waiting_release_ = true;
      window_ = &s;
      return;
    }
    if (s.released && elapsed >= kPressMs + s.dwell) {
      ++step_;
      step_at_ = now;
      window_ = nullptr;
    }
  }

  // From LVGL's RENDER_READY: one render took `render_us`, and it ended now.
  void rendered(std::uint32_t render_us) {
    if (phase_ != Phase::Run) return;
    std::int64_t end = esp_timer_get_time();
    if (waiting_press_) {
      press_latency_.add(static_cast<double>(end - down_us_) / 1000.0);
      waiting_press_ = false;
    }
    if (waiting_release_ && window_ != nullptr) {
      window_->latency->add(static_cast<double>(end - up_us_) / 1000.0);
      window_->render->add(static_cast<double>(render_us) / 1000.0);
      waiting_release_ = false;
    }
  }

  // From the once-a-second log: the overview's page pictures of that second.
  void pictures(const fz::lv::Native::OverviewStats& o) {
    if (phase_ != Phase::Run) return;
    for (std::uint32_t i = 0; i < o.snapshots.count; ++i) snapshots_.add(o.snapshots.avg_ms());
    for (std::uint32_t i = 0; i < o.shrinks.count; ++i) shrinks_.add(o.shrinks.avg_ms());
    snapshots_max_ms_ = std::max(snapshots_max_ms_, o.snapshots.max_ms());
    shrinks_max_ms_ = std::max(shrinks_max_ms_, o.shrinks.max_ms());
    kept_ += o.kept;
  }

  // From the once-a-second log: the frames, and the eyes drawn in that second.
  void second(double fps, std::uint32_t eye_frames, double eye_avg_ms, double eye_max_ms) {
    if (phase_ != Phase::Run || eye_frames == 0) return;
    eye_fps_.add(fps);
    for (std::uint32_t i = 0; i < eye_frames; ++i) eye_ms_.add(eye_avg_ms);
    eye_max_ms_ = std::max(eye_max_ms_, eye_max_ms);
    if (eyes_now_ != nullptr) {
      eyes_now_->fps.add(fps);
      for (std::uint32_t i = 0; i < eye_frames; ++i) eyes_now_->ms.add(eye_avg_ms);
      eyes_now_->max_ms = std::max(eyes_now_->max_ms, eye_max_ms);
    }
  }

 private:
  enum class Phase { Boot, Run, Done };

  struct Page {
    std::string name;
    Series latency;  // finger up to the end of the first render after it
    Series render;   // that render
  };
  // The eyes on the home page, at one resolution.
  struct EyePhase {
    Series fps, ms;
    double max_ms = 0;
  };
  struct Step {
    float x = 0, y = 0;
    std::int64_t dwell = 0;
    Series* latency = nullptr;
    Series* render = nullptr;
    bool pressed = false, released = false;
    bool feedback = false;  // the tile shows a press (the rail items do not)
    EyePhase* eyes = nullptr;  // from this step on, the eyes are measured into this phase
  };

  static unsigned free_internal_kb() { return static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024); }
  void sample_ram() { ram_min_kb_ = std::min(ram_min_kb_, free_internal_kb()); }

  void build_script() {
    const fz::model::FrameTemplate* t = app_.nav().frame_template();
    if (t == nullptr) return;
    const fz::model::Profile& profile = app_.view().profile();
    std::vector<fz::client::panel::RailSlot> rail = fz::client::panel::rail(*t, profile);
    pages_.reserve(rail.size() + 1);
    for (const auto& slot : rail) pages_.push_back({slot.overview ? std::string("overview") : slot.page, {}, {}});
    pages_.push_back({"light tile", {}, {}});
    // A light on the home page, tapped in the middle: the toggle area of every span.
    const fz::model::PageSpec* home = t->page(t->idle.home_page);
    const fz::model::WidgetSpec* light = nullptr;
    if (home != nullptr) {
      for (const auto& w : home->widgets) {
        if (w.kind == "light" || w.kind == "switch" || w.kind == "room") {
          light = &w;
          break;
        }
      }
    }
    for (int cycle = 0; cycle < kCycles; ++cycle) {
      for (std::size_t i = 0; i < rail.size(); ++i) {
        const auto& box = rail[i].box;
        Step s;
        s.x = (box.left + box.right) / 2.0f;
        s.y = (box.top + box.bottom) / 2.0f;
        s.dwell = kDwellMs;
        s.latency = &pages_[i].latency;
        s.render = &pages_[i].render;
        steps_.push_back(s);
        if (light != nullptr && !rail[i].overview && rail[i].page == home->id) {
          fz::model::Rect r = profile.rect(light->col, light->row, light->w, light->h);
          for (int twice = 0; twice < 2; ++twice) {  // on and back off
            Step l;
            l.x = (r.left + r.right) / 2.0f;
            l.y = r.top + 24.0f;
            l.dwell = 800;
            l.feedback = true;
            l.latency = &pages_.back().latency;
            l.render = &pages_.back().render;
            steps_.push_back(l);
          }
        }
      }
    }
    if (home != nullptr) add_eye_phases(rail, home->id);
  }

  static const char* verdict(bool ok) { return ok ? "ok" : "OVER"; }

  // Last: the home page alone for a while, the eyes at full and then at half resolution.
  void add_eye_phases(const std::vector<fz::client::panel::RailSlot>& rail, const std::string& home) {
    for (std::size_t i = 0; i < rail.size(); ++i) {
      if (rail[i].overview || rail[i].page != home) continue;
      for (EyePhase* phase : {&eyes_full_, &eyes_half_}) {
        if (phase == &eyes_half_ && !half_eyes_) break;
        Step s;
        s.x = (rail[i].box.left + rail[i].box.right) / 2.0f;
        s.y = (rail[i].box.top + rail[i].box.bottom) / 2.0f;
        s.dwell = 6000;
        s.latency = &pages_[i].latency;
        s.render = &pages_[i].render;
        s.eyes = phase;
        steps_.push_back(s);
      }
      return;
    }
  }

  void report() {
    const char* tag = "bench";
    ESP_LOGI(tag, "---- bench: %d cycles over every page ----", kCycles);
    double worst_page = 0;
    for (const Page& p : pages_) {
      ESP_LOGI(tag, "%-12s tap->shown avg %6.1f max %6.1f ms | render avg %6.1f max %6.1f ms", p.name.c_str(), p.latency.avg(),
               p.latency.max, p.render.avg(), p.render.max);
      if (p.name != "light tile") worst_page = std::max(worst_page, p.render.max);
    }
    ESP_LOGI(tag, "press feedback  avg %6.1f max %6.1f ms (finger down on the light to its dimmed tile shown)",
             press_latency_.avg(), press_latency_.max);
    ESP_LOGI(tag, "eyes            %.1f fps avg | eye frame avg %.1f max %.1f ms (whole bench)", eye_fps_.avg(), eye_ms_.avg(),
             eye_max_ms_);
    ESP_LOGI(tag, "eyes on home    full res: %.1f fps, frame avg %.1f max %.1f ms", eyes_full_.fps.avg(), eyes_full_.ms.avg(),
             eyes_full_.max_ms);
    if (half_eyes_) {
      ESP_LOGI(tag, "eyes on home    half res: %.1f fps, frame avg %.1f max %.1f ms", eyes_half_.fps.avg(), eyes_half_.ms.avg(),
               eyes_half_.max_ms);
    }
    if (snapshots_.count > 0 || kept_ > 0) {
      ESP_LOGI(tag, "overview        %d snapshots avg %.1f max %.1f ms, %d made small avg %.1f max %.1f ms (a tick each), %u kept",
               snapshots_.count, snapshots_.avg(), snapshots_max_ms_, shrinks_.count, shrinks_.avg(), shrinks_max_ms_,
               static_cast<unsigned>(kept_));
    }
    unsigned ram_end = free_internal_kb();
    ESP_LOGI(tag, "internal RAM    %u KB at start, %u KB lowest, %u KB now", ram_start_kb_, ram_min_kb_, ram_end);
    const EyePhase& eyes = half_default_ && half_eyes_ ? eyes_half_ : eyes_full_;  // as configured
    ESP_LOGI(tag, "budgets: press <=50 ms %s | page render <=60 ms %s | eyes (%s res) >=30 fps %s, frame <=15 ms %s | RAM >=64 KB %s",
             verdict(press_latency_.max <= 50), verdict(worst_page <= 60), half_default_ ? "half" : "full", verdict(eyes.fps.avg() >= 30),
             verdict(eyes.ms.avg() <= 15), verdict(ram_min_kb_ >= 64));
    ESP_LOGI(tag, "---- bench done; the panel is yours ----");
  }

  fz::ui::App& app_;
  std::function<void(bool)> half_eyes_;
  bool half_default_ = false;
  EyePhase eyes_full_, eyes_half_;
  EyePhase* eyes_now_ = nullptr;
  Phase phase_ = Phase::Boot;
  std::int64_t start_ = 0;
  std::vector<Page> pages_;
  std::vector<Step> steps_;
  std::size_t step_ = 0;
  std::int64_t step_at_ = 0;
  Step* window_ = nullptr;
  std::int64_t down_us_ = 0, up_us_ = 0;
  bool waiting_press_ = false, waiting_release_ = false;
  Series press_latency_, eye_fps_, eye_ms_, snapshots_, shrinks_;
  double eye_max_ms_ = 0, snapshots_max_ms_ = 0, shrinks_max_ms_ = 0;
  std::uint32_t kept_ = 0;
  unsigned ram_start_kb_ = 0, ram_min_kb_ = 1u << 30;
};

}  // namespace bench
