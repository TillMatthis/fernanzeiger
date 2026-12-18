// The whole panel: rail, pages, the overview, the dimmer, heating and details sheets, and the
// assistant tile. Port of FrameView.kt (state, touch, page fade, sheet slide, press dimming),
// FramePainter.kt and FeedPainter.kt (drawing). It holds no hub state: the app hands it a
// Picture each time something changes, and it hands back Intents for what a touch asked for.
// Geometry comes from the screen profile; tile anatomy is in px relative to the tile box, as on
// Android.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "fz/assistant.h"
#include "fz/boards.h"
#include "fz/calendar.h"
#include "fz/controls.h"
#include "fz/model.h"
#include "fz/panel.h"
#include "fz/proto.h"
#include "fz/raster.h"
#include "fz/session.h"
#include "fz/theme.h"
#include "fz/time.h"
#include "fz/ui/painter.h"

namespace fz::ui {

namespace panel = client::panel;

// What the hub and the boards say, as the painters read it.
struct Feed {
  std::vector<proto::ForecastReport> weather;
  std::vector<proto::CalendarEvent> events;
  std::map<std::string, client::ClimateFace> climates;
  std::map<std::string, client::CoverFace> covers;
  std::map<std::string, client::SensorFace> sensors;
  const client::SensorFace* sensor(const std::string& entity_id) const {
    auto it = sensors.find(entity_id);
    return it == sensors.end() ? nullptr : &it->second;
  }
  std::map<std::string, std::string> scene_names;
  std::set<std::string> flashing;
  std::map<std::string, std::string> week_filters;  // page id -> filter id
};

struct Picture {
  const model::FrameTemplate* frame_template = nullptr;
  std::string page_id = "home";
  bool overview = false;
  // The panel sleeps: black, with the assistant asleep over the whole grid, no rail and no page.
  bool night_face = false;
  std::optional<std::string> overlay_key;  // "page/widget", or "heat/<entity>"
  std::optional<std::string> details_key;
  std::map<std::string, client::ControlFace> faces;  // by widget key
  Feed feed;
};

// What a touch asked for. The app carries it out and sends a new Picture.
struct Intent {
  enum class Kind {
    Toggle,          // widget
    Preset,          // widget, value = percent
    Scene,           // entity
    Cover,           // op, entities
    OpenOverlay,     // key
    CloseOverlay,
    OpenDetails,     // key
    CloseDetails,
    Page,            // key = page id
    Overview,
    DragStart,       // entity (dimmer)
    DragCancel,      // entity
    Brightness,      // entity, value, release
    OpenHeat,        // entity
    HeatDragStart,   // entity
    HeatDragCancel,  // entity
    HeatTarget,      // entity, value (tenths), release
    HeatMode,        // entity, key = mode
    WeekFilter,      // key = page id, entity = filter id
    AssistantTap,    // key = widget id
    AssistantLongPress,
    RailLongPress,   // the settings
    Touch,           // any touch, for the idle timer
    Ack,             // entity = message id
  };
  explicit Intent(Kind k) : kind(k) {}

  Kind kind;
  const model::WidgetSpec* widget = nullptr;
  std::string key;
  std::string entity;
  std::vector<std::string> entities;
  client::CoverOp op = client::CoverOp::Open;
  int value = 0;
  bool release = false;
  bool confirmed = false;  // the user answered the critical-action confirm dialog
};

class PanelView {
 public:
  PanelView(const model::Profile& profile, const theme::Theme& theme, time::Zone zone);

  void set_profile(const model::Profile& profile);
  const model::Profile& profile() const { return *profile_; }
  // A new picture. Starts the page fade and the sheet slides as needed.
  void set_picture(Picture picture, std::int64_t now);
  const Picture& picture() const { return picture_; }
  // For a renderer of its own: the link, the assistant, and the widget a finger is on now.
  client::Link link() const { return link_; }
  client::AssistantController* assistant() const { return assistant_; }
  std::optional<std::string> pressed() const { return press_to_ < 1.0f ? press_key_ : std::nullopt; }
  const theme::TypeScale& type() const { return *type_; }
  const theme::Theme& theme() const { return theme_; }
  time::Zone zone() const { return zone_; }
  void set_link(client::Link link) { link_ = link; }
  // The assistant tile's state, owned by the app. Null hides the eyes (the tile stays cream).
  void set_assistant(client::AssistantController* assistant) { assistant_ = assistant; }
  // The critical message over everything, or none.
  void set_takeover(std::optional<proto::MessageShow> message) { takeover_ = std::move(message); }
  bool has_takeover() const { return takeover_.has_value(); }
  const std::optional<proto::MessageShow>& takeover() const { return takeover_; }

