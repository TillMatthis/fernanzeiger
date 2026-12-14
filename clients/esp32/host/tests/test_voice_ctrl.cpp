#include "doctest.h"
#include "fz/audio/voice_ctrl.h"

using namespace fz::audio;

TEST_CASE("voice_ctrl: start / end / playback_done builders") {
  CHECK(make_start("tap") == "{\"t\":\"start\",\"cause\":\"tap\"}");
  CHECK(make_end_of_speech() == "{\"t\":\"end_of_speech\"}");
  CHECK(make_playback_done() == "{\"t\":\"playback_done\"}");
}

TEST_CASE("voice_ctrl: parses hub playback_start") {
  CtrlMessage m;
  REQUIRE(parse_ctrl(
      R"({"t":"playback_start","rate":22050,"transcript":"Licht aus","text":"Okay"})", &m));
  CHECK(m.kind == CtrlKind::PlaybackStart);
  CHECK(m.rate == 22050);
  CHECK(m.transcript == "Licht aus");
  CHECK(m.text == "Okay");
}

TEST_CASE("voice_ctrl: audio url from frame ws") {
  auto url = audio_websocket_url("ws://192.0.2.103:8787/frame", "dev-audio-token",
                                 "wand-7zoll-hochkant");
  REQUIRE(url);
  CHECK(*url ==
        "ws://192.0.2.103:8787/audio?token=dev-audio-token&frame_id=wand-7zoll-hochkant");
  CHECK_FALSE(audio_websocket_url("ws://h/frame", "", "id"));
  CHECK_FALSE(audio_websocket_url("not-a-url", "tok", "id"));
}

TEST_CASE("voice_ctrl: with a paired frame token the URL carries no secret and auth goes in-band") {
  auto url = audio_websocket_url("ws://192.0.2.103:8787/frame", "", "wand-7zoll-hochkant",
                                 "frame-token-123");
  REQUIRE(url);
  CHECK(*url == "ws://192.0.2.103:8787/audio?frame_id=wand-7zoll-hochkant");
  CHECK(make_auth("frame-token-123") == "{\"t\":\"auth\",\"token\":\"frame-token-123\"}");
  // Legacy: shared audio token in the query when there is no frame token.
  auto legacy = audio_websocket_url("ws://192.0.2.103:8787/frame", "dev-audio-token", "id");
  REQUIRE(legacy);
  CHECK(*legacy == "ws://192.0.2.103:8787/audio?token=dev-audio-token&frame_id=id");
}

TEST_CASE("voice_ctrl: stereo mono round trip") {
  const std::int16_t stereo[] = {100, 200, -100, -50};
  std::int16_t mono[2] = {};
  stereo_to_mono(stereo, 4, mono);
  CHECK(mono[0] == 150);
  CHECK(mono[1] == -75);
  std::int16_t back[4] = {};
  mono_to_stereo(mono, 2, back);
  CHECK(back[0] == 150);
  CHECK(back[1] == 150);
  CHECK(back[2] == -75);
  CHECK(back[3] == -75);
}

TEST_CASE("voice_ctrl: energy VAD ends after speech then silence") {
  EnergyVad vad;
  vad.min_speech_chunks = 2;
  vad.silence_chunks_end = 2;
  vad.min_chunks_before_end = 4;
  vad.speech_enter = 500;
  vad.speech_leave = 300;

  std::int16_t quiet[8] = {};
  std::int16_t loud[8];
  for (auto& s : loud) s = 2000;

  CHECK_FALSE(vad.on_chunk(quiet, 8));
  CHECK_FALSE(vad.on_chunk(loud, 8));
  CHECK_FALSE(vad.on_chunk(loud, 8));
  CHECK_FALSE(vad.on_chunk(quiet, 8));
  CHECK(vad.on_chunk(quiet, 8));
  CHECK(vad.heard_speech);
  CHECK(vad.speech_chunks >= 2);
}

TEST_CASE("voice_ctrl: EnergyVad defaults are patient for mid-phrase pauses") {
  EnergyVad vad;
  // ~400 ms speech floor, ~900 ms trailing silence at 100 ms chunks (EOS phase A).
  CHECK(vad.min_speech_chunks == 4);
  CHECK(vad.silence_chunks_end == 9);
  CHECK(vad.min_chunks_before_end == 8);
  CHECK(vad.speech_enter == 800);
  CHECK(vad.speech_leave == 550);
  CHECK(vad.speech_leave < vad.speech_enter);
}

TEST_CASE("voice_ctrl: EnergyVad hysteresis ignores mid-phrase dips") {
  EnergyVad vad;
  vad.min_speech_chunks = 2;
  vad.silence_chunks_end = 3;
  vad.min_chunks_before_end = 4;
  vad.speech_enter = 800;
  vad.speech_leave = 500;

  std::int16_t loud[8];
  std::int16_t mid[8];
  std::int16_t quiet[8] = {};
  for (auto& s : loud) s = 2000;
  for (auto& s : mid) s = 600;  // between leave and enter

  CHECK_FALSE(vad.on_chunk(loud, 8));
  CHECK_FALSE(vad.on_chunk(loud, 8));
  // Dip above leave must not start the silence counter.
  CHECK_FALSE(vad.on_chunk(mid, 8));
  CHECK_FALSE(vad.on_chunk(mid, 8));
  CHECK(vad.silence_after_speech == 0);
  CHECK_FALSE(vad.on_chunk(quiet, 8));
  CHECK_FALSE(vad.on_chunk(quiet, 8));
  CHECK(vad.on_chunk(quiet, 8));
}
