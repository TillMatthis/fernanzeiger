// PNG out and back in for the host tools and image tests: 8-bit RGB, filter 0, zlib. Reads only
// what it writes. Not part of the firmware.
#pragma once

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include <zlib.h>

namespace pngio {

struct Image {
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgb;  // width * height * 3

  std::uint8_t* at(int x, int y) { return &rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3]; }
  const std::uint8_t* at(int x, int y) const {
    return &rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3];
  }
  std::uint32_t pixel(int x, int y) const {
    const std::uint8_t* p = at(x, y);
    return (static_cast<std::uint32_t>(p[0]) << 16) | (static_cast<std::uint32_t>(p[1]) << 8) | p[2];
  }
  Image crop(int x, int y, int w, int h) const {
    Image out;
    out.width = w;
    out.height = h;
    out.rgb.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3);
    for (int row = 0; row < h; ++row) {
      for (int col = 0; col < w; ++col) {
        const std::uint8_t* s = at(x + col, y + row);
        std::uint8_t* d = out.at(col, row);
        d[0] = s[0];
        d[1] = s[1];
        d[2] = s[2];
      }
    }
    return out;
  }
};

inline void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(v >> shift));
}

inline void chunk(std::vector<std::uint8_t>& out, const char* type, const std::vector<std::uint8_t>& data) {
  put32(out, static_cast<std::uint32_t>(data.size()));
  std::size_t start = out.size();
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), data.begin(), data.end());
  uLong crc = crc32(0L, out.data() + start, static_cast<uInt>(out.size() - start));
  put32(out, static_cast<std::uint32_t>(crc));
}

inline bool write(const std::string& path, const Image& image) {
  std::vector<std::uint8_t> raw;
  raw.reserve(static_cast<std::size_t>(image.height) * (static_cast<std::size_t>(image.width) * 3 + 1));
  for (int y = 0; y < image.height; ++y) {
    raw.push_back(0);
    const std::uint8_t* row = image.at(0, y);
    raw.insert(raw.end(), row, row + static_cast<std::size_t>(image.width) * 3);
  }
  uLongf size = compressBound(static_cast<uLong>(raw.size()));
  std::vector<std::uint8_t> packed(size);
  if (compress2(packed.data(), &size, raw.data(), static_cast<uLong>(raw.size()), 9) != Z_OK) return false;
  packed.resize(size);
  std::vector<std::uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  std::vector<std::uint8_t> header;
  put32(header, static_cast<std::uint32_t>(image.width));
  put32(header, static_cast<std::uint32_t>(image.height));
  header.insert(header.end(), {8, 2, 0, 0, 0});
  chunk(out, "IHDR", header);
  chunk(out, "IDAT", packed);
  chunk(out, "IEND", {});
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) return false;
  bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
  return std::fclose(f) == 0 && ok;
}

inline std::uint32_t get32(const std::vector<std::uint8_t>& d, std::size_t at) {
  return (static_cast<std::uint32_t>(d[at]) << 24) | (static_cast<std::uint32_t>(d[at + 1]) << 16) |
         (static_cast<std::uint32_t>(d[at + 2]) << 8) | d[at + 3];
}

// Reads a PNG this file wrote. False for anything else.
inline bool read(const std::string& path, Image& image) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  std::vector<std::uint8_t> d((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (d.size() < 33 || d[1] != 'P') return false;
  std::size_t at = 8;
  std::vector<std::uint8_t> packed;
  while (at + 12 <= d.size()) {
    std::uint32_t len = get32(d, at);
    std::string type(d.begin() + static_cast<long>(at) + 4, d.begin() + static_cast<long>(at) + 8);
    if (at + 12 + len > d.size()) return false;
    if (type == "IHDR") {
      image.width = static_cast<int>(get32(d, at + 8));
      image.height = static_cast<int>(get32(d, at + 12));
      if (d[at + 16] != 8 || d[at + 17] != 2 || d[at + 20] != 0) return false;
    } else if (type == "IDAT") {
      packed.insert(packed.end(), d.begin() + static_cast<long>(at) + 8, d.begin() + static_cast<long>(at) + 8 + len);
    }
    at += 12 + len;
  }
  std::size_t stride = static_cast<std::size_t>(image.width) * 3 + 1;
  std::vector<std::uint8_t> raw(stride * static_cast<std::size_t>(image.height));
  uLongf size = static_cast<uLongf>(raw.size());
  if (uncompress(raw.data(), &size, packed.data(), static_cast<uLong>(packed.size())) != Z_OK || size != raw.size()) {
    return false;
  }
  image.rgb.resize(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 3);
  for (int y = 0; y < image.height; ++y) {
    if (raw[static_cast<std::size_t>(y) * stride] != 0) return false;
    std::copy_n(raw.begin() + static_cast<long>(static_cast<std::size_t>(y) * stride + 1),
                static_cast<long>(stride - 1), image.at(0, y));
  }
  return true;
}

}  // namespace pngio
