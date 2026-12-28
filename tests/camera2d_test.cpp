// tetr 3: the 2D camera over graphics::Camera2D, raylib half.
#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/plugins/camera.h>
// Both headers in one TU, plugin first: camera used to be a struct here
// and a namespace there, so this file could not exist.
#include <afterhours/src/drawing_helpers_3d.h>
#include "camera2d_cases.h"

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 400;
  if (!afterhours::graphics::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  const int out = camera2d_cases();
  afterhours::graphics::shutdown();
  return out;
}
