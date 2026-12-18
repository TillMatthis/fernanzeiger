// Device settings for the board: Wi-Fi, hub URL, frame_id. Kconfig defaults, then NVS overrides.
#pragma once

#include <string>

namespace fz::net {

struct DeviceConfig {
  std::string wifi_ssid;
  std::string wifi_password;
  std::string hub_url;   // empty: discover via mDNS
  std::string frame_id;
  std::string frame_token;  // token the hub issued after pairing; empty: not paired yet
  std::string audio_token;  // empty: no `/audio` (tap-to-talk off)
  std::string api_token;    // bearer for /api/v1 (firmware OTA); empty: no auth header
  int audio_listen_ms = 8000;
  int brightness = 100;      // backlight percent; NVS key fz/bright
  bool net_enabled = true;
};

// Reads NVS namespace "fz". Missing keys keep the Kconfig defaults. Always succeeds with something
// usable; an empty SSID means "stay on the demo template".
DeviceConfig load_config();

// Writes the fields that are set (non-empty strings). Used by bring-up notes and later by on-device
// settings. False when NVS rejects the write.
bool save_config(const DeviceConfig& config);

// Erases the stored Wi-Fi credentials and hub URL (NVS keys), so the next boot starts unconfigured
// (BLE provisioning / demo). Returns false when NVS rejects the erase.
bool clear_wifi_config();

}  // namespace fz::net
