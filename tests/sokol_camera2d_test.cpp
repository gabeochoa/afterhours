// tetr 3: the same camera cases on headless Metal, where this used to warn
// once and draw untransformed.
#if !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif
#include <afterhours/src/drawing_helpers.h>
// 3D helpers first this time; the name has one owner either way.
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/plugins/camera.h>
#include "camera2d_cases.h"

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 400;
  if (!afterhours::graphics::init(config)) {
    std::printf("SKIP: headless Metal init failed\n");
    return 0;
  }
  return camera2d_cases();
}
