// The first firmware: the panel of the 7 inch board in portrait, with the portrait wall template
// and demo data in place of the hub. It answers one question before the rest is built (step S in
// docs/esp32-plan.md): how fast the assistant tile moves on the board. It logs the frame rate and
// the free memory once a second. No Wi-Fi yet.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "bsp/display.h"
#include "esp_rom_sys.h"
#include "esp_task_wdt.h"
#include "fz/ui/breadcrumb.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"

#include "bench.h"
#include "demo.h"
#include "eye_worker.h"
#include "fz/lv/native.h"
#include "fz/model.h"
#include "fz/motion_doc.h"
#include "fz/theme.h"
#include "fz/time.h"
#include "fz/ui/app.h"
#include "fz/ui/fonts.h"
#include "fz/ui/painter.h"

namespace {

const char* const TAG = "fz";

#define FZ_ASSET(symbol)                                       \
  extern const std::uint8_t _binary_##symbol##_start[] asm("_binary_" #symbol "_start"); \
  extern const std::uint8_t _binary_##symbol##_end[] asm("_binary_" #symbol "_end")

FZ_ASSET(GravitasOne_Regular_ttf);
FZ_ASSET(LibreFranklin_Regular_ttf);
FZ_ASSET(LibreFranklin_SemiBold_ttf);
FZ_ASSET(LibreFranklin_Bold_ttf);
FZ_ASSET(SourceCodePro_Bold_ttf);
FZ_ASSET(assistant_motion_json);
FZ_ASSET(wand_7zoll_hochkant_json);

#define FZ_BYTES(symbol) std::vector<std::uint8_t>(_binary_##symbol##_start, _binary_##symbol##_end)
#define FZ_TEXT(symbol) std::string(reinterpret_cast<const char*>(_binary_##symbol##_start), \
                                    static_cast<std::size_t>(_binary_##symbol##_end - _binary_##symbol##_start))

// A bool option that is off is not defined at all.
#ifdef CONFIG_FZ_TOUCH_SWAP_XY
constexpr bool kTouchSwapXy = true;
#else
constexpr bool kTouchSwapXy = false;
#endif
#ifdef CONFIG_FZ_TOUCH_MIRROR_X
constexpr bool kTouchMirrorX = true;
#else
constexpr bool kTouchMirrorX = false;
#endif
#ifdef CONFIG_FZ_TOUCH_MIRROR_Y
constexpr bool kTouchMirrorY = true;
#else
constexpr bool kTouchMirrorY = false;
#endif

constexpr const char* kFrameId = "wand-7zoll-hochkant";
constexpr const char* kProfile = "wall-600x1024";

// What the loop shares: the app, the demo's clock, and the frame counter.
struct Panel {
  fz::client::Session* session = nullptr;
  fz::ui::App* app = nullptr;
  lv_timer_t* timer = nullptr;
  std::int64_t wall_at_boot = 0;
  std::uint32_t frames = 0;
  std::int64_t log_at = 0;
  std::uint32_t ticks = 0;
  // LVGL's own rendering of a frame (RENDER_START to RENDER_READY): count, total and slowest, in us.
  std::int64_t render_from = 0;
  std::uint32_t renders = 0;
  std::uint64_t render_us = 0;
  std::uint32_t render_max_us = 0;
  demo::Hub* hub = nullptr;
  fz::proto::NightMode demo_night = fz::proto::NightMode::Auto;
  bench::Bench* bench = nullptr;  // null when the bench is off
  fz::lv::Native* native = nullptr;  // null with the canvas renderer
};
Panel panel;

// The app compares the time of its touches (LVGL's tick) with the time of its loop, so both use LVGL's.
std::int64_t now_ms() { return static_cast<std::int64_t>(lv_tick_get()); }

// The wall clock of the demo data (Thursday, 15 October 2026, 11:07, Berlin) plus the uptime, so
// the clock on the tile moves.
std::int64_t wall_ms() { return panel.wall_at_boot + now_ms(); }

void on_frame(lv_event_t*) { ++panel.frames; }

// There is no hub and no network time yet, so the panel never reaches quiet hours. A long press on the
// rail background plays the hub's part: it sends a `config` with the next `night_mode`, on, off, auto.
void cycle_night_mode() {
  using fz::proto::NightMode;
  panel.demo_night = panel.demo_night == NightMode::Auto ? NightMode::On
                     : panel.demo_night == NightMode::On ? NightMode::Off
                                                         : NightMode::Auto;
  fz::proto::Config config;
  config.night_mode = panel.demo_night;
  config.profile = kProfile;
  panel.session->on_text(panel.hub->text(config));
  ESP_LOGI(TAG, "night_mode: %s (long press on the rail: on, off, auto)", fz::proto::wire(panel.demo_night));
}

// The backlight follows the rest state: dim asleep, half bright when touched awake at night.
void set_backlight(int percent) {
  bsp_display_brightness_set(percent);
  ESP_LOGI(TAG, "backlight %d%%", percent);
}

void on_render_start(lv_event_t*) {
  fz::ui::breadcrumb("lvgl:render");
  panel.render_from = esp_timer_get_time();
}

// Inside a render LVGL hands each part to the display (the adapter rotates it with the PPA and copies
// it to a frame buffer). A stall there reads `lvgl:flush`, or `lvgl:flush-wait` while LVGL waits for the
// display; a stall in drawing reads `lvgl:render`.
void on_flush_start(lv_event_t*) { fz::ui::breadcrumb("lvgl:flush"); }
void on_flush_wait_start(lv_event_t*) { fz::ui::breadcrumb("lvgl:flush-wait"); }
void on_back_to_render(lv_event_t*) { fz::ui::breadcrumb("lvgl:render"); }

void on_render_ready(lv_event_t*) {
  fz::ui::breadcrumb("lvgl:rendered");
  auto us = static_cast<std::uint32_t>(esp_timer_get_time() - panel.render_from);
  ++panel.renders;
  panel.render_us += us;
  panel.render_max_us = std::max(panel.render_max_us, us);
  if (panel.bench != nullptr) panel.bench->rendered(us);
}

// The UI task is watched: when it stops ticking for the watchdog's timeout (a hang in our code, in
// LVGL, or waiting for the display), the chip prints where it was and restarts, instead of a frozen
// screen. Called from the watchdog's interrupt: the ROM printf only.
extern "C" void esp_task_wdt_isr_user_handler(void) {
  esp_rom_printf("\nUI task stopped; the last stage was: %s\n", static_cast<const char*>(fz::ui::breadcrumb_slot()));
}

void on_tick(lv_timer_t* timer) {
  static bool watched = false;
  if (!watched) {
    watched = true;
    esp_task_wdt_add(nullptr);  // the LVGL task, which runs this timer
  }
  esp_task_wdt_reset();
  fz::ui::breadcrumb("main:tick");
  std::int64_t now = now_ms();
  if (panel.bench != nullptr) panel.bench->tick(now);
  std::int64_t wait = panel.app->tick(now, wall_ms());
  ++panel.ticks;
  panel.session->take_actions();  // there is no hub to answer yet
  lv_timer_set_period(timer, static_cast<std::uint32_t>(std::clamp<std::int64_t>(wait, 2, 33)));
  if (now - panel.log_at >= 1000) {
    float seconds = static_cast<float>(now - panel.log_at) / 1000.0f;
    ESP_LOGI(TAG, "%.1f fps, %.0f ticks/s | free: %u KB internal, %u KB PSRAM", static_cast<double>(panel.frames) / seconds,
             static_cast<double>(panel.ticks) / seconds, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    fz::ui::PanelView::EyeStats eyes =
        panel.native != nullptr ? panel.native->take_eye_stats() : panel.app->view().take_eye_stats();
    if (panel.bench != nullptr) {
      panel.bench->second(static_cast<double>(panel.frames) / seconds, eyes.frames,
                          eyes.frames ? static_cast<double>(eyes.micros) / eyes.frames / 1000.0 : 0.0,
                          static_cast<double>(eyes.max_micros) / 1000.0);
    }
    ESP_LOGI(TAG, "eyes: %u drawn, avg %.1f ms, max %.1f ms | render: %u, avg %.1f ms, max %.1f ms",
             static_cast<unsigned>(eyes.frames), eyes.frames ? static_cast<double>(eyes.micros) / eyes.frames / 1000.0 : 0.0,
             static_cast<double>(eyes.max_micros) / 1000.0, static_cast<unsigned>(panel.renders),
             panel.renders ? static_cast<double>(panel.render_us) / panel.renders / 1000.0 : 0.0,
             static_cast<double>(panel.render_max_us) / 1000.0);
    if (panel.native != nullptr) {
      fz::lv::Native::OverviewStats o = panel.native->take_overview_stats();
      if (o.snapshots.count > 0 || o.shrinks.count > 0 || o.kept > 0) {
        ESP_LOGI(TAG, "overview: %u snapshots avg %.1f max %.1f ms | %u made small avg %.1f max %.1f ms | %u kept",
                 static_cast<unsigned>(o.snapshots.count), o.snapshots.avg_ms(), o.snapshots.max_ms(),
                 static_cast<unsigned>(o.shrinks.count), o.shrinks.avg_ms(), o.shrinks.max_ms(), static_cast<unsigned>(o.kept));
        if (panel.bench != nullptr) panel.bench->pictures(o);
      }
    }
    fz::ui::DrawProfile& draw = fz::ui::draw_profile();
    if (draw.passes > 0) {
      // Our drawing callback per pass, then what each kind of call cost in total, as "calls/ms".
      char kinds[160];
      int used = 0;
      for (int k = 0; k < fz::ui::DrawProfile::kKinds && used < static_cast<int>(sizeof(kinds)) - 24; ++k) {
        if (draw.rows[k].calls == 0) continue;
        used += std::snprintf(kinds + used, sizeof(kinds) - static_cast<std::size_t>(used), " %s %u/%.1f", fz::ui::DrawProfile::name(k),
                              static_cast<unsigned>(draw.rows[k].calls), static_cast<double>(draw.rows[k].micros) / 1000.0);
      }
      ESP_LOGI(TAG, "draw: %u passes, avg %.1f ms, max %.1f ms |%s", static_cast<unsigned>(draw.passes),
               static_cast<double>(draw.pass_micros) / draw.passes / 1000.0, static_cast<double>(draw.pass_max_micros) / 1000.0, kinds);
    }
    draw = fz::ui::DrawProfile();
    panel.frames = 0;
    panel.ticks = 0;
    panel.renders = 0;
    panel.render_us = 0;
    panel.render_max_us = 0;
    panel.log_at = now;
  }
}

void on_touch_log(lv_event_t* e) {
  lv_indev_t* indev = lv_indev_active();
  if (indev == nullptr) return;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  ESP_LOGI(TAG, "touch %d %d (%s)", static_cast<int>(p.x), static_cast<int>(p.y),
           lv_event_get_code(e) == LV_EVENT_PRESSED ? "down" : "up");
}

}  // namespace

extern "C" void app_main(void) {
  bsp_display_cfg_t cfg = {
      .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
      .rotation = ESP_LV_ADAPTER_ROTATE_270,
      .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
      .touch_flags = {
          .swap_xy = kTouchSwapXy,
          .mirror_x = kTouchMirrorX,
          .mirror_y = kTouchMirrorY,
      },
  };
  lv_display_t* display = bsp_display_start_with_config(&cfg);
  if (display == nullptr) {
    ESP_LOGE(TAG, "display did not start");
    return;
  }
  bsp_display_backlight_on();

  const fz::model::Profile* profile = fz::model::Profiles::builtin().find(kProfile);
  if (profile == nullptr || lv_display_get_horizontal_resolution(display) != profile->width ||
      lv_display_get_vertical_resolution(display) != profile->height) {
    ESP_LOGE(TAG, "the display is %d x %d, the profile %s wants %d x %d", static_cast<int>(lv_display_get_horizontal_resolution(display)),
             static_cast<int>(lv_display_get_vertical_resolution(display)), kProfile, profile ? profile->width : 0,
             profile ? profile->height : 0);
    return;
  }

  // Everything below is built once and kept for as long as the firmware runs.
  std::vector<std::uint8_t> files[5] = {FZ_BYTES(GravitasOne_Regular_ttf), FZ_BYTES(LibreFranklin_Regular_ttf),
                                         FZ_BYTES(LibreFranklin_SemiBold_ttf), FZ_BYTES(LibreFranklin_Bold_ttf),
                                         FZ_BYTES(SourceCodePro_Bold_ttf)};
  auto* fonts = new fz::ui::Fonts(files);
  auto* session = new fz::client::Session(demo::panel(kFrameId, profile->width, profile->height));
  auto* app = new fz::ui::App(*session, *fonts, fz::motion::load_motion(FZ_TEXT(assistant_motion_json)),
                              fz::time::Zone::central_europe());
  demo::Hub* hub = new demo::Hub();
  panel.hub = hub;
#ifdef CONFIG_FZ_RENDERER_NATIVE
  panel.native = new fz::lv::Native(*fonts);
#ifdef CONFIG_FZ_EYES_CORE1
  panel.native->set_worker(new CoreWorker());
#endif
#ifdef CONFIG_FZ_EYES_HALF
  panel.native->set_eyes_half(true);
#endif
  app->set_renderer(panel.native);
#endif
  panel.session = session;
  panel.app = app;
  panel.wall_at_boot = demo::wall() - now_ms();
  panel.log_at = now_ms();

  ESP_ERROR_CHECK(bsp_display_lock(-1) ? ESP_OK : ESP_ERR_TIMEOUT);
  lv_obj_t* screen = lv_screen_active();
  app->set_on_settings(cycle_night_mode);
  app->set_on_backlight(set_backlight);
  app->attach(screen);
  demo::greet(*session, *hub, FZ_TEXT(wand_7zoll_hochkant_json), kProfile);
  lv_display_add_event_cb(display, on_frame, LV_EVENT_REFR_READY, nullptr);
  lv_display_add_event_cb(display, on_render_start, LV_EVENT_RENDER_START, nullptr);
  lv_display_add_event_cb(display, on_render_ready, LV_EVENT_RENDER_READY, nullptr);
  lv_display_add_event_cb(display, on_flush_start, LV_EVENT_FLUSH_START, nullptr);
  lv_display_add_event_cb(display, on_back_to_render, LV_EVENT_FLUSH_FINISH, nullptr);
  lv_display_add_event_cb(display, on_flush_wait_start, LV_EVENT_FLUSH_WAIT_START, nullptr);
  lv_display_add_event_cb(display, on_back_to_render, LV_EVENT_FLUSH_WAIT_FINISH, nullptr);
  lv_obj_add_event_cb(app->object(), on_touch_log, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(app->object(), on_touch_log, LV_EVENT_RELEASED, nullptr);
#ifdef CONFIG_FZ_BENCH
  std::function<void(bool)> half_eyes;
  if (panel.native != nullptr) half_eyes = [](bool half) { panel.native->set_eyes_half(half); };
#ifdef CONFIG_FZ_EYES_HALF
  constexpr bool kEyesHalf = true;
#else
  constexpr bool kEyesHalf = false;
#endif
  panel.bench = new bench::Bench(*app, half_eyes, kEyesHalf);
  ESP_LOGI(TAG, "bench on: the panel taps through every page by itself, then prints a summary");
#endif
  panel.timer = lv_timer_create(on_tick, 16, nullptr);
  bsp_display_unlock();
  ESP_LOGI(TAG, "panel up: %s on %s, %d x %d, %s renderer", kFrameId, kProfile, profile->width, profile->height,
           panel.native != nullptr ? "native" : "canvas");
}
