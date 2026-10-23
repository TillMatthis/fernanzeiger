// Shared by the tests: read files of the repository.
#pragma once

#include <fstream>
#include <sstream>
#include <string>

#include "doctest.h"

namespace support {

inline std::string repo(const std::string& relative) { return std::string(FZ_REPO_ROOT) + "/" + relative; }

inline std::string read(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE_MESSAGE(file.good(), "cannot read " << path);
  std::stringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}

}  // namespace support
