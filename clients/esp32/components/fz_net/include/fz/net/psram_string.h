// Assemble large hub WebSocket text frames in PSRAM. Snapshot / config JSON is tens of KB; the
// default allocator still obeys CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL, but chunked growth and short
// lived copies were punching the internal heap. This buffer allocates only with SPIRAM caps.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "esp_heap_caps.h"

namespace fz::net {

class PsramAssemble {
 public:
  PsramAssemble() = default;
  PsramAssemble(const PsramAssemble&) = delete;
  PsramAssemble& operator=(const PsramAssemble&) = delete;
  PsramAssemble(PsramAssemble&& other) noexcept { *this = std::move(other); }
  PsramAssemble& operator=(PsramAssemble&& other) noexcept {
    if (this == &other) return *this;
    clear();
    data_ = other.data_;
    size_ = other.size_;
    cap_ = other.cap_;
    other.data_ = nullptr;
    other.size_ = other.cap_ = 0;
    return *this;
  }
  ~PsramAssemble() { clear(); }

  void clear() {
    if (data_ != nullptr) heap_caps_free(data_);
    data_ = nullptr;
    size_ = cap_ = 0;
  }

  bool reserve(std::size_t n) {
    if (n <= cap_) return true;
    char* p = static_cast<char*>(heap_caps_realloc(data_, n, kCaps));
    if (p == nullptr) return false;
    data_ = p;
    cap_ = n;
    return true;
  }

  bool append(const char* bytes, std::size_t n) {
    if (bytes == nullptr || n == 0) return true;
    if (size_ + n > cap_ && !reserve(grow_cap(size_ + n))) return false;
    std::memcpy(data_ + size_, bytes, n);
    size_ += n;
    return true;
  }

  // Copies into a std::string. For payloads above ALWAYSINTERNAL the string buffer is PSRAM.
  std::string take_string() {
    std::string out;
    if (size_ == 0) {
      clear();
      return out;
    }
    out.reserve(size_);
    out.assign(data_, size_);
    clear();
    return out;
  }

  // Binary take without a std::string bounce (audio PCM).
  std::vector<std::uint8_t> take_bytes() {
    std::vector<std::uint8_t> out;
    if (size_ == 0) {
      clear();
      return out;
    }
    out.resize(size_);
    std::memcpy(out.data(), data_, size_);
    clear();
    return out;
  }

  std::size_t size() const { return size_; }
  const char* data() const { return data_; }

 private:
  static constexpr std::uint32_t kCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

  static std::size_t grow_cap(std::size_t need) {
    std::size_t cap = 256;
    while (cap < need) {
      if (cap > (std::size_t(-1) / 2)) return need;
      cap *= 2;
    }
    return cap;
  }

  char* data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t cap_ = 0;
};

}  // namespace fz::net
