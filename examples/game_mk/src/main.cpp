#include <cstdio>
#include <string>

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/settings.h>

namespace graphics = afterhours::graphics;

struct Settings {
  int volume = 0;
  json to_json() const { return {{"volume", volume}}; }
  static Settings from_json(const json &value) {
    return {value.value("volume", 0)};
  }
};

int main() {
  auto settings = Settings::from_json(json::parse(R"({"volume": 7})"));
  if (settings.volume != 7) {
    std::fprintf(stderr, "settings did not round trip\n");
    return 1;
  }

  int frames = 0;
  graphics::RunConfig config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 320;
  config.height = 180;
  config.frame = [&] {
    graphics::begin_frame();
    graphics::clear_background(ColorType{20, 24, 32, 255});
    graphics::end_frame();
    if (++frames == 3)
      graphics::request_quit();
  };
  graphics::run(config);

  std::printf("%s %s (%s) ran %d headless frames\n", AFTERHOURS_APP_NAME,
              AFTERHOURS_APP_VERSION, AFTERHOURS_BUILD_ID, frames);
  return frames == 3 ? 0 : 1;
}
