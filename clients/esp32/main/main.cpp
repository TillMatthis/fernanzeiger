// Panel firmware for the 7 inch board: portrait UI, then Wi-Fi + hub when configured.
// Without SSID / on Wi-Fi or hub failure the embedded demo template stays so the panel still boots
// (docs/esp32-plan.md E1/E2).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include <optional>
#include <string>
#include <sys/time.h>
#include <vector>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "bsp/display.h"
#include "esp_rom_sys.h"
#include "esp_task_wdt.h"
#include "fz/ui/breadcrumb.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"

#include "bench.h"
#include "board_audio.h"
#include "fz/audio/mixer.h"
#include "fz/audio/sound.h"

// One-shot UI/alert sounds (play_sound from the hub); PCM pump into the speaker
// path is docs/esp32-bringup.md section 5.
static fz::audio::Mixer g_sound_mixer;
#include "demo.h"
#include "eye_worker.h"
#include "fz/lv/native.h"
#include "fz/model.h"
#include "fz/motion_doc.h"
#include "fz/net/config.h"
#include "fz/net/mem_budget.h"
#include "fz/ota.h"
#include "fz/assets.h"
#include "fz/crash.h"
#include "fz/net/net.h"
#include "fz/net/wifi.h"
#include "fz/session.h"
#include "fz/theme.h"
#include "fz/time.h"
#include "fz/ui/app.h"
#include "fz/ui/fonts.h"
#include "fz/ui/painter.h"
#include "voice_task.h"

