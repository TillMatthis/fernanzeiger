// Built-in samples and the one-shot mixer. Catalog: design/sounds/sounds.json.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "doctest.h"
#include "fz/audio/mixer.h"
#include "fz/audio/sound.h"
#include "fz/json.h"
#include "support.h"

using namespace fz::audio;

TEST_CASE("audio catalog matches design/sounds/sounds.json") {
  auto parsed = fz::json::parse(support::read(support::repo("design/sounds/sounds.json")));
  REQUIRE_MESSAGE(parsed.ok, parsed.error);
  const fz::json::Value* sounds = parsed.value.find("sounds");
  REQUIRE(sounds != nullptr);
  CHECK(sounds->items().size() == builtin_sample_count());
  CHECK(parsed.value.find("sample_rate")->as_double() == kSampleRate);

  for (const fz::json::Value& entry : sounds->items()) {
    const std::string id = fz::to_std(entry.find("id")->as_string());
    SoundId sid = parse_sound_name(id.c_str());
    REQUIRE_MESSAGE(sid != SoundId::None, id);
    const Sample* sample = builtin_sample(sid);
    REQUIRE(sample != nullptr);
    CHECK(sample->name == id);
    CHECK(sample->frames == static_cast<std::size_t>(entry.find("frames")->as_double()));
    CHECK(sample->priority == static_cast<int>(entry.find("priority")->as_double()));
    CHECK(sample->pcm != nullptr);
    // Embedded bytes match the file on disk.
    const std::string path = support::repo("design/sounds/" + fz::to_std(entry.find("file")->as_string()));
    const std::string raw = support::read(path);
    REQUIRE(raw.size() == sample->frames * 2);
    CHECK(std::memcmp(raw.data(), sample->pcm, raw.size()) == 0);
  }
}

TEST_CASE("audio message priority defaults") {
  auto parsed = fz::json::parse(support::read(support::repo("design/sounds/sounds.json")));
  REQUIRE(parsed.ok);
  const fz::json::Value* defaults = parsed.value.find("message_defaults");
  REQUIRE(defaults != nullptr);
  CHECK(sound_for_message_priority("info") == parse_sound_name(defaults->find("info")->as_string().c_str()));
  CHECK(sound_for_message_priority("normal") == parse_sound_name(defaults->find("normal")->as_string().c_str()));
  CHECK(sound_for_message_priority("important") ==
        parse_sound_name(defaults->find("important")->as_string().c_str()));
  CHECK(sound_for_message_priority("critical") ==
        parse_sound_name(defaults->find("critical")->as_string().c_str()));
  CHECK(sound_name(SoundId::None) == std::string("none"));
  CHECK(parse_sound_name("nope") == SoundId::None);
}

TEST_CASE("audio mixer plays, scales volume, and ends") {
  Mixer mix;
  mix.set_volume(50);
  REQUIRE(mix.play(SoundId::Tick));
  CHECK(mix.busy());
  CHECK(mix.current() == SoundId::Tick);

  const Sample* tick = builtin_sample(SoundId::Tick);
  REQUIRE(tick != nullptr);
  std::vector<std::int16_t> buf(tick->frames + 8);
  const std::size_t got = mix.render(buf.data(), buf.size());
  CHECK(got == tick->frames);
  CHECK_FALSE(mix.busy());
  // First frame is scaled by volume; trailing frames are silence.
  const std::int32_t expected = (static_cast<std::int32_t>(tick->pcm[0]) * 50) / 100;
  CHECK(buf[0] == static_cast<std::int16_t>(expected));
  CHECK(buf[tick->frames] == 0);
}

TEST_CASE("audio mixer priority and quiet hours") {
  Mixer mix;
  REQUIRE(mix.play(SoundId::Soft));
  CHECK_FALSE(mix.play(SoundId::Tick));  // lower priority dropped
  CHECK(mix.current() == SoundId::Soft);
  REQUIRE(mix.play(SoundId::Alarm));  // higher preempts
  CHECK(mix.current() == SoundId::Alarm);

  mix.stop();
  mix.set_quiet_hours(true);
  CHECK_FALSE(mix.play(SoundId::Listen));
  CHECK_FALSE(mix.play(SoundId::Soft));
  CHECK_FALSE(mix.play(SoundId::Chime));
  REQUIRE(mix.play(SoundId::Alarm));
  CHECK(mix.current() == SoundId::Alarm);
}

TEST_CASE("audio samples are not silent") {
  for (std::size_t i = 0; i < builtin_sample_count(); ++i) {
    const Sample& s = builtin_samples()[i];
    double energy = 0;
    for (std::size_t f = 0; f < s.frames; ++f) {
      const double v = s.pcm[f] / 32768.0;
      energy += v * v;
    }
    CHECK_MESSAGE(energy > 0.001, s.name);
  }
}
