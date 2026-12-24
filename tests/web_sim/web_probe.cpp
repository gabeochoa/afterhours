#ifndef AFTER_HOURS_USE_SOKOL
#define AFTER_HOURS_USE_SOKOL 1
#endif
#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <filesystem>

bool web_probe_capture() {
  afterhours::graphics::RenderTextureType rt{};
  rt.color_img_id = 1;
  rt.width = 4;
  rt.height = 4;
  return afterhours::capture_render_texture(rt,
                                             std::filesystem::path("o.png"));
}

bool web_probe_headless_device() {
  afterhours::graphics::Config cfg{};
  cfg.display = afterhours::graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  return afterhours::graphics::metal_backend::metal_init(cfg);
}

// take_screenshot used to call metal_take_screenshot on every sokol API, and
// no TU defined it. Naming it here puts that reference in the web object,
// where the nm audit below can see it if it ever comes back.
void web_probe_screenshot() {
  afterhours::graphics::take_screenshot("o.png");
}
