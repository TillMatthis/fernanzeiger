#include "fz/ui/app.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "fz/taps.h"
#include "fz/ui/breadcrumb.h"

namespace fz::ui {

namespace {

const model::WidgetSpec* assistant_widget(const model::FrameTemplate* t, const std::string& page_id) {
  const model::PageSpec* page = t != nullptr ? t->page(page_id) : nullptr;
  if (page == nullptr) return nullptr;
  for (const model::WidgetSpec& w : page->widgets) {
    if (client::panel::opens_assistant(w.kind)) return &w;
  }
  return nullptr;
}

}  // namespace

App::App(client::Session& session, Fonts& fonts, motion::AssistantMotion motion, time::Zone zone,
         const theme::Theme& theme)
    : session_(session),
      fonts_(fonts),
      view_(session.profile(), theme, zone),
      assistant_(std::move(motion)) {
  view_.set_assistant(&assistant_);
  if (session_.frame_template() != nullptr) apply_template(0);
  settings_.on_send_pair = [this](const std::string& code) {
    session_.send_pair(code);
    settings_.set_status("Code gesendet, warte auf den Hub…");
    invalidate();
  };
  settings_.on_close = [this] { invalidate(); };
  settings_.on_brightness = [this](int percent) {
    brightness_ = percent;
    if (on_brightness_) on_brightness_(percent);
    invalidate();
  };
  settings_.on_wifi_reset = [this] {
    if (on_wifi_reset_) on_wifi_reset_();
  };
  confirm_.on_answer = [this](bool yes) {
    if (yes && pending_confirm_) {
      Intent intent = *pending_confirm_;
      pending_confirm_.reset();
      intent.confirmed = true;
      handle({intent}, now_);
    } else {
      pending_confirm_.reset();
    }
    invalidate();
  };
}

void App::open_settings() {
  settings_.open(view_.profile().width, view_.profile().height);
  settings_.set_device_info(frame_id_, hub_url_, brightness_);
  update_pairing_status();
  invalidate();
}

void App::update_pairing_status() {
  if (session_.has_frame_token()) {
    settings_.set_status("Gekoppelt als " + session_.frame_id() + ".");
  } else if (session_.pairing_pending()) {
    settings_.set_status("Freigabe im Hub-Admin ausstehend…");
  } else {
    settings_.set_status("Nicht gekoppelt. Im Hub-Admin freigeben, Code hier eingeben.");
  }
}

App::~App() {
  if (object_ != nullptr) lv_obj_delete(object_);
  // The image cache knows the eyes and icons by address; another App may reuse the addresses.
  lv_image_cache_drop(nullptr);
}

void App::attach(lv_obj_t* parent) {
  if (renderer_ != nullptr) renderer_->build(parent);
  object_ = lv_obj_create(parent);
  lv_obj_remove_style_all(object_);
  lv_obj_set_size(object_, lv_pct(100), lv_pct(100));
  lv_obj_remove_flag(object_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(object_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(object_, &App::on_event, LV_EVENT_ALL, this);
  invalidate();
}

void App::on_event(lv_event_t* e) {
  App* app = static_cast<App*>(lv_event_get_user_data(e));
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_DRAW_MAIN) {
    if (app->renderer_ != nullptr) return;  // the renderer's objects draw themselves
    auto started = std::chrono::steady_clock::now();
    Painter p(lv_event_get_layer(e), app->fonts_, app->icons_);
    app->view_.draw(p, app->now_, app->wall_);
    if (app->settings_.is_open()) {
      app->settings_.draw(p, app->view_.theme(), app->rest_.night_face());
    }
    if (app->confirm_.is_open()) {
      app->confirm_.draw(p, app->view_.theme(), app->rest_.night_face());
    }
    DrawProfile& profile = draw_profile();
    auto micros = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
    ++profile.passes;
    profile.pass_micros += micros;
    profile.pass_max_micros = std::max(profile.pass_max_micros, micros);
    return;
  }
  lv_indev_t* indev = lv_indev_active();
  if (indev == nullptr) return;
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  float x = static_cast<float>(point.x), y = static_cast<float>(point.y);
  std::int64_t now = static_cast<std::int64_t>(lv_tick_get());
  switch (code) {
    case LV_EVENT_PRESSED:
      app->touch_down(x, y, now);
      break;
    case LV_EVENT_PRESSING:
      app->touch_move(x, y, now);
      break;
    case LV_EVENT_RELEASED:
      app->touch_up(x, y, false, now);
      break;
    case LV_EVENT_PRESS_LOST:
      app->touch_up(x, y, true, now);
      break;
    case LV_EVENT_LONG_PRESSED:
      app->touch_long(now);
      break;
    default:
      break;
  }
}

void App::invalidate() {
  if (renderer_ != nullptr) {
    if (object_ != nullptr) renderer_->sync(view_, now_, wall_);
    return;
  }
  view_.mark_eyes_dirty();
  if (object_ != nullptr) lv_obj_invalidate(object_);
}

void App::touch_down(float x, float y, std::int64_t now) {
  breadcrumb("app:touch");
  if (confirm_.is_open()) {
    confirm_.touch(x, y);
    (void)view_.up(x, y, true, now);  // drop any stale press state from before the dialog
    invalidate();
    return;
  }
  if (settings_.is_open()) {
    settings_.touch(x, y);
    (void)view_.up(x, y, true, now);  // a long press after this must not reuse the stale rail flag
    invalidate();
    return;
  }
  swallow_ = false;  // a new touch starts clean, even when the release of the last one never came
  // A takeover is answered by any touch; otherwise the touch may only wake the panel.
  if (!view_.has_takeover()) {
    client::Rest::Touch touch = rest_.touch(now, wall_, view_.zone());
    bool changed = apply_rest(touch.event, now);
    if (touch.swallow) {
      swallow_ = true;
      nav_.go_idle();  // asleep or not, a woken panel starts on its home page
      nav_.touch(now);
      refresh(now);
      update_backlight();
      return;
    }
    if (changed) refresh(now);
    update_backlight();
  }
  handle(view_.down(x, y, now), now);
  invalidate();
}
void App::touch_move(float x, float y, std::int64_t now) {
  if (confirm_.is_open() || settings_.is_open()) return;  // taps only, no drags, in overlays
  if (swallow_) return;
  handle(view_.move(x, y, now), now);
  invalidate();
}
void App::touch_up(float x, float y, bool cancel, std::int64_t now) {
  if (confirm_.is_open() || settings_.is_open()) return;  // the tap was handled on touch_down
  if (swallow_) {
    swallow_ = false;
    return;
  }
  handle(view_.up(x, y, cancel, now), now);
  invalidate();
}
void App::touch_long(std::int64_t now) {
  if (swallow_) return;
  handle(view_.long_press(now), now);
  invalidate();
}

void App::configure_rest() {
  const model::FrameTemplate* t = session_.frame_template();
  rest_.configure(t != nullptr ? client::RestSettings::from_template(*t) : client::RestSettings{}, session_.night_mode());
}

bool App::apply_rest(client::RestEvent event, std::int64_t now) {
  if (event == client::RestEvent::None) return false;
  assistant_.on_rest(event, now);
  if (event == client::RestEvent::Sleep || event == client::RestEvent::SleepNow) {
    nav_.go_idle();  // nothing stays open under the night face
    nav_.touch(now);
  }
  return true;
}

void App::update_backlight() {
  int percent = view_.has_takeover() ? 100 : rest_.backlight_percent();
  if (percent == backlight_) return;
  backlight_ = percent;
  if (on_backlight_) on_backlight_(percent);
}

void App::apply_template(std::int64_t now) {
  const model::FrameTemplate* t = session_.frame_template();
  if (t == nullptr) return;
  nav_.apply_template(*t);
  nav_.touch(now);
  view_.set_profile(session_.profile());
  configure_rest();
}

void App::place_assistant(std::int64_t now) {
  const model::WidgetSpec* w = assistant_widget(nav_.frame_template(), nav_.page_id());
  if (w == nullptr) return;
  std::optional<std::string> clock = w->option_text("clock");
  bool wander = w->option_bool("wander", true);
  std::string setup = w->id + "|" + clock.value_or("") + "|" + (wander ? "w" : "") + (idle_motion_ ? "i" : "");
  if (setup == assistant_setup_) return;  // applying the same clock again would restart its move
  assistant_setup_ = setup;
  assistant_.rig().wander_enabled = idle_motion_ && wander;
  assistant_.rig().blink_enabled = idle_motion_;
  assistant_.rig().saccade_enabled = idle_motion_;
  assistant_.set_template_clock(clock, now);
}

void App::refresh(std::int64_t now) {
  Picture picture;
  const model::FrameTemplate* t = nav_.frame_template();
  picture.frame_template = t;
  picture.page_id = nav_.page_id();
  picture.night_face = rest_.night_face();
  picture.overview = nav_.overview() && !picture.night_face;
  if (!picture.night_face) {  // nothing is open under the night face
    picture.overlay_key = nav_.overlay_key();
    picture.details_key = nav_.details_key();
  }
  picture.faces = session_.tiles().faces(t);
  Feed& feed = picture.feed;
  feed.weather = session_.forecast().reports;
  feed.events = session_.calendar().events;
  feed.climates = session_.climate().faces();
  feed.covers = session_.covers().faces();
  feed.sensors = session_.sensors().faces();
  feed.scene_names = session_.scenes().names();
  flashing_ = session_.scenes().flashing(now);
  feed.flashing = flashing_;
  if (t != nullptr) {
    for (const model::PageSpec& page : t->pages) feed.week_filters[page.id] = filters_.current(page);
  }
  view_.set_picture(std::move(picture), now);
  view_.set_link(session_.link());
  place_assistant(now);
  invalidate();
}

void App::handle(const std::vector<Intent>& intents, std::int64_t now) {
  bool changed = false;
  for (const Intent& i : intents) {
    switch (i.kind) {
      case Intent::Kind::Touch:
        nav_.touch(now);
        break;
      case Intent::Kind::Toggle:
        if (i.widget != nullptr && i.widget->entity.single() != nullptr &&
            !i.confirmed && proto::is_critical_entity(*i.widget->entity.single())) {
          // Locks, alarms, garage, vehicles: ask on the panel before sending.
          pending_confirm_ = i;
          confirm_.show("Wirklich umschalten?", view_.profile().width, view_.profile().height);
          break;
        }
        if (i.widget != nullptr) session_.toggle(*i.widget, i.confirmed);
        changed = true;
        break;
      case Intent::Kind::Preset:
        if (i.widget != nullptr && i.widget->entity.single() != nullptr) {
          session_.commit_brightness(*i.widget->entity.single(), client::TileBoard::from_percent(i.value));
        }
        changed = true;
        break;
      case Intent::Kind::Scene:
        session_.activate_scene(i.entity, now);
        changed = true;
        break;
      case Intent::Kind::Cover:
        if (!i.confirmed &&
            std::any_of(i.entities.begin(), i.entities.end(),
                        [](const std::string& id) { return proto::is_critical_entity(id); })) {
          pending_confirm_ = i;
          confirm_.show("Garage/Tor wirklich bewegen?", view_.profile().width, view_.profile().height);
          break;
        }
        session_.cover_command(i.op, i.entities, i.confirmed);
        changed = true;
        break;
      case Intent::Kind::OpenOverlay:
        nav_.open_overlay(i.key);
        changed = true;
        break;
      case Intent::Kind::CloseOverlay:
        nav_.close_overlay();
        changed = true;
        break;
      case Intent::Kind::OpenDetails:
        nav_.open_details(i.key);
        changed = true;
        break;
      case Intent::Kind::CloseDetails:
        nav_.close_details();
        changed = true;
        break;
      case Intent::Kind::Page:
        if (const model::FrameTemplate* t = nav_.frame_template()) filters_.leave(t->page(nav_.page_id()));
        nav_.open_page(i.key);
        changed = true;
        break;
      case Intent::Kind::Overview:
        if (const model::FrameTemplate* t = nav_.frame_template()) filters_.leave(t->page(nav_.page_id()));
        nav_.open_overview();
        changed = true;
        break;
      case Intent::Kind::DragStart:
        light_throttle_.reset();
        session_.tiles().begin_drag(i.entity);
        changed = true;
        break;
      case Intent::Kind::DragCancel:
        session_.tiles().end_drag(i.entity);
        light_throttle_.reset();
        changed = true;
        break;
      case Intent::Kind::Brightness:
        if (!i.release) {
          session_.tiles().preview(i.entity, i.value);
          if (std::optional<int> sample = light_throttle_.on_move(now, i.value)) {
            session_.commit_brightness(i.entity, *sample);
          }
        } else {
          session_.tiles().end_drag(i.entity);
          session_.commit_brightness(i.entity, light_throttle_.on_release(now, i.value));
          light_throttle_.reset();
        }
        changed = true;
        break;
      case Intent::Kind::OpenHeat:
        nav_.open_heat(i.entity);
        changed = true;
        break;
      case Intent::Kind::HeatDragStart:
        heat_throttle_.reset();
        session_.climate().begin_drag(i.entity);
        changed = true;
        break;
      case Intent::Kind::HeatDragCancel:
        session_.climate().end_drag(i.entity);
        heat_throttle_.reset();
        changed = true;
        break;
      case Intent::Kind::HeatTarget:
        if (!i.release) {
          session_.climate().preview(i.entity, i.value);
          if (std::optional<int> sample = heat_throttle_.on_move(now, i.value)) {
            session_.set_climate_target(i.entity, *sample);
          }
        } else {
          session_.climate().end_drag(i.entity);
          session_.set_climate_target(i.entity, heat_throttle_.on_release(now, i.value));
          heat_throttle_.reset();
        }
        changed = true;
        break;
      case Intent::Kind::HeatMode:
        session_.set_climate_mode(i.entity, i.key);
        changed = true;
        break;
      case Intent::Kind::WeekFilter:
        filters_.select(i.key, i.entity);
        changed = true;
        break;
      case Intent::Kind::AssistantTap:
        // Message ack still goes through on_tap. Voice taps apply `zuhoeren` locally so listening
        // shows even if the hub frame cue is delayed/dropped — skip bounce_happy which was racing
        // and hiding listening/thinking eyes.
        if (assistant_.shown() && assistant_.shown()->surface != "takeover") {
          const std::string id = assistant_.shown()->id;
          session_.send_message_ack(id);
          assistant_.clear_message(id, now);
        } else if (on_voice_tap_) {
          session_.send_tap(i.key);
          client::Cue listen;
          listen.from_hub = true;
          listen.preset = "zuhoeren";
          assistant_.apply_cue(listen, now);
          on_voice_tap_();
        } else {
          (void)assistant_.on_tap(now);
          session_.send_tap(i.key);
        }
        break;
      case Intent::Kind::Ack:
        session_.send_message_ack(i.entity);
        view_.set_takeover(std::nullopt);
        assistant_.clear_message(i.entity, now);
        break;
      case Intent::Kind::AssistantLongPress:
        break;
      case Intent::Kind::RailLongPress:
        open_settings();
        if (on_settings_) on_settings_();
        break;
    }
  }
  if (changed) refresh(now);
}

std::int64_t App::tick(std::int64_t now, std::int64_t wall) {
  now_ = now;
  wall_ = wall;
  breadcrumb("app:events");
  if (!started_) {
    started_ = true;
    assistant_.tick(now);
    if (session_.frame_template() != nullptr) apply_template(now);
  }
  bool changed = false;
  for (client::Event& event : session_.take_events()) {
    if (auto* config = std::get_if<client::ConfigApplied>(&event)) {
      if (config->template_changed) apply_template(now);
      configure_rest();  // night_mode may have changed without a template
      view_.set_profile(session_.profile());
      changed = true;
    } else if (std::holds_alternative<client::LinkChanged>(event) || std::holds_alternative<client::EntitiesChanged>(event) ||
               std::holds_alternative<client::ForecastReceived>(event) ||
               std::holds_alternative<client::CalendarReceived>(event) ||
               std::holds_alternative<client::AckReceived>(event)) {
      changed = true;
    } else if (auto* cue = std::get_if<client::AssistantCue>(&event)) {
      // A cue is activity: it wakes a dozing or sleeping assistant and starts the count again. In the
      // night face the assistant ignores agent states; only messages follow the night rules.
      if (!rest_.night_face()) {
        if (apply_rest(rest_.activity(now), now)) changed = true;
        assistant_.apply_cue(client::Cue::from_proto(cue->cue), now);
      }
    } else if (auto* shown = std::get_if<client::MessageShown>(&event)) {
      apply_rest(rest_.activity(now), now);  // a sleeping assistant wakes first, by day
      if (std::optional<proto::MessageShow> takeover = assistant_.show_message(shown->message, now)) {
        view_.set_takeover(*takeover);
      }
      changed = true;
    } else if (auto* sound = std::get_if<client::SoundCue>(&event)) {
      if (on_sound_) on_sound_(sound->sound);
    } else if (auto* started = std::get_if<client::SpeakStarted>(&event)) {
      if (on_speak_started_) on_speak_started_(started->start);
    } else if (std::holds_alternative<client::SpeakEnded>(event)) {
      if (on_speak_ended_) on_speak_ended_();
    } else if (auto* cleared = std::get_if<client::MessageCleared>(&event)) {
      assistant_.clear_message(cleared->clear.id, now);
      if (view_.takeover() && view_.takeover()->id == cleared->clear.id) view_.set_takeover(std::nullopt);
      changed = true;
    } else if (std::holds_alternative<client::PairingPendingReceived>(event) ||
               std::holds_alternative<client::PairingFailedReceived>(event) ||
               std::holds_alternative<client::PairedReceived>(event) ||
               std::holds_alternative<client::PairingExpiredReceived>(event) ||
               std::holds_alternative<client::NotPairedReceived>(event)) {
      if (std::holds_alternative<client::PairingFailedReceived>(event)) {
        const auto& f = std::get<client::PairingFailedReceived>(event);
        settings_.set_status("Falscher Code, noch " + std::to_string(f.attempts_left) + " Versuche.");
      } else if (std::holds_alternative<client::PairingExpiredReceived>(event)) {
        settings_.set_status("Freigabe abgelaufen. Im Hub-Admin neu freigeben.");
      } else {
        update_pairing_status();
      }
      changed = true;
    }
  }
  breadcrumb("app:rest");
  if (apply_rest(rest_.tick(now, wall, view_.zone()), now)) changed = true;
  update_backlight();
  if (nav_.idle_due(now)) {
    if (const model::FrameTemplate* t = nav_.frame_template()) filters_.idle(t->pages);
    nav_.go_idle();
    nav_.touch(now);
    changed = true;
  }
  if (session_.scenes().flashing(now) != flashing_) changed = true;
  breadcrumb("app:refresh");
  if (changed) refresh(now);
  std::int64_t minute = wall / 60000;
  if (minute != minute_) {
    minute_ = minute;
    invalidate();
  }
  // the assistant: one rig step per tick, and a redraw of its tile while it moves
  breadcrumb("app:assistant");
  const bool was_static = assistant_.rest_static();
  assistant_.tick(now);
  if (assistant_.rest_static() != was_static) {
    // sleep_close ended: pose held, z gone; redraw once then save the cycles.
    invalidate();
    refresh(now_);
  }
  std::optional<Rect> box = view_.assistant_box();
  bool eyes_moving = box && assistant_.rig().needs_frames(now);
  if (renderer_ != nullptr && object_ != nullptr) {
    // The renderer's objects say themselves what to draw again.
    if (view_.animating(now)) invalidate();
    breadcrumb("app:renderer-eyes");
    renderer_->eyes(view_, now, eyes_moving);
    breadcrumb("app:done");
  } else if (view_.animating(now)) {
    invalidate();
  } else if (eyes_moving && object_ != nullptr) {
    // Only where the eyes were and are: the rest of the tile and the page stay as they are.
    if (std::optional<Rect> area = view_.eyes_area(now)) {
      lv_area_t a{static_cast<std::int32_t>(std::floor(area->left)), static_cast<std::int32_t>(std::floor(area->top)),
                  static_cast<std::int32_t>(std::ceil(area->right)) - 1, static_cast<std::int32_t>(std::ceil(area->bottom)) - 1};
      lv_obj_invalidate_area(object_, &a);
    }
  }
  bool busy = view_.animating(now) || eyes_moving;
  std::int64_t deadline = box ? assistant_.rig().next_deadline(now) : now + 1000;
  if (std::int64_t own = assistant_.next_deadline_ms(); own >= 0) deadline = std::min(deadline, std::max(own, now + 1));
  deadline = std::min(deadline, (minute_ + 1) * 60000 - wall + now);
  if (std::int64_t idle = nav_.timeout_ms(); idle > 0) deadline = std::min(deadline, now + 1000);
  if (std::int64_t rest = rest_.next_deadline_ms(); rest >= 0) deadline = std::min(deadline, std::max(rest, now + 1));
  return busy ? std::max<std::int64_t>(assistant_.rig().frame_interval_ms(now), 16)
              : motion::frame_delay_ms(false, now, deadline);
}

}  // namespace fz::ui