  // Draw everything. `now` is a monotonic clock in ms, `wall` the time of day in ms since 1970.
  void draw(Painter& p, std::int64_t now, std::int64_t wall);
  // A fade, a slide or a press is still moving.
  bool animating(std::int64_t now);
  // The assistant tile on the shown page, in panel px.
  std::optional<Rect> assistant_box() const;
  // Where the assistant is while sleep_close still runs on the night face: its home-page tile,
  // or the middle of the grid when the template has no assistant.
  Rect night_box() const;

  // How long the eyes took to draw into their buffer since the last call: frames, total and slowest
  // frame in microseconds. For the log of the board; the host tools ignore it.
  struct EyeStats {
    std::uint32_t frames = 0;
    std::uint64_t micros = 0;
    std::uint32_t max_micros = 0;
  };
  // The rig or the tile changed: draw the eyes again the next time.
  void mark_eyes_dirty() { eyes_dirty_ = true; }
  // The eyes moved to this tick: the panel area (px) that has to be drawn again, which is where they
  // were plus where they are now. Nothing when there is no tile or no eye to show.
  std::optional<Rect> eyes_area(std::int64_t now);
  EyeStats take_eye_stats() {
    EyeStats out = eye_stats_;
    eye_stats_ = {};
    return out;
  }

  // Touch, in panel px.
  std::vector<Intent> down(float x, float y, std::int64_t now);
  std::vector<Intent> move(float x, float y, std::int64_t now);
  std::vector<Intent> up(float x, float y, bool cancel, std::int64_t now);
  std::vector<Intent> long_press(std::int64_t now);

 private:
  // The "Einstellungen" button below the overview screen cards (same rect in draw and touch).
  Rect settings_button_rect() const;

  // drawing
  void draw_rail(Painter& p);
  void draw_body(Painter& p, const Picture& shot, float alpha, std::int64_t now, std::int64_t wall);
  void draw_page(Painter& p, const model::PageSpec& page, const Picture& shot, const std::optional<std::string>& pressed,
                 float press_alpha, std::int64_t now, std::int64_t wall, bool miniature);
  void draw_overview(Painter& p, const Picture& shot, std::int64_t now, std::int64_t wall);
  void draw_empty(Painter& p);
  void draw_overlay(Painter& p, const std::string& key, float reveal);
  void draw_details(Painter& p, const std::string& key, float reveal);
  void draw_heat(Painter& p, const std::string& entity, float reveal);
  void draw_takeover(Painter& p);

  void draw_control(Painter& p, const model::WidgetSpec& w, const Rect& box, const client::ControlFace* face, float alpha);
  void draw_clock(Painter& p, const model::WidgetSpec& w, const Rect& box, std::int64_t wall, float alpha);
  void draw_title(Painter& p, const model::WidgetSpec& w, const Rect& box, float alpha);
  void draw_placeholder(Painter& p, const model::WidgetSpec& w, const Rect& box, float alpha);
  void draw_sensor(Painter& p, const model::WidgetSpec& w, const Rect& box, const client::SensorFace* face, float alpha);
  void draw_scene(Painter& p, const model::WidgetSpec& w, const Rect& box, bool flash, float alpha);
  void draw_scene_bar(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, float alpha);
  void draw_cover(Painter& p, const model::WidgetSpec& w, const Rect& box, const std::optional<client::CoverFace>& face,
                  float alpha);
  void draw_assistant(Painter& p, const model::WidgetSpec& w, const Rect& box, std::int64_t now, std::int64_t wall,
                      float alpha, bool live);
  void draw_weather(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, std::int64_t wall, float alpha);
  void draw_weather_row(Painter& p, const Rect& box, const proto::ForecastReport* report, const theme::Ink& ink,
                        float alpha, std::int64_t wall);
  void draw_climate_line(Painter& p, const Rect& band, const client::ClimateFace* face, float alpha);
  void draw_calendar(Painter& p, const model::PageSpec& page, const model::WidgetSpec& w, const Rect& box,
                     const Feed& feed, std::int64_t wall, float alpha);
  void draw_today(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, std::int64_t wall, float alpha);
  void draw_week(Painter& p, const model::PageSpec& page, const model::WidgetSpec& w, const Rect& box, const Feed& feed,
                 std::int64_t wall, float alpha);
  void draw_climate_tile(Painter& p, const model::WidgetSpec& w, const Rect& box, const Feed& feed, float alpha);

