// Sokol half of the rotated clip cases, on headless Metal.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include "rotated_clip_cases.h"

#include <cstdio>
#include <cstdlib>

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  config.hidpi = std::getenv("AH_ROTATED_CLIP_HIDPI") != nullptr;
  config.hidpi_scale = 2;
  if (!afterhours::graphics::init(config)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const int result = ui_test::run_registered_tests("sokol rotated clip");
  afterhours::graphics::shutdown();
  return result;
}
