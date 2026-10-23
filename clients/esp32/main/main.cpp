// The first firmware: the panel of the 7 inch board in portrait, with the portrait wall template
// and demo data in place of the hub. It answers one question before the rest is built (step S in
// docs/esp32-plan.md): how fast the assistant tile moves on the board. It logs the frame rate and
// the free memory once a second. No Wi-Fi yet.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"

#include "demo.h"
#include "fz/model.h"
#include "fz/motion_doc.h"
#include "fz/theme.h"
#include "fz/time.h"
#include "fz/ui/app.h"
#include "fz/ui/fonts.h"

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
};
Panel panel;

std::int64_t now_ms() { return esp_timer_get_time() / 1000; }

// The wall clock of the demo data (Thursday, 15 October 2026, 11:07, Berlin) plus the uptime, so
// the clock on the tile moves.
std::int64_t wall_ms() { return panel.wall_at_boot + now_ms(); }

void on_frame(lv_event_t*) { ++panel.frames; }

void on_tick(lv_timer_t* timer) {
  std::int64_t now = now_ms();
  std::int64_t wait = panel.app->tick(now, wall_ms());
  ++panel.ticks;
  panel.session->take_actions();  // there is no hub to answer yet
  lv_timer_set_period(timer, static_cast<std::uint32_t>(std::clamp<std::int64_t>(wait, 2, 33)));
  if (now - panel.log_at >= 1000) {
    float seconds = static_cast<float>(now - panel.log_at) / 1000.0f;
    ESP_LOGI(TAG, "%.1f fps, %.0f ticks/s | free: %u KB internal, %u KB PSRAM", static_cast<double>(panel.frames) / seconds,
             static_cast<double>(panel.ticks) / seconds, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    panel.frames = 0;
    panel.ticks = 0;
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
  panel.session = session;
  panel.app = app;
  panel.wall_at_boot = demo::wall() - now_ms();
  panel.log_at = now_ms();

  ESP_ERROR_CHECK(bsp_display_lock(-1) ? ESP_OK : ESP_ERR_TIMEOUT);
  lv_obj_t* screen = lv_screen_active();
  app->attach(screen);
  demo::greet(*session, *hub, FZ_TEXT(wand_7zoll_hochkant_json), kProfile);
  lv_display_add_event_cb(display, on_frame, LV_EVENT_REFR_READY, nullptr);
  lv_obj_add_event_cb(app->object(), on_touch_log, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(app->object(), on_touch_log, LV_EVENT_RELEASED, nullptr);
  panel.timer = lv_timer_create(on_tick, 16, nullptr);
  bsp_display_unlock();
  ESP_LOGI(TAG, "panel up: %s on %s, %d x %d", kFrameId, kProfile, profile->width, profile->height);
}
