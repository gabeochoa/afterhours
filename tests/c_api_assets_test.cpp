// The scene lives in c_api_assets_consumer.c. This file finds the
// fixture font and the shot directory, wherever it was launched from.
#include "../src/afterhours_c.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

extern "C" int ah_c_assets_scenario(const char *shot_dir,
                                    const char *font_path, const char *tmp_dir,
                                    int *out_checks);

int main() {
  std::error_code ec;
  std::filesystem::path font = "tests/fixtures/ArchivoNarrow-Regular.ttf";
  if (!std::filesystem::exists(font))
    font = "fixtures/ArchivoNarrow-Regular.ttf";
  const std::filesystem::path tmp =
      std::filesystem::temp_directory_path(ec) / "ah_c_api_assets_test";
  std::filesystem::create_directories(tmp, ec);
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (dir)
    std::filesystem::create_directories(dir, ec);
  int checks = 0;
  const int failures =
      ah_c_assets_scenario(dir, font.string().c_str(), tmp.string().c_str(),
                           &checks);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
