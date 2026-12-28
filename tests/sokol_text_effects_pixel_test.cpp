// Sokol half of the text-effect pixel cases, on headless Metal.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include "text_effects_pixel_cases.h"

#include <cstdio>

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  config.title = "text effects pixel test";
  if (!afterhours::graphics::init(config)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const int result =
      ui_test::run_registered_tests("sokol text effects pixels");
  afterhours::ui::text_effect::clear_cache();
  afterhours::graphics::shutdown();
  return result;
}
