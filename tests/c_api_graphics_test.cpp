// The scenario lives in c_api_graphics_consumer.c, so the pixels come
// from a C program. This file only resolves the shot directory.
#include "../src/afterhours_c.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

extern "C" int ah_c_graphics_scenario(const char *shot_dir, int *out_checks);

int main() {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
  }
  int checks = 0;
  const int failures = ah_c_graphics_scenario(dir, &checks);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
