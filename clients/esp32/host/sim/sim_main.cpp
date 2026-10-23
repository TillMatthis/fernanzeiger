// fz_sim: the panel in a window on a laptop, against a real hub or the demo hub. The same
// fz_core session and fz_ui app as on the board; only the display, the touch (the mouse) and the
// network are the host's.
//
//   fz_sim --hub 192.168.1.20:8787            the hub on your network, as frame "wand-7zoll"
//   fz_sim --hub fernanzeiger.local:8787 --frame kueche-flur --profile wall-1280x800
//   fz_sim --demo                             no hub: the demo template and data
//   fz_sim --demo protocol/templates/kueche-flur.json --profile wall-1280x800
//
// Options: --zoom N scales the window. Close the window to quit.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "../e2e/net.h"
#include "../ui/demo.h"
#include "../ui/headless.h"
#include "fz/motion_doc.h"
#include "fz/ui/app.h"
#include "lvgl.h"

namespace {

std::int64_t mono_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::int64_t wall_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::uint32_t lvgl_tick() { return static_cast<std::uint32_t>(mono_ms()); }

// The socket to the hub on its own thread; what it hears goes into a queue the UI loop drains.
class HubLink {
 public:
  struct Heard {
    enum class Kind { Opened, Text, Closed } kind;
    std::string text;
  };

  HubLink(std::string host, int port) : host_(std::move(host)), port_(port) {}
  ~HubLink() { stop(); }

  void dial() {
    stop();
    reader_ = std::thread([this] {
      if (!socket_.open(host_, port_, "/frame", 0)) {
        push({Heard::Kind::Closed, {}});
        return;
      }
      push({Heard::Kind::Opened, {}});
      while (std::optional<std::string> text = socket_.receive_text()) push({Heard::Kind::Text, *text});
      push({Heard::Kind::Closed, {}});
    });
  }
  void send(const std::string& text) { socket_.send_text(text); }
  void hang_up() { socket_.shutdown(); }
  std::deque<Heard> take() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::deque<Heard> out;
    out.swap(heard_);
    return out;
  }

 private:
  void push(Heard h) {
    std::lock_guard<std::mutex> lock(mutex_);
    heard_.push_back(std::move(h));
  }
  void stop() {
    socket_.shutdown();
    if (reader_.joinable()) reader_.join();
    socket_.close();
  }

  std::string host_;
  int port_;
  net::WebSocket socket_;
  std::thread reader_;
  std::mutex mutex_;
  std::deque<Heard> heard_;
};

int usage() {
  std::fprintf(stderr,
               "usage: fz_sim (--hub HOST:PORT | --demo [TEMPLATE]) [--frame ID] [--profile ID] [--zoom N]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  std::string repo = FZ_REPO_ROOT;
  std::optional<std::string> hub_address, demo_template;
  std::string frame_id = "wand-7zoll", profile_id = "wall-1024x600";
  int zoom = 1;
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    auto next = [&]() -> std::optional<std::string> { return i + 1 < argc ? std::optional<std::string>(argv[++i]) : std::nullopt; };
    if (arg == "--hub") {
      hub_address = next();
      if (!hub_address) return usage();
    } else if (arg == "--demo") {
      demo_template = repo + "/clients/esp32/host/ui/demo-7zoll.json";
      if (i + 1 < argc && argv[i + 1][0] != '-') demo_template = argv[++i];
    } else if (arg == "--frame") {
      std::optional<std::string> v = next();
      if (!v) return usage();
      frame_id = *v;
    } else if (arg == "--profile") {
      std::optional<std::string> v = next();
      if (!v) return usage();
      profile_id = *v;
    } else if (arg == "--zoom") {
      std::optional<std::string> v = next();
      if (!v) return usage();
      zoom = std::max(1, std::atoi(v->c_str()));
    } else {
      return usage();
    }
  }
  if (hub_address.has_value() == demo_template.has_value()) return usage();
  const fz::model::Profile* profile = fz::model::Profiles::builtin().find(profile_id);
  if (profile == nullptr) {
    std::fprintf(stderr, "unknown profile %s\n", profile_id.c_str());
    return 2;
  }

  lv_init();
  lv_tick_set_cb(lvgl_tick);
  lv_display_t* display = lv_sdl_window_create(profile->width, profile->height);
  lv_sdl_window_set_zoom(display, static_cast<std::uint8_t>(zoom));
  lv_sdl_window_set_title(display, ("Fernanzeiger \xC2\xB7 " + frame_id).c_str());
  lv_sdl_mouse_create();

  std::unique_ptr<fz::ui::Fonts> fonts = host::load_fonts(repo);
  if (!fonts->complete()) {
    std::fprintf(stderr, "fonts not found under %s/design/fonts\n", repo.c_str());
    return 1;
  }
  std::vector<std::uint8_t> motion = host::read_file(repo + "/design/motion/assistant-motion.json");
  fz::client::Session session(demo::panel(frame_id, profile->width, profile->height));
  fz::ui::App app(session, *fonts, fz::motion::load_motion(std::string(motion.begin(), motion.end())),
                  fz::time::Zone::central_europe());
  app.attach(lv_screen_active());

  std::unique_ptr<HubLink> link;
  demo::Hub demo_hub;
  if (demo_template) {
    std::vector<std::uint8_t> text = host::read_file(*demo_template);
    if (text.empty()) {
      std::fprintf(stderr, "cannot read %s\n", demo_template->c_str());
      return 1;
    }
    demo::greet(session, demo_hub, std::string(text.begin(), text.end()), profile_id);
  } else {
    std::size_t colon = hub_address->rfind(':');
    if (colon == std::string::npos) return usage();
    link = std::make_unique<HubLink>(hub_address->substr(0, colon), std::atoi(hub_address->c_str() + colon + 1));
    session.begin_connect();
    link->dial();
  }

  std::optional<std::int64_t> dial_at;
  for (;;) {
    std::int64_t now = mono_ms();
    if (link) {
      for (HubLink::Heard& heard : link->take()) {
        if (heard.kind == HubLink::Heard::Kind::Opened) session.connection_opened();
        else if (heard.kind == HubLink::Heard::Kind::Text) session.on_text(heard.text);
        else session.connection_closed();
      }
      for (const fz::client::Action& action : session.take_actions()) {
        if (action.kind == fz::client::Action::Kind::Send) link->send(action.text);
        else if (action.kind == fz::client::Action::Kind::Close) link->hang_up();
        else dial_at = now + action.delay_ms;
      }
      if (dial_at && now >= *dial_at) {
        dial_at.reset();
        session.begin_connect();
        link->dial();
      }
    } else {
      session.take_actions();  // the demo hub does not answer
    }
    std::int64_t wait = app.tick(now, wall_ms());
    std::uint32_t timers = lv_timer_handler();
    wait = std::min<std::int64_t>({wait, static_cast<std::int64_t>(timers), 10});
    std::this_thread::sleep_for(std::chrono::milliseconds(std::max<std::int64_t>(wait, 1)));
  }
}
