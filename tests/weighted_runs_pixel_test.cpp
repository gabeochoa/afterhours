#include "weighted_runs_pixel_cases.h"

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 760;
  config.height = 440;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("weighted runs");
  graphics::shutdown();
  return result;
}
