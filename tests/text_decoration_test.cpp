// Raylib half of the span-decoration cases.
// raylib carries stb_image_write, which the shot dump borrows.
#include "text_decoration_cases.h"

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 960;
  config.height = 640;
  if (!afterhours::graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("text decorations");
  afterhours::ui::text_effect::clear_cache();
  afterhours::graphics::shutdown();
  return result;
}
