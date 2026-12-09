// version_newer drives the OTA decision on the frame (fz/version.h).
#include "doctest.h"
#include "fz/version.h"

using namespace fz;

TEST_CASE("version_newer compares numeric parts, pre-releases and junk") {
  CHECK(version_newer("0.2.0", "0.1.0"));
  CHECK(version_newer("0.10.0", "0.9.9"));
  CHECK(version_newer("1.0.0", "0.99.99"));
  CHECK_FALSE(version_newer("0.1.0", "0.1.0"));
  CHECK_FALSE(version_newer("0.1.0", "0.2.0"));
  CHECK(version_newer("0.2", "0.1.9"));       // missing part is 0
  CHECK_FALSE(version_newer("0.2", "0.2.0"));   // equal once padded
  CHECK(version_newer("0.2.0", "0.2.0-rc1"));  // release after pre-release
  CHECK_FALSE(version_newer("0.2.0-rc1", "0.2.0"));
  CHECK(version_newer("0.2.0-rc2", "0.2.0-rc1"));
  CHECK_FALSE(version_newer("garbage", "0.1.0"));
  CHECK_FALSE(version_newer("", ""));
}
