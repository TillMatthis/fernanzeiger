// A small blocking WebSocket client and HTTP helper over POSIX sockets, for the end-to-end check
// and the simulator against a real hub. Host only; not part of the firmware.
#pragma once

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace net {

// A connected TCP socket to a host name or address, or -1. Reads time out after `timeout_s`
// seconds (0: never).
inline int connect_to(const std::string& host, int port, int timeout_s = 5) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* found = nullptr;
  if (::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) != 0) return -1;
  int fd = -1;
  for (addrinfo* a = found; a != nullptr && fd < 0; a = a->ai_next) {
    fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (fd >= 0 && ::connect(fd, a->ai_addr, a->ai_addrlen) != 0) {
      ::close(fd);
      fd = -1;
    }
  }
  ::freeaddrinfo(found);
  if (fd < 0) return -1;
  timeval tv{timeout_s, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  return fd;
}

inline bool write_all(int fd, const void* data, std::size_t size) {
  const char* p = static_cast<const char*>(data);
  while (size > 0) {
    ssize_t n = ::send(fd, p, size, MSG_NOSIGNAL);
    if (n <= 0) return false;
    p += n;
    size -= static_cast<std::size_t>(n);
  }
  return true;
}

inline bool read_exact(int fd, void* out, std::size_t size) {
  char* p = static_cast<char*>(out);
  while (size > 0) {
    ssize_t n = ::recv(fd, p, size, 0);
    if (n <= 0) return false;
    p += n;
    size -= static_cast<std::size_t>(n);
  }
  return true;
}

inline std::string base64(const std::vector<std::uint8_t>& in) {
  static const char* kTable = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (std::size_t i = 0; i < in.size(); i += 3) {
    std::uint32_t v = static_cast<std::uint32_t>(in[i]) << 16;
    if (i + 1 < in.size()) v |= static_cast<std::uint32_t>(in[i + 1]) << 8;
    if (i + 2 < in.size()) v |= in[i + 2];
    out += kTable[(v >> 18) & 63];
    out += kTable[(v >> 12) & 63];
    out += i + 1 < in.size() ? kTable[(v >> 6) & 63] : '=';
    out += i + 2 < in.size() ? kTable[v & 63] : '=';
  }
  return out;
}

class WebSocket {
 public:
  ~WebSocket() { close(); }

  bool open(const std::string& host, int port, const std::string& path, int timeout_s = 5) {
    fd_ = connect_to(host, port, timeout_s);
    if (fd_ < 0) return false;
    std::mt19937 rng(std::random_device{}());
    std::vector<std::uint8_t> nonce(16);
    for (auto& b : nonce) b = static_cast<std::uint8_t>(rng());
    std::string request = "GET " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) +
                          "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " +
                          base64(nonce) + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
    if (!write_all(fd_, request.data(), request.size())) return false;
    std::string head;
    char c;
    while (head.size() < 8192 && ::recv(fd_, &c, 1, 0) == 1) {
      head += c;
      if (head.size() >= 4 && head.compare(head.size() - 4, 4, "\r\n\r\n") == 0) break;
    }
    return head.rfind("HTTP/1.1 101", 0) == 0;
  }

  bool send_text(const std::string& text) {
    std::vector<std::uint8_t> frame = {0x81};
    std::size_t n = text.size();
    if (n < 126) {
      frame.push_back(static_cast<std::uint8_t>(0x80 | n));
    } else if (n < 65536) {
      frame.push_back(0x80 | 126);
      frame.push_back(static_cast<std::uint8_t>(n >> 8));
      frame.push_back(static_cast<std::uint8_t>(n));
    } else {
      frame.push_back(0x80 | 127);
      for (int shift = 56; shift >= 0; shift -= 8) frame.push_back(static_cast<std::uint8_t>(n >> shift));
    }
    std::uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
    frame.insert(frame.end(), mask, mask + 4);
    for (std::size_t i = 0; i < n; ++i) frame.push_back(static_cast<std::uint8_t>(text[i]) ^ mask[i % 4]);
    return write_all(fd_, frame.data(), frame.size());
  }

  // The next text frame, or nullopt on close, error or timeout. Answers pings.
  std::optional<std::string> receive_text() {
    for (;;) {
      std::uint8_t head[2];
      if (!read_exact(fd_, head, 2)) return std::nullopt;
      std::uint8_t opcode = head[0] & 0x0F;
      std::uint64_t length = head[1] & 0x7F;
      if (length == 126) {
        std::uint8_t ext[2];
        if (!read_exact(fd_, ext, 2)) return std::nullopt;
        length = (static_cast<std::uint64_t>(ext[0]) << 8) | ext[1];
      } else if (length == 127) {
        std::uint8_t ext[8];
        if (!read_exact(fd_, ext, 8)) return std::nullopt;
        length = 0;
        for (std::uint8_t b : ext) length = (length << 8) | b;
      }
      std::string payload(length, '\0');
      if (length > 0 && !read_exact(fd_, payload.data(), length)) return std::nullopt;
      if (opcode == 0x1) return payload;
      if (opcode == 0x8) return std::nullopt;
      if (opcode == 0x9) send_control(0x8A, payload);
    }
  }

  void close() {
    if (fd_ >= 0) {
      send_control(0x88, std::string());
      ::close(fd_);
      fd_ = -1;
    }
  }

  // Ends a receive_text() blocked on another thread; close() afterwards.
  void shutdown() {
    if (fd_ >= 0) ::shutdown(fd_, SHUT_RDWR);
  }

 private:
  void send_control(std::uint8_t first, const std::string& payload) {
    std::vector<std::uint8_t> frame = {first, static_cast<std::uint8_t>(0x80 | payload.size())};
    std::uint8_t mask[4] = {1, 2, 3, 4};
    frame.insert(frame.end(), mask, mask + 4);
    for (std::size_t i = 0; i < payload.size(); ++i) frame.push_back(static_cast<std::uint8_t>(payload[i]) ^ mask[i % 4]);
    write_all(fd_, frame.data(), frame.size());
  }

  int fd_ = -1;
};

struct HttpResponse {
  int status = 0;
  std::string body;
};

// One request, Connection: close. `bearer` and `body` may be empty.
inline HttpResponse http(const std::string& host, int port, const std::string& method, const std::string& path,
                         const std::string& bearer, const std::string& body) {
  HttpResponse out;
  int fd = connect_to(host, port);
  if (fd < 0) return out;
  std::string request = method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n";
  if (!bearer.empty()) request += "Authorization: Bearer " + bearer + "\r\n";
  if (!body.empty()) request += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  request += "\r\n" + body;
  if (write_all(fd, request.data(), request.size())) {
    std::string raw;
    char buf[4096];
    ssize_t n;
    while ((n = ::recv(fd, buf, sizeof buf, 0)) > 0) raw.append(buf, static_cast<std::size_t>(n));
    if (raw.rfind("HTTP/1.1 ", 0) == 0) out.status = std::atoi(raw.c_str() + 9);
    auto split = raw.find("\r\n\r\n");
    if (split != std::string::npos) out.body = raw.substr(split + 4);
  }
  ::close(fd);
  return out;
}

}  // namespace net
