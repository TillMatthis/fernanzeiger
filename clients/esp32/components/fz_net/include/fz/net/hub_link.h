// WebSocket transport for fz::client::Session: dials `/frame`, queues what it hears for the UI
// task, and carries out Send / Close from the session. Same shape as HubLink in fz_sim.
#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "esp_err.h"

namespace fz::net {

class HubLink {
 public:
  struct Heard {
    enum class Kind { Opened, Text, Binary, Closed } kind;
    std::string text;
    std::vector<std::uint8_t> bytes;  // Binary only: one assembled binary frame (speak PCM)
  };

  HubLink();
  ~HubLink();

  HubLink(const HubLink&) = delete;
  HubLink& operator=(const HubLink&) = delete;

  // Opens `ws://…/frame` (or wss). Replaces any open socket.
  esp_err_t dial(const std::string& ws_url);

  void send(const std::string& text);
  void hang_up();

  std::deque<Heard> take();

  bool connected() const;
  const std::string& url() const { return url_; }

 private:
  struct Impl;
  Impl* impl_;
  std::string url_;
};

}  // namespace fz::net
