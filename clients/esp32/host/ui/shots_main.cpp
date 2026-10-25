// fz_shots: pictures of the panel on the host, for people to look at. It drives the real app
// with real touches against the demo hub and writes one PNG per scene.
//
//   fz_shots <out_dir>
//   fz_shots <out_dir> --pages <template.json> <frame_id> <profile> <prefix> [native]
//
// The second form shoots every page the rail shows of one template, and the overview.
#include <cstdio>
#include <string>

#include "stage.h"

namespace {

int written = 0;

void save(host::Stage& stage, const std::string& dir, const std::string& name) {
  std::string path = dir + "/" + name + ".png";
  if (pngio::write(path, stage.shoot())) {
    std::printf("%s\n", path.c_str());
    ++written;
  } else {
    std::fprintf(stderr, "cannot write %s\n", path.c_str());
  }
}

fz::proto::MessageShow message(const std::string& id, fz::proto::MessagePriority priority, fz::proto::MessageSurface surface,
                               const std::string& title, const std::string& text) {
  fz::proto::MessageShow m;
  m.id = id;
  m.title = title;
  m.text = text;
  m.priority = priority;
  m.surface = surface;
  m.sender = "agent";
  m.unread = 1;
  return m;
}

void seven_inch(const std::string& repo, const std::string& dir) {
  host::Stage s(repo, repo + "/clients/esp32/host/ui/demo-7zoll.json", "wand-7zoll-demo", "wall-1024x600");
  save(s, dir, "7in-01-home");
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  auto rail_tap = [&](std::size_t i) { s.tap((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2); };
  rail_tap(1);
  save(s, dir, "7in-02-licht");
  fz::model::Rect esstisch = s.rect(0, 0, 2, 2);
  s.tap(esstisch.left + 60, esstisch.top + 120);
  save(s, dir, "7in-03-dimmer");
  fz::model::Rect sheet = fz::client::panel::sheets(s.app().view().profile()).overlay;
  s.tap(sheet.left - 20, sheet.top + 20);
  auto decke = s.cell(2, 0);
  s.long_press(decke.first, decke.second);
  save(s, dir, "7in-04-details");
  s.tap(sheet.left - 20, sheet.top + 20);  // outside the sheet: closes it
  rail_tap(2);
  save(s, dir, "7in-05-klima");
  auto heat = s.cell(2, 0, 2, 2);
  s.tap(heat.first, heat.second);
  save(s, dir, "7in-06-heizung");
  s.tap(sheet.left - 20, sheet.top + 20);
  rail_tap(3);
  save(s, dir, "7in-07-woche");
  s.tap(rail.back().box.left + 20, rail.back().box.top + 20);
  save(s, dir, "7in-08-alles");
  rail_tap(0);
  s.session().on_text(s.hub().text(message("m1", fz::proto::MessagePriority::Normal, fz::proto::MessageSurface::Bubble,
                                           "Claude", "Die Waschmaschine ist fertig.\nW\xC3\xA4sche aufh\xC3\xA4ngen?")));
  s.settle(1500);
  save(s, dir, "7in-09-nachricht");
  s.session().on_text(s.hub().text(message("m2", fz::proto::MessagePriority::Critical, fz::proto::MessageSurface::Takeover,
                                           "Wassermelder K\xC3\xBC" "che", "Unter der Sp\xC3\xBCle ist Wasser.\nBitte nachsehen.")));
  s.settle(300);
  save(s, dir, "7in-10-alarm");
}

void real_seven_inch(const std::string& repo, const std::string& dir) {
  host::Stage s(repo, repo + "/protocol/templates/wand-7zoll.json", "wand-7zoll", "wall-1024x600");
  save(s, dir, "7in-wand-7zoll");
}

void real_seven_inch_portrait(const std::string& repo, const std::string& dir) {
  host::Stage s(repo, repo + "/protocol/templates/wand-7zoll-hochkant.json", "wand-7zoll-hochkant", "wall-600x1024");
  save(s, dir, "7in-wand-7zoll-hochkant");
}

// The same panel built from LVGL objects (fz_lv): the pictures to hold next to the drawn ones.
void native_portrait(const std::string& repo, const std::string& dir) {
  host::Stage s(repo, repo + "/protocol/templates/wand-7zoll-hochkant.json", "wand-7zoll-hochkant", "wall-600x1024", true);
  save(s, dir, "7in-native-01-home");
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  auto rail_tap = [&](std::size_t i) { s.tap((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2); };
  rail_tap(1);
  save(s, dir, "7in-native-02-licht");
  fz::model::Rect esstisch = s.rect(0, 0, 2, 2);
  s.tap(esstisch.left + 60, esstisch.top + 120);  // between the header and the pills: the dimmer sheet
  save(s, dir, "7in-native-04-dimmer");
  fz::model::Rect sheet = fz::client::panel::sheets(s.app().view().profile()).overlay;
  s.tap(sheet.left + 20, sheet.top - 20);  // above the sheet: closes it
  rail_tap(2);
  save(s, dir, "7in-native-05-klima");
  rail_tap(3);
  save(s, dir, "7in-native-06-woche");
  rail_tap(rail.size() - 1);
  s.settle(100);
  save(s, dir, "7in-native-07-overview");
  rail_tap(0);
  // the panel at rest: dozing, the night face, and woken at night
  s.settle(130000);
  save(s, dir, "7in-native-08-dozing");
  s.settle(200000);  // five minutes without a touch: asleep by day, the page stays (the backlight dims)
  save(s, dir, "7in-native-08b-asleep-by-day");
  fz::proto::Config night;
  night.night_mode = fz::proto::NightMode::On;
  night.profile = "wall-600x1024";
  s.session().on_text(s.hub().text(night));
  s.settle(6000);
  save(s, dir, "7in-native-09-night");
  s.session().on_text(s.hub().text(message("n1", fz::proto::MessagePriority::Normal, fz::proto::MessageSurface::Bubble,
                                           "Claude", "Die Waschmaschine ist fertig.")));
  s.settle(1500);
  save(s, dir, "7in-native-10-night-badge");
  s.tap(300, 500);  // the waking touch
  s.settle(2500);
  save(s, dir, "7in-native-11-woken-at-night");
  night.night_mode = fz::proto::NightMode::Off;
  s.session().on_text(s.hub().text(night));
  s.settle(1500);
  rail_tap(0);
  s.native()->set_eyes_half(true);
  s.settle(100);
  save(s, dir, "7in-native-03-home-half-eyes");
}

void seven_inch_portrait(const std::string& repo, const std::string& dir) {
  host::Stage s(repo, repo + "/clients/esp32/host/ui/demo-hochkant.json", "wand-hochkant-demo", "wall-600x1024");
  save(s, dir, "7in-hoch-01-home");
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  auto rail_tap = [&](std::size_t i) { s.tap((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2); };
  rail_tap(1);
  save(s, dir, "7in-hoch-02-licht");
  fz::model::Rect esstisch = s.rect(0, 0, 2, 2);
  s.tap(esstisch.left + 60, esstisch.top + 120);
  save(s, dir, "7in-hoch-03-dimmer");
  fz::model::Rect sheet = fz::client::panel::sheets(s.app().view().profile()).overlay;
  s.tap(sheet.left + 20, sheet.top - 20);  // above the sheet: closes it
  rail_tap(2);
  save(s, dir, "7in-hoch-04-klima");
  rail_tap(3);
  save(s, dir, "7in-hoch-05-woche");
  s.tap(rail.back().box.left + 20, rail.back().box.top + 20);
  save(s, dir, "7in-hoch-06-alles");
}

void android_panel(const std::string& repo, const std::string& dir) {
  host::Stage s(repo, repo + "/protocol/templates/kueche-flur.json", "kueche-flur", "wall-1280x800");
  save(s, dir, "10in-01-home");
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  auto rail_tap = [&](std::size_t i) { s.tap((rail[i].box.left + rail[i].box.right) / 2, (rail[i].box.top + rail[i].box.bottom) / 2); };
  rail_tap(1);
  save(s, dir, "10in-02-raeume");
  rail_tap(2);
  save(s, dir, "10in-03-kalender");
  s.tap(rail.back().box.left + 20, rail.back().box.top + 20);
  save(s, dir, "10in-04-alles");
}

}  // namespace

// Every page of one template, as the rail lists them, and the overview.
int every_page(const std::string& dir, const std::string& template_path, const std::string& frame_id, const std::string& profile,
               const std::string& prefix, bool native) {
  host::Stage s(FZ_REPO_ROOT, template_path, frame_id, profile, native);
  auto rail = fz::client::panel::rail(*s.app().nav().frame_template(), s.app().view().profile());
  for (std::size_t i = 0; i < rail.size(); ++i) {
    const auto& box = rail[i].box;
    s.tap((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    s.settle(200);
    save(s, dir, prefix + "-" + (rail[i].overview ? std::string("alles") : rail[i].page));
  }
  return written > 0 ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc == 7 || argc == 8) {
    if (std::string(argv[2]) != "--pages") {
      std::fprintf(stderr, "usage: fz_shots <out_dir> --pages <template.json> <frame_id> <profile> <prefix> [native]\n");
      return 2;
    }
    return every_page(argv[1], argv[3], argv[4], argv[5], argv[6], argc == 8 && std::string(argv[7]) == "native");
  }
  if (argc != 2) {
    std::fprintf(stderr, "usage: fz_shots <out_dir> [--pages <template.json> <frame_id> <profile> <prefix> [native]]\n");
    return 2;
  }
  std::string repo = FZ_REPO_ROOT, dir = argv[1];
  seven_inch(repo, dir);
  real_seven_inch(repo, dir);
  real_seven_inch_portrait(repo, dir);
  native_portrait(repo, dir);
  seven_inch_portrait(repo, dir);
  android_panel(repo, dir);
  return written == 34 ? 0 : 1;
}
