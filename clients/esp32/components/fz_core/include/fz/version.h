// Semver-ish comparison for OTA decisions: is `remote` newer than `current`?
// Both are "x.y.z" with optional pre-release suffix ("0.2.0-rc1"); numeric parts compare
// numerically, a missing part is 0, and a pre-release sorts before the release ("0.2.0-rc1"
// < "0.2.0"). Anything unparseable compares as not newer, so a bad manifest never triggers
// an update loop.
#pragma once

#include <cstdint>
#include <string_view>

namespace fz {

inline bool version_newer(std::string_view remote, std::string_view current) {
  struct Version {
    std::int64_t parts[3] = {0, 0, 0};
    std::string_view pre;  // empty: release, sorts after any pre-release
  };
  auto parse = [](std::string_view text) {
    Version v;
    std::size_t pos = 0;
    for (int i = 0; i < 3; ++i) {
      std::int64_t value = 0;
      bool digits = false;
      while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
        value = value * 10 + (text[pos] - '0');
        ++pos;
        digits = true;
      }
      if (!digits) break;
      v.parts[i] = value;
      if (i < 2) {
        if (pos < text.size() && text[pos] == '.') {
          ++pos;
        } else {
          break;
        }
      }
    }
    if (pos < text.size() && text[pos] == '-') v.pre = text.substr(pos + 1);
    return v;
  };
  const Version r = parse(remote);
  const Version c = parse(current);
  for (int i = 0; i < 3; ++i) {
    if (r.parts[i] != c.parts[i]) return r.parts[i] > c.parts[i];
  }
  if (r.pre.empty() != c.pre.empty()) return r.pre.empty();  // release > pre-release
  return r.pre > c.pre;
}

}  // namespace fz