  void draw_pill(Painter& p, const Rect& box, const std::string& label, bool active, bool on_amber, float alpha,
                 bool overlay = false);
  void draw_feed_pill(Painter& p, const Rect& box, const std::string& label, bool active,
                      const std::optional<std::string>& dot, bool overlay);
  void draw_chip(Painter& p, const std::string& label, float right, float top, float alpha);
  void draw_bar(Painter& p, float left, float right, float bottom, float fraction, const theme::Ink& ink, float alpha);
  void draw_close(Painter& p, const Rect& panel);
  void draw_header(Painter& p, const Rect& box, const model::WidgetSpec& w, const std::string& label,
                   const theme::Ink& ink, Color icon_color, float alpha, const icons::Icon* icon = nullptr);
  void draw_eyes(Painter& p, const Rect& box, std::int64_t now);

  // touch
  void on_overlay_down(float x, float y, std::vector<Intent>& out);
  void on_heat_down(const std::string& entity, float x, float y, std::vector<Intent>& out);
  void dispatch_tap(float x, float y, std::vector<Intent>& out);
  void press_toward(const std::optional<std::string>& key, float target, std::int64_t now);
  void release_press(std::int64_t now);
  float press_alpha(std::int64_t now);
  float overlay_reveal(std::int64_t now) const;
  float details_reveal(std::int64_t now) const;
  void latch_overlay(const std::optional<std::string>& prev, const std::optional<std::string>& next, std::int64_t now);
  void latch_details(const std::optional<std::string>& prev, const std::optional<std::string>& next, std::int64_t now);

  Rect tile_box(const model::WidgetSpec& w) const;
  float heat_at(const Rect& slider, float y) const;

  const model::Profile* profile_;
  const theme::Theme& theme_;
  const theme::TypeScale* type_;
  time::Zone zone_;
  panel::Sheets sheets_;
  Picture picture_;
  client::Link link_ = client::Link::Disconnected;
  client::AssistantController* assistant_ = nullptr;
  std::optional<proto::MessageShow> takeover_;

  // page fade
  std::optional<Picture> fade_from_;
  std::int64_t fade_start_ = 0;
  // sheets
  std::optional<std::string> overlay_drawn_;
  float overlay_from_ = 0, overlay_to_ = 0;
  std::int64_t overlay_start_ = 0;
  std::optional<std::string> details_drawn_;
  float details_from_ = 0, details_to_ = 0;
  std::int64_t details_start_ = 0;
  // press dimming
  std::optional<std::string> press_key_;
  float press_from_ = 1, press_to_ = 1;
  std::int64_t press_start_ = 0;
  // the gesture in progress
  float down_x_ = 0, down_y_ = 0;
  std::optional<std::string> tap_key_;
  panel::TileAction tap_action_;
  std::optional<Intent> tap_intent_;
  std::optional<std::string> slider_entity_;
  bool heat_drag_ = false;
  bool rail_background_ = false;
  bool skip_click_ = false;
  // the eyes, drawn into a buffer the size of the tile
  raster::Surface eyes_;
  EyeStats eye_stats_;
  // The eyes are drawn into `eyes_` once per change of the rig. LVGL asks for the tile once per slice of
  // the screen it renders (8 times on the board), and the picture is the same each time.
  bool eyes_dirty_ = true;
  raster::IntRect eyes_area_;  // where the eyes in `eyes_` sit in the tile, px
  int eyes_tile_w_ = 0, eyes_tile_h_ = 0;
  raster::IntRect eyes_last_;  // where the eyes were at the last eyes_area(), in tile px
  lv_image_dsc_t eyes_image_{};
};

}  // namespace fz::ui
