// graphics::take_screenshot has to link on sokol and put the frame you
// rendered in the file you named (plant G2). Before this, the declaration
// pointed at metal_take_screenshot, which existed nowhere, so calling the
// public function failed at link even though headless readback worked.
#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/image.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace g = afterhours::graphics;
using afterhours::Color;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  run++;
  if (ok) passed++; else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static bool px(const afterhours::Image &im, int x, int y, int r, int gg, int b) {
  const Color c = im.pixel(x, y);
  return c.r == r && c.g == gg && c.b == b && c.a == 255;
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 320; cfg.height = 200; cfg.title = "screenshot test";
  if (!g::init(cfg)) { std::printf("SKIP: headless Metal init failed\n"); return 0; }

  g::begin_drawing();
  afterhours::draw_rectangle(RectangleType{0, 0, 320, 200}, Color{18, 24, 48, 255});
  afterhours::draw_rectangle(RectangleType{24, 28, 120, 90}, Color{232, 76, 60, 255});
  afterhours::draw_rectangle(RectangleType{176, 28, 120, 90}, Color{36, 172, 120, 255});
  afterhours::draw_circle_v(Vector2Type{84, 162}, 24, Color{250, 200, 60, 255});
  afterhours::draw_rectangle(RectangleType{188, 142, 96, 36}, Color{240, 240, 245, 255});
  g::end_drawing();

  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "afh_sokol_screenshot_test";
  fs::remove_all(dir);
  fs::create_directories(dir);
  // The old workaround: capture_frame on the offscreen canvas.
  check(g::capture_frame(dir / "workaround.png"), "capture_frame workaround writes a PNG");
  // A nested path nobody created. Keeping the directory is half the point
  // (pharmasea G-E4 was raylib dropping it), so don't pre-make it here.
  const fs::path shot = dir / "nested" / "deeper" / "shot.png";
  g::take_screenshot(shot.string().c_str());
  check(fs::exists(shot), "take_screenshot writes exactly the nested path asked for");
  check(!fs::exists("shot.png"), "and drops nothing in the working directory");

  const auto before = afterhours::load_image(dir / "workaround.png");
  const auto after = afterhours::load_image(shot);
  check(before.has_value() && after.has_value(), "both PNGs decode back");
  if (before && after) {
    check(after->width == 320 && after->height == 200, "screenshot is the canvas size");
    check(before->rgba == after->rgba,
          "every decoded pixel matches the capture_frame readback");
    check(px(*after, 8, 8, 18, 24, 48), "background pixel is the drawn navy");
    check(px(*after, 84, 72, 232, 76, 60), "left panel pixel is the drawn red");
    check(px(*after, 236, 72, 36, 172, 120), "right panel pixel is the drawn green");
    check(px(*after, 84, 162, 250, 200, 60), "circle centre is the drawn yellow");
    check(px(*after, 236, 160, 240, 240, 245), "lower bar is the drawn white");
    // Orientation matters: red sits above yellow on the left. A flipped
    // readback would swap them and fail both of these.
    check(!px(*after, 84, 72, 250, 200, 60), "the image is not vertically flipped");
    std::printf("screenshot: %dx%d, %zu bytes, identical to readback over %zu pixel bytes\n",
                after->width, after->height,
                static_cast<std::size_t>(fs::file_size(shot)), after->rgba.size());
  }

  if (const char *shots = std::getenv("AFTERHOURS_SHOT_DIR")) {
    fs::create_directories(shots);
    fs::copy_file(dir / "workaround.png", fs::path(shots) / "before.png",
                  fs::copy_options::overwrite_existing);
    fs::copy_file(shot, fs::path(shots) / "after.png",
                  fs::copy_options::overwrite_existing);
  }
  // Empty and null names refuse quietly rather than writing somewhere odd.
  g::take_screenshot("");
  g::take_screenshot(nullptr);
  check(true, "empty/null names don't crash");

  g::shutdown();
  fs::remove_all(dir);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
