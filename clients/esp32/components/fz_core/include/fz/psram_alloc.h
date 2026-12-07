// PSRAM-backed allocator for protocol JSON / entity strings (Phase F item 3).
// On ESP32 the panel's INTERNAL DRAM is reserved for SDIO/I2S DMA; tiny malloc crumbs from
// json::Value and lasting entity ids must not refill it. Host builds use ordinary malloc so the
// same types compile in fz_tests.
#pragma once

#include <cstddef>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

namespace fz {

inline void* psram_malloc(std::size_t bytes) {
  if (bytes == 0) bytes = 1;
#ifdef ESP_PLATFORM
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (p == nullptr) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
  return p;
#else
  return std::malloc(bytes);
#endif
}

inline void* psram_realloc(void* p, std::size_t bytes) {
  if (bytes == 0) bytes = 1;
#ifdef ESP_PLATFORM
  void* n = heap_caps_realloc(p, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (n == nullptr && p == nullptr) n = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
  return n;
#else
  return std::realloc(p, bytes);
#endif
}

inline void psram_free(void* p) noexcept {
  if (p == nullptr) return;
#ifdef ESP_PLATFORM
  heap_caps_free(p);
#else
  std::free(p);
#endif
}

template <typename T>
class PsramAllocator {
 public:
  using value_type = T;

  PsramAllocator() noexcept = default;
  template <typename U>
  PsramAllocator(const PsramAllocator<U>&) noexcept {}

  T* allocate(std::size_t n) {
    // ESP-IDF builds with -fno-exceptions; abort instead of throw std::bad_alloc.
    if (n > std::numeric_limits<std::size_t>::max() / sizeof(T)) std::abort();
    void* p = psram_malloc(n * sizeof(T));
    if (p == nullptr) std::abort();
    return static_cast<T*>(p);
  }

  void deallocate(T* p, std::size_t) noexcept { psram_free(p); }

  template <typename U>
  bool operator==(const PsramAllocator<U>&) const noexcept {
    return true;
  }
  template <typename U>
  bool operator!=(const PsramAllocator<U>&) const noexcept {
    return false;
  }
};

// Protocol / JSON string. Heap lives in PSRAM on ESP. Different allocator from std::string — use
// to_std() / to_psram() at the boundary. Compares with string literals via basic_string ops.
using String = std::basic_string<char, std::char_traits<char>, PsramAllocator<char>>;

inline String to_psram(std::string_view v) { return String(v.data(), v.size()); }

inline std::string to_std(const String& s) { return std::string(s.data(), s.size()); }

inline std::string to_std(std::string_view v) { return std::string(v.data(), v.size()); }

inline bool operator==(const String& a, const std::string& b) noexcept {
  return a.size() == b.size() &&
         (a.empty() || std::char_traits<char>::compare(a.data(), b.data(), a.size()) == 0);
}
inline bool operator==(const std::string& a, const String& b) noexcept { return b == a; }
inline bool operator!=(const String& a, const std::string& b) noexcept { return !(a == b); }
inline bool operator!=(const std::string& a, const String& b) noexcept { return !(a == b); }

inline std::string operator+(const std::string& a, const String& b) { return a + to_std(b); }
inline std::string operator+(const String& a, const std::string& b) { return to_std(a) + b; }
inline std::string operator+(const String& a, const char* b) { return to_std(a) + (b != nullptr ? b : ""); }
inline std::string operator+(const char* a, const String& b) {
  return std::string(a != nullptr ? a : "") + to_std(b);
}

}  // namespace fz
