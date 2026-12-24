// The raylib half of plant G2 / pharmasea G-E4: raylib's TakeScreenshot
// writes the basename into the working directory, so a game asking for
// shots/today/frame.png got ./frame.png and no complaint. Headless it
// couldn't work at all, since there's no screen to read.
#include <afterhours/src/graphics.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/image.h>

#include <cstdio>
#include <filesystem>

namespace g = afterhours::graphics;
using afterhours::Color;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  run++;
  if (ok) passed++; else std::fprintf(stderr, "  FAIL: %s\n", what);
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 160; cfg.height = 100;
  if (!g::init(cfg)) { std::printf("SKIP: headless raylib init failed\n"); return 0; }
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 160, 100}, Color{10, 20, 40, 255});
  afterhours::draw_rectangle(RectangleType{20, 15, 50, 40}, Color{230, 80, 50, 255});
  afterhours::draw_rectangle(RectangleType{90, 55, 50, 30}, Color{40, 200, 140, 255});
  g::end_frame();

  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "afh_screenshot_path_test";
  fs::remove_all(dir);
  const fs::path shot = dir / "today" / "frame.png";
  g::take_screenshot(shot.string().c_str());
  check(fs::exists(shot), "take_screenshot keeps the directory it was given");
  check(!fs::exists("frame.png"), "nothing lands in the working directory");
  const auto image = fs::exists(shot) ? afterhours::load_image(shot) : std::nullopt;
  check(image.has_value(), "the PNG decodes back");
  if (image) {
    check(image->width == 160 && image->height == 100, "canvas size");
    const Color a = image->pixel(45, 35), b = image->pixel(115, 70), bg = image->pixel(5, 5);
    std::printf("raylib shot: red=(%d,%d,%d) green=(%d,%d,%d) bg=(%d,%d,%d)\n",
                a.r,a.g,a.b,b.r,b.g,b.b,bg.r,bg.g,bg.b);
    check(a.r == 230 && a.g == 80 && a.b == 50, "upper-left panel is red, not flipped");
    check(b.r == 40 && b.g == 200 && b.b == 140, "lower-right panel is green");
    check(bg.r == 10 && bg.g == 20 && bg.b == 40, "background is the drawn navy");
  }
  g::shutdown();
  fs::remove_all(dir);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
