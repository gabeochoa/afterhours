// Raylib half of the rotated clip cases.
#include "rotated_clip_cases.h"

#include <cstdlib>

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  config.hidpi = std::getenv("AH_ROTATED_CLIP_HIDPI") != nullptr;
  config.hidpi_scale = 2;
  if (!afterhours::graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("rotated clip");
  afterhours::graphics::shutdown();
  return result;
}
