// Browse `_fernanzeiger._tcp` for a hub. Returns a `ws://` URL, or empty when none answered.
#pragma once

#include <cstdint>
#include <string>

namespace fz::net {

// Blocks up to `timeout_ms`. Prefers an IPv4 address; falls back to the first result.
std::string discover_hub(std::int32_t timeout_ms = 5000);

}  // namespace fz::net
