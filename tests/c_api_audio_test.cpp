// The blocks live in c_api_audio_consumer.c, and none of them reaches
// a speaker.
#include "../src/afterhours_c.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

extern "C" int ah_c_audio_scenario(const char *tmp_dir, int *out_checks);

int main() {
  std::error_code ec;
  const std::filesystem::path tmp =
      std::filesystem::temp_directory_path(ec) / "ah_c_api_audio_test";
  std::filesystem::create_directories(tmp, ec);
  int checks = 0;
  const int failures = ah_c_audio_scenario(tmp.string().c_str(), &checks);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
