// Hub address helpers shared by the board and the host tools. Port of HubAddress.kt:
// mDNS type `_fernanzeiger._tcp`, a saved manual `ws://` / `wss://` URL wins over discovery.
#pragma once

#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace fz::hub {

constexpr const char* kServiceType = "_fernanzeiger._tcp";
constexpr const char* kDefaultPath = "/frame";
constexpr int kDefaultPort = 8787;

inline std::string trim(std::string_view in) {
  while (!in.empty() && std::isspace(static_cast<unsigned char>(in.front()))) in.remove_prefix(1);
  while (!in.empty() && std::isspace(static_cast<unsigned char>(in.back()))) in.remove_suffix(1);
  return std::string(in);
}

inline std::string normalize_type(std::string type) {
  type = trim(type);
  while (!type.empty() && type.back() == '.') type.pop_back();
  constexpr std::string_view kLocal = ".local";
  if (type.size() >= kLocal.size() && type.compare(type.size() - kLocal.size(), kLocal.size(), kLocal) == 0) {
    type.resize(type.size() - kLocal.size());
  }
  return type;
}

inline bool same_service_type(std::string_view actual) {
  return normalize_type(std::string(actual)) == normalize_type(kServiceType);
}

inline std::string websocket_url(const std::string& host, int port, const std::string& path = kDefaultPath) {
  std::string formatted = host;
  if (host.find(':') != std::string::npos && host.front() != '[') formatted = "[" + host + "]";
  std::string normalized = path.empty() ? kDefaultPath : path;
  if (normalized.front() != '/') normalized.insert(normalized.begin(), '/');
  return "ws://" + formatted + ":" + std::to_string(port) + normalized;
}

// A non-blank manual URL is used as written. Otherwise the discovered URL.
inline std::optional<std::string> choose(const std::optional<std::string>& manual,
                                         const std::optional<std::string>& discovered) {
  std::string saved = manual ? trim(*manual) : std::string();
  if (!saved.empty()) return saved;
  std::string found = discovered ? trim(*discovered) : std::string();
  if (found.empty()) return std::nullopt;
  return found;
}

// Empty means "discover". Anything else must be ws:// or wss://.
inline bool is_manual_url(std::string_view value) {
  std::string trimmed = trim(value);
  return trimmed.empty() || trimmed.rfind("ws://", 0) == 0 || trimmed.rfind("wss://", 0) == 0;
}

struct ParsedUrl {
  std::string host;
  int port = kDefaultPort;
  std::string path = kDefaultPath;
  bool tls = false;
};

// Parses `ws://host:port/path` or `wss://…`. IPv6 in brackets. False when the scheme is wrong or
// the host is missing.
inline bool parse_ws_url(std::string_view raw, ParsedUrl* out) {
  if (out == nullptr) return false;
  std::string url = trim(raw);
  bool tls = false;
  if (url.rfind("wss://", 0) == 0) {
    tls = true;
    url.erase(0, 6);
  } else if (url.rfind("ws://", 0) == 0) {
    url.erase(0, 5);
  } else {
    return false;
  }
  if (url.empty()) return false;

  std::string host;
  std::string rest;
  if (url.front() == '[') {
    auto end = url.find(']');
    if (end == std::string::npos) return false;
    host = url.substr(1, end - 1);
    rest = url.substr(end + 1);
  } else {
    auto slash = url.find('/');
    auto colon = url.find(':');
    if (colon != std::string::npos && (slash == std::string::npos || colon < slash)) {
      host = url.substr(0, colon);
      rest = url.substr(colon);
    } else if (slash != std::string::npos) {
      host = url.substr(0, slash);
      rest = url.substr(slash);
    } else {
      host = url;
      rest.clear();
    }
  }
  if (host.empty()) return false;

  int port = tls ? 443 : kDefaultPort;
  std::string path = kDefaultPath;
  if (!rest.empty() && rest.front() == ':') {
    rest.erase(0, 1);
    auto slash = rest.find('/');
    std::string port_text = slash == std::string::npos ? rest : rest.substr(0, slash);
    if (port_text.empty()) return false;
    port = std::atoi(port_text.c_str());
    if (port <= 0) return false;
    if (slash != std::string::npos) path = rest.substr(slash);
  } else if (!rest.empty() && rest.front() == '/') {
    path = rest;
  }
  if (path.empty() || path.front() != '/') path = kDefaultPath;

  out->host = std::move(host);
  out->port = port;
  out->path = std::move(path);
  out->tls = tls;
  return true;
}

}  // namespace fz::hub
