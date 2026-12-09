// Brings the board onto the LAN and to the hub. Runs on its own FreeRTOS task (plan: core 0).
// The UI task drains events and feeds fz::client::Session — same contract as fz_sim.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "fz/net/config.h"
#include "fz/net/hub_link.h"

namespace fz::net {

enum class Phase {
  Idle,          // networking off or not started
  WifiConnecting,
  WifiFailed,    // keep the demo template
  Discovering,
  Dialing,
  Connected,
  Disconnected,  // will redial with session backoff
};

struct NetEvent {
  enum class Kind {
    Phase,
    HubOpened,
    HubText,
    HubBinary,
    HubClosed,
    TimeSynced,
  } kind = Kind::Phase;
  Phase phase = Phase::Idle;
  std::string text;
  std::vector<std::uint8_t> bytes;  // HubBinary only: speak PCM chunk
};

// Starts the net task. Safe to call once after NVS is up. With an empty SSID or net_enabled false,
// it stays Idle and the panel keeps the demo template.
void start(const DeviceConfig& config);

Phase phase();
std::optional<std::string> hub_url();
std::deque<NetEvent> take_events();

// Called from the UI when the session asks to Send / Close / Dial.
void send_text(const std::string& text);
void hang_up();
void dial_now();

}  // namespace fz::net