namespace {

const char* const TAG = "fz";

#define FZ_ASSET(symbol)                                       \
  extern const std::uint8_t _binary_##symbol##_start[] asm("_binary_" #symbol "_start"); \
  extern const std::uint8_t _binary_##symbol##_end[] asm("_binary_" #symbol "_end")

FZ_ASSET(assistant_motion_json);
FZ_ASSET(wand_7zoll_hochkant_json);

#define FZ_TEXT(symbol) std::string(reinterpret_cast<const char*>(_binary_##symbol##_start), \
                                    static_cast<std::size_t>(_binary_##symbol##_end - _binary_##symbol##_start))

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

constexpr const char* kDefaultFrameId = "wand-7zoll-hochkant";
constexpr const char* kProfile = "wall-600x1024";

struct Panel {
  fz::client::Session* session = nullptr;
  fz::ui::App* app = nullptr;
  lv_timer_t* timer = nullptr;
  std::int64_t wall_at_boot = 0;
  bool use_system_time = false;
  bool using_demo = true;
  bool hub_session_started = false;
  std::optional<std::int64_t> dial_at;
  std::uint32_t frames = 0;
  std::int64_t log_at = 0;
  std::uint32_t ticks = 0;
  std::int64_t render_from = 0;
  std::uint32_t renders = 0;
  std::uint64_t render_us = 0;
  std::uint32_t render_max_us = 0;
  demo::Hub* hub = nullptr;
  fz::proto::NightMode demo_night = fz::proto::NightMode::Auto;
  bench::Bench* bench = nullptr;
  fz::lv::Native* native = nullptr;
};
Panel panel;

std::int64_t now_ms() { return static_cast<std::int64_t>(lv_tick_get()); }

std::int64_t wall_ms() {
  if (panel.use_system_time) {
    timeval tv{};
    gettimeofday(&tv, nullptr);
    return static_cast<std::int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
  }
  return panel.wall_at_boot + now_ms();
}

void on_frame(lv_event_t*) { ++panel.frames; }

[[maybe_unused]] void cycle_night_mode() {
  using fz::proto::NightMode;
  panel.demo_night = panel.demo_night == NightMode::Auto ? NightMode::On
                     : panel.demo_night == NightMode::On ? NightMode::Off
                                                         : NightMode::Auto;
  fz::proto::Config config;
  config.night_mode = panel.demo_night;
  config.profile = kProfile;
  if (panel.using_demo && panel.hub != nullptr) {
    panel.session->on_text(panel.hub->text(config));
  }
  ESP_LOGI(TAG, "night_mode: %s (long press on the rail: on, off, auto)", fz::proto::wire(panel.demo_night));
}

void set_backlight(int percent) {
  bsp_display_brightness_set(percent);
  ESP_LOGI(TAG, "backlight %d%%", percent);
}

void on_render_start(lv_event_t*) {
  fz::ui::breadcrumb("lvgl:render");
  panel.render_from = esp_timer_get_time();
}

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

extern "C" void esp_task_wdt_isr_user_handler(void) {
  esp_rom_printf("\nUI task stopped; the last stage was: %s\n", static_cast<const char*>(fz::ui::breadcrumb_slot()));
}

void apply_session_actions(std::int64_t now) {
  for (const fz::client::Action& action : panel.session->take_actions()) {
    if (panel.using_demo) continue;
    if (action.kind == fz::client::Action::Kind::Send) {
      fz::net::send_text(action.text);
    } else if (action.kind == fz::client::Action::Kind::Close) {
      fz::net::hang_up();
    } else {
      panel.dial_at = now + action.delay_ms;
    }
  }
}

void pump_hub(std::int64_t now) {
  for (fz::net::NetEvent& ev : fz::net::take_events()) {
    if (ev.kind == fz::net::NetEvent::Kind::TimeSynced) {
      panel.use_system_time = true;
      ESP_LOGI(TAG, "clock: using network time");
      continue;
    }
    if (ev.kind == fz::net::NetEvent::Kind::Phase) {
      if (ev.phase == fz::net::Phase::WifiFailed || ev.phase == fz::net::Phase::Idle) {
        ESP_LOGI(TAG, "hub: staying on the demo template");
      }
      continue;
    }
    if (ev.kind == fz::net::NetEvent::Kind::HubOpened) {
      panel.using_demo = false;
      panel.hub_session_started = true;
      panel.session->begin_connect();
      panel.session->connection_opened();
      fz::voice::set_live_set_ready(false);
      ESP_LOGI(TAG, "hub: session hello");
    } else if (ev.kind == fz::net::NetEvent::Kind::HubText) {
      const bool was_connected = panel.session->link() == fz::client::Link::Connected;
      panel.session->on_text(ev.text);
      // Phase F item 2: first snapshot of the session — log live-set size for board soak.
      if (!was_connected && panel.session->link() == fz::client::Link::Connected) {
        ESP_LOGI(TAG, "hub: snapshot %d entities (live set)", panel.session->entity_count());
        fz::net::mem_log("after-snapshot");
      }
    } else if (ev.kind == fz::net::NetEvent::Kind::HubBinary) {
      // speak PCM between speak_start / speak_done (dropped by the session otherwise).
      panel.session->on_binary(ev.bytes.data(), ev.bytes.size());
    } else if (ev.kind == fz::net::NetEvent::Kind::HubClosed) {
      if (panel.hub_session_started) panel.session->connection_closed();
      fz::voice::set_live_set_ready(false);
    }
  }
  apply_session_actions(now);
  // Temporal isolation: voice only after first Snapshot+Config of this hub session.
  if (fz::voice::enabled()) {
    fz::voice::set_live_set_ready(panel.session != nullptr && panel.session->live_set_ready());
  }
  if (panel.dial_at && now >= *panel.dial_at) {
    panel.dial_at.reset();
    if (!panel.using_demo) {
      panel.session->begin_connect();
      fz::net::dial_now();
    }
  }
}

void on_tick(lv_timer_t* timer) {
  static bool watched = false;
  if (!watched) {
    watched = true;
    esp_task_wdt_add(nullptr);
  }
  esp_task_wdt_reset();
  fz::ui::breadcrumb("main:tick");
  std::int64_t now = now_ms();
  if (panel.bench != nullptr) panel.bench->tick(now);
  pump_hub(now);
  std::int64_t wait = panel.app->tick(now, wall_ms());
  ++panel.ticks;
  lv_timer_set_period(timer, static_cast<std::uint32_t>(std::clamp<std::int64_t>(wait, 2, 33)));
  if (now - panel.log_at >= 1000) {
    float seconds = static_cast<float>(now - panel.log_at) / 1000.0f;
    {
      const auto mem = fz::net::mem_snapshot();
      ESP_LOGI(TAG, "%.1f fps, %.0f ticks/s | free: %u KB internal (DMA largest %u), %u KB PSRAM",
               static_cast<double>(panel.frames) / seconds, static_cast<double>(panel.ticks) / seconds,
               static_cast<unsigned>(mem.free_internal / 1024), static_cast<unsigned>(mem.dma_largest),
               static_cast<unsigned>(mem.free_psram / 1024));
      if (!fz::net::mem_steady_ok()) {
        ESP_LOGW(TAG, "DRAM/DMA below Phase E steady floor (want >=%u KB free, DMA >=%u)",
                 static_cast<unsigned>(fz::net::kMinFreeInternalSteady / 1024),
                 static_cast<unsigned>(fz::net::kMinDmaSteady));
      }
    }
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

void init_nvs() {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
}

}  // namespace

extern "C" void app_main(void) {
  init_nvs();
  fz::net::DeviceConfig net_cfg = fz::net::load_config();
  const char* frame_id = net_cfg.frame_id.empty() ? kDefaultFrameId : net_cfg.frame_id.c_str();

  // Crash upload early, so the log ring buffer also captures boot messages (E6).
  {
    fz::crash::Config crash_cfg;
    crash_cfg.hub_url = net_cfg.hub_url;
    crash_cfg.frame_id = frame_id;
    crash_cfg.api_token = net_cfg.api_token;
    crash_cfg.app_version = esp_app_get_description()->version;
    fz::crash::start(crash_cfg);
  }

  // Phase E DMA ownership (docs/esp32-memory-architecture.md):
  //   1) C6 SDIO claims RX DMA  2) I2S/codec claims TX+RX DMA  3) display/LVGL (PSRAM)
  //   4) hub WebSocket later — never a new DMA owner.
  if (net_cfg.net_enabled && !net_cfg.wifi_ssid.empty()) {
    fz::net::mem_log("pre-wifi");
    esp_err_t wifi_err = fz::net::wifi_start_sta(net_cfg.wifi_ssid, net_cfg.wifi_password, 30000);
    if (wifi_err != ESP_OK) {
      ESP_LOGW(TAG, "early Wi-Fi failed (%s); panel continues on the demo template", esp_err_to_name(wifi_err));
    }
    fz::net::mem_log("post-wifi");
  }

  // Claim I2S DMA while the internal freelist is still large. Lazy init on tap aborts in the BSP
  // once hub traffic has spent contiguous DRAM (sdio_rx_get_buffer / i2s_alloc_dma_desc).
  if (!net_cfg.audio_token.empty() || !net_cfg.frame_token.empty()) {
    if (fz::board::audio_init() != ESP_OK) {
      ESP_LOGW(TAG, "codec init failed; tap-to-talk stays off");
    }
  }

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

  // Bitmap fonts are linked from fz_ui/generated; the ctor ignores these empty buffers on ESP.
  std::vector<std::uint8_t> files[5];
  auto* fonts = new fz::ui::Fonts(files);
  fz::client::SessionConfig session_cfg = demo::panel(frame_id, profile->width, profile->height);
  if (!net_cfg.frame_token.empty()) session_cfg.frame_token = net_cfg.frame_token;
  auto* session = new fz::client::Session(session_cfg);
  session->set_on_paired([](std::string token) {
    ESP_LOGI(TAG, "paired: storing the frame token in NVS");
    fz::net::DeviceConfig cfg = fz::net::load_config();
    cfg.frame_token = std::move(token);
    if (!fz::net::save_config(cfg)) ESP_LOGE(TAG, "could not persist the frame token");
  });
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
  app->set_on_backlight(set_backlight);
  set_backlight(net_cfg.brightness);  // stored backlight from the settings
  app->set_device_info(frame_id, net_cfg.hub_url, net_cfg.brightness);
  app->set_on_brightness([](int percent) {
    set_backlight(percent);
    fz::net::DeviceConfig cfg = fz::net::load_config();
    cfg.brightness = percent;
    fz::net::save_config(cfg);
  });
  app->set_on_wifi_reset([] {
    ESP_LOGW(TAG, "wifi reset requested from settings; clearing NVS and restarting");
    fz::net::clear_wifi_config();
    esp_restart();
  });
  // speak_start … binary PCM … speak_done on /frame: the session hands the PCM chunks to this
  // sink; the voice task plays them on the speaker.
  session->set_speak_sink([](const std::uint8_t* data, std::size_t len) { fz::voice::speak_pcm(data, len); });
  if ((!net_cfg.audio_token.empty() || !net_cfg.frame_token.empty()) && fz::board::audio_ready()) {
    fz::voice::Config voice_cfg;
    voice_cfg.audio_token = net_cfg.audio_token;
    voice_cfg.frame_id = frame_id;
    voice_cfg.frame_token = net_cfg.frame_token;
    voice_cfg.listen_ms = net_cfg.audio_listen_ms;
    fz::voice::start(voice_cfg);
    app->set_on_voice_tap([] { fz::voice::request_listen(); });
    // play_sound from the hub goes to the one-shot mixer; the PCM pump into the
    // speaker path is docs/esp32-bringup.md section 5 (codec out on the board).
    app->set_on_sound([app](const fz::proto::PlaySound& cue) {
      if (!fz::board::audio_ready()) return;
      g_sound_mixer.set_quiet_hours(app->rest().night_face());
      g_sound_mixer.play(fz::audio::parse_sound_name(cue.sound.c_str()));
    });
    // Speak announcements: begin/end drive the voice-task playback; while one plays, duck the
    // one-shot mixer so doorbell chimes do not fight the TTS.
    constexpr int kSpeakDuckVolume = 30;
    int sound_volume = g_sound_mixer.volume();
    fz::voice::set_speak_state_listener([&g_sound_mixer, &sound_volume](bool speaking) {
      if (speaking) {
        sound_volume = g_sound_mixer.volume();
        g_sound_mixer.set_volume(kSpeakDuckVolume);
      } else {
        g_sound_mixer.set_volume(sound_volume);
      }
    });
    app->set_on_speak_started([](const fz::proto::SpeakStart&) { fz::voice::speak_begin(); });
    app->set_on_speak_ended([] { fz::voice::speak_end(); });
  } else if (!net_cfg.audio_token.empty() || !net_cfg.frame_token.empty()) {
    ESP_LOGW(TAG, "voice configured but codec not ready; tap-to-talk off");
  }
  app->attach(screen);
  demo::greet(*session, *hub, FZ_TEXT(wand_7zoll_hochkant_json), kProfile);
  panel.using_demo = true;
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

  ESP_LOGI(TAG, "panel up: %s on %s, %d x %d, %s renderer", frame_id, kProfile, profile->width,
           profile->height, panel.native != nullptr ? "native" : "canvas");
  fz::net::mem_log("panel-up");

  // Let the first UI ticks paint before mDNS / hub dial (not a DRAM strategy — just first paint).
  vTaskDelay(pdMS_TO_TICKS(750));
  fz::net::start(net_cfg);
  ESP_LOGI(TAG, "net %s", net_cfg.net_enabled && !net_cfg.wifi_ssid.empty() ? "starting" : "demo-only");
  fz::net::mem_log("net-start");

#if CONFIG_FZ_OTA_ENABLE
  if (net_cfg.net_enabled && !net_cfg.wifi_ssid.empty()) {
    fz::ota::Config ota_cfg;
    ota_cfg.hub_url = net_cfg.hub_url;  // empty: the OTA task uses the discovered hub url
    ota_cfg.board = CONFIG_FZ_OTA_BOARD;
    ota_cfg.api_token = net_cfg.api_token;  // FERNANZEIGER_API_TOKEN on the hub
    ota_cfg.current_version = esp_app_get_description()->version;
    fz::ota::start(ota_cfg);
  }
#endif

#if CONFIG_FZ_ASSETS_ENABLE
  if (net_cfg.net_enabled && !net_cfg.wifi_ssid.empty()) {
    fz::assets::Config assets_cfg;
    assets_cfg.hub_url = net_cfg.hub_url;  // empty: the assets task uses the discovered hub url
    assets_cfg.board = CONFIG_FZ_OTA_BOARD;
    assets_cfg.api_token = net_cfg.api_token;
    fz::assets::start(assets_cfg);
  }
#endif
}
