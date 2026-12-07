// fz_reel: the frames of a short film of the panel on the host, for the README. It drives the real
// app against the demo hub: the assistant goes through a few moods and a message arrives, one PNG
// per 33 ms frame, and marks.txt names the frame that shows each mood best. ffmpeg turns the frames
// into an animation (docs/media/build.py).
//
//   fz_reel <out_dir>
#include <cstdio>
#include <string>

#include "stage.h"

namespace {

int written = 0;
std::string marks;

// Remember the frame `percent` of the way through the next `ms` as the picture of `name`.
void mark(const char* name, int ms, int percent) {
  marks += std::string(name) + " " + std::to_string(written + ms * percent / 100 / 33) + "\n";
}

void film(host::Stage& stage, const std::string& dir, int ms) {
  for (int t = 0; t < ms; t += 33) {
    stage.settle(33);
    char name[32];
    std::snprintf(name, sizeof name, "/%04d.png", written);
    if (!pngio::write(dir + name, stage.shoot())) {
      std::fprintf(stderr, "cannot write %s%s\n", dir.c_str(), name);
      return;
    }
    ++written;
  }
}

void cue(host::Stage& stage, const char* preset, const char* sequence = nullptr) {
  fz::proto::Assistant a;
  if (preset) a.preset = preset;
  if (sequence) a.sequence = sequence;
  stage.session().on_text(stage.hub().text(a));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: fz_reel <out_dir>\n");
    return 2;
  }
  const std::string repo = FZ_REPO_ROOT;
  const std::string dir = argv[1];
  host::Stage s(repo, repo + "/protocol/templates/wand-7zoll-hochkant.json", "wand-7zoll-hochkant", "wall-600x1024");

  mark("neutral", 700, 50);
  film(s, dir, 700);
  cue(s, nullptr, "blink");
  film(s, dir, 600);
  cue(s, nullptr, "look_around");
  mark("looking", 2400, 55);
  film(s, dir, 2400);
  cue(s, "freut_sich");
  mark("happy", 1500, 40);
  film(s, dir, 1500);
  cue(s, "zwinkern");
  mark("wink", 1400, 50);
  film(s, dir, 1400);
  cue(s, "denkt_laedt");
  mark("thinking", 1800, 60);
  film(s, dir, 1800);
  cue(s, "wach_neutral");
  film(s, dir, 500);

  fz::proto::MessageShow m;
  m.id = "reel";
  m.title = "Claude";
  m.text = "Die Waschmaschine ist fertig.\nW\xC3\xA4sche aufh\xC3\xA4ngen?";
  m.priority = fz::proto::MessagePriority::Normal;
  m.surface = fz::proto::MessageSurface::Bubble;
  m.sender = "agent";
  m.unread = 1;
  s.session().on_text(s.hub().text(m));
  film(s, dir, 3200);

  if (FILE* f = std::fopen((dir + "/marks.txt").c_str(), "w")) {
    std::fputs(marks.c_str(), f);
    std::fclose(f);
  }
  std::printf("%d frames in %s\n", written, dir.c_str());
  return 0;
}
