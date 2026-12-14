#include "fz/audio/voice_ctrl.h"

#include <cstdio>
#include <string>

#include "fz/hub_address.h"
#include "fz/json.h"

namespace fz::audio {
namespace {

std::string json_escape(std::string_view in) {
  std::string out;
  out.reserve(in.size() + 8);
  for (char c : in) {
    switch (c) {
      case '\\':
        out += "\\\\";
        break;
      case '"':
        out += "\\\"";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out.push_back(c);
        break;
    }
  }
  return out;
}

}  // namespace

std::string make_start(std::string_view cause) {
  return std::string("{\"t\":\"start\",\"cause\":\"") + json_escape(cause) + "\"}";
}

std::string make_end_of_speech() { return "{\"t\":\"end_of_speech\"}"; }

std::string make_playback_done() { return "{\"t\":\"playback_done\"}"; }

std::string make_auth(std::string_view token) {
  return std::string("{\"t\":\"auth\",\"token\":\"") + json_escape(token) + "\"}";
}

bool parse_ctrl(std::string_view json, CtrlMessage* out) {
  if (out == nullptr) return false;
  *out = CtrlMessage{};
  fz::json::ParseResult parsed = fz::json::parse(json);
  if (!parsed.ok || !parsed.value.is_object()) return false;
  const fz::json::Value* t = parsed.value.find("t");
  if (t == nullptr || !t->is_string()) return false;
  const std::string name = fz::to_std(t->as_string());
  if (name == "start") {
    out->kind = CtrlKind::Start;
    if (const fz::json::Value* c = parsed.value.find("cause"); c && c->is_string()) {
      out->cause = fz::to_std(c->as_string());
    }
  } else if (name == "end_of_speech") {
    out->kind = CtrlKind::EndOfSpeech;
  } else if (name == "playback_start") {
    out->kind = CtrlKind::PlaybackStart;
    if (const fz::json::Value* r = parsed.value.find("rate"); r && r->is_number()) {
      out->rate = static_cast<std::uint32_t>(r->as_double());
    }
    if (const fz::json::Value* text = parsed.value.find("text"); text && text->is_string()) {
      out->text = fz::to_std(text->as_string());
    }
    if (const fz::json::Value* tr = parsed.value.find("transcript"); tr && tr->is_string()) {
      out->transcript = fz::to_std(tr->as_string());
    }
  } else if (name == "playback_done") {
    out->kind = CtrlKind::PlaybackDone;
  } else if (name == "mode") {
    out->kind = CtrlKind::Mode;
    if (const fz::json::Value* m = parsed.value.find("mode"); m && m->is_string()) {
      out->mode = fz::to_std(m->as_string());
    }
  } else if (name == "error") {
    out->kind = CtrlKind::Error;
    if (const fz::json::Value* text = parsed.value.find("text"); text && text->is_string()) {
      out->text = fz::to_std(text->as_string());
    }
  } else {
    out->kind = CtrlKind::Unknown;
  }
  return true;
}

std::optional<std::string> audio_websocket_url(std::string_view frame_ws_url, std::string_view token,
                                               std::string_view frame_id,
                                               std::string_view frame_token) {
  if (frame_id.empty()) return std::nullopt;
  // With a paired frame token the secret never goes into the URL (logs!); it is
  // sent in-band after connect. Legacy: the shared audio token in the query.
  if (frame_token.empty() && token.empty()) return std::nullopt;
  fz::hub::ParsedUrl parsed;
  if (!fz::hub::parse_ws_url(frame_ws_url, &parsed)) return std::nullopt;
  char query[512];
  if (frame_token.empty()) {
    std::snprintf(query, sizeof(query), "/audio?token=%.*s&frame_id=%.*s",
                  static_cast<int>(token.size()), token.data(), static_cast<int>(frame_id.size()),
                  frame_id.data());
  } else {
    std::snprintf(query, sizeof(query), "/audio?frame_id=%.*s",
                  static_cast<int>(frame_id.size()), frame_id.data());
  }
  std::string host = parsed.host;
  if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
  const char* scheme = parsed.tls ? "wss://" : "ws://";
  return std::string(scheme) + host + ":" + std::to_string(parsed.port) + query;
}

void stereo_to_mono(const std::int16_t* stereo, std::size_t stereo_samples, std::int16_t* mono_out) {
  const std::size_t frames = stereo_samples / 2;
  for (std::size_t i = 0; i < frames; ++i) {
    const int sum = static_cast<int>(stereo[i * 2]) + static_cast<int>(stereo[i * 2 + 1]);
    mono_out[i] = static_cast<std::int16_t>(sum / 2);
  }
}

void mono_to_stereo(const std::int16_t* mono, std::size_t mono_samples, std::int16_t* stereo_out) {
  for (std::size_t i = 0; i < mono_samples; ++i) {
    stereo_out[i * 2] = mono[i];
    stereo_out[i * 2 + 1] = mono[i];
  }
}

std::uint32_t mean_abs_s16(const std::int16_t* samples, std::size_t count) {
  if (samples == nullptr || count == 0) return 0;
  std::uint64_t sum = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const std::int32_t v = samples[i];
    sum += static_cast<std::uint32_t>(v < 0 ? -v : v);
  }
  return static_cast<std::uint32_t>(sum / count);
}

bool EnergyVad::on_chunk(const std::int16_t* mono, std::size_t samples) {
  ++chunks_seen;
  const std::uint32_t level = mean_abs_s16(mono, samples);
  const std::uint32_t enter = speech_enter;
  const std::uint32_t leave = speech_leave < enter ? speech_leave : enter;

  // Above enter → speech. After speech has started, stay in speech until below leave.
  if (level >= enter || (heard_speech && level >= leave)) {
    heard_speech = true;
    ++speech_chunks;
    silence_after_speech = 0;
    return false;
  }
  if (!heard_speech) return false;
  ++silence_after_speech;
  return speech_chunks >= min_speech_chunks && silence_after_speech >= silence_chunks_end &&
         chunks_seen >= min_chunks_before_end;
}

}  // namespace fz::audio
