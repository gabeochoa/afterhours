// Raylib half of the text-effect pixel cases.
#include "text_effects_pixel_cases.h"

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!afterhours::graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("text effects pixels");
  afterhours::ui::text_effect::clear_cache();
  afterhours::graphics::shutdown();
  return result;
}
