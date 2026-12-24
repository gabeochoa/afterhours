// take_screenshot on sokol called an extern "C" metal_take_screenshot that
// nothing defined, so the first caller on any sokol API got a link error.
// This binary is that caller: linking it is half the test. The other half
// runs the headless frame it captures and checks the pixels that land in
// the PNG, plus the two ways it must refuse instead of writing nothing.
//
// The same source cross-builds for Windows/Vulkan (WIN_VULKAN_TESTS) and
// builds natively for Linux/Vulkan, where the headless readback is
// vulkan_capture_render_texture rather than the Metal one.

#if !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/drawing_helpers.h>

#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace g = afterhours::graphics;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const char *what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

template <typename Exception, typename Fn>
static bool throws_with(Fn &&fn, const std::string &needle) {
  try {
    fn();
  } catch (const Exception &e) {
    return std::string(e.what()).find(needle) != std::string::npos;
  } catch (...) {
    return false;
  }
  return false;
}

int main() {
  const auto path =
      std::filesystem::temp_directory_path() / "afh_sokol_screenshot.png";
  std::filesystem::remove(path);

  // Nothing is initialized yet, which is the windowed side of the branch as
  // far as the backend can tell: there's no headless target to read.
  check(throws_with<std::runtime_error>(
            [&] { g::take_screenshot(path.string().c_str()); },
            "not implemented for a windowed sokol app"),
        "without a headless frame it throws, naming the alternative");
  check(!std::filesystem::exists(path), "and writes no file");
  check(throws_with<std::invalid_argument>(
            [] { g::take_screenshot(nullptr); }, "needs a filename"),
        "a null filename is refused before anything else");
  check(throws_with<std::invalid_argument>([] { g::take_screenshot(""); },
                                           "needs a filename"),
        "so is an empty one");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 32;
  cfg.title = "screenshot test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless sokol init failed (no GPU or ICD here)\n");
    std::printf("%d/%d checks passed\n", checks_passed, checks_run);
    return checks_passed == checks_run ? 0 : 1;
  }

  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 16},
                              afterhours::Color{255, 0, 0, 255});
  afterhours::draw_rectangle(RectangleType{0, 16, 64, 16},
                              afterhours::Color{0, 0, 255, 255});
  g::end_frame();
  g::take_screenshot(path.string().c_str());

  int width = 0, height = 0, channels = 0;
  unsigned char *pixels =
      stbi_load(path.string().c_str(), &width, &height, &channels, 4);
  check(pixels != nullptr, "the headless screenshot decodes as an image");
  if (pixels) {
    check(width == 64 && height == 32, "at the frame's own size");
    const auto *top = pixels + (4 * width + 4) * 4;
    const auto *bottom = pixels + (24 * width + 4) * 4;
    check(top[0] > 200 && top[2] < 60, "with the red half where it was drawn");
    check(bottom[2] > 200 && bottom[0] < 60,
          "and the blue half below it, not flipped");
    stbi_image_free(pixels);
  }
  std::filesystem::remove(path);
  g::shutdown();

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
