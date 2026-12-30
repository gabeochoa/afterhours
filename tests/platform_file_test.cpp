// AH_PLATFORM_FILE picks the file named after the platform. The Makefile builds
// this twice: once as is, and once with -DAH_PLATFORM=_switch, a platform the
// library has never heard of.
#include <afterhours/src/platform.h>

#include AH_PLATFORM_FILE(platform_files/greeting)

#include <cstdio>
#include <string_view>

int main() {
  const bool ok = std::string_view(PICKED) == EXPECTED_PLATFORM;
  std::printf("%s: picked %s, expected %s\n", ok ? "PASS" : "FAIL", PICKED,
              EXPECTED_PLATFORM);
  return ok ? 0 : 1;
}
