// The scenario lives in c_api_world_consumer.c. This file only gives
// it a temp directory and reports, because a C++ test that called the
// API itself would prove nothing about the header being C.

#include "../src/afterhours_c.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

extern "C" int ah_c_world_scenario(const char *tmp_dir, int *out_checks);

int main() {
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path(ec) / "ah_c_api_world_test";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  int checks = 0;
  const int failures = ah_c_world_scenario(dir.string().c_str(), &checks);
  std::filesystem::remove_all(dir, ec);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
