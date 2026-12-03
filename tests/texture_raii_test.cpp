// OwnedTexture / RenderTarget RAII + update/readback round-trips.
// Raylib and sokol run the same checks: create from pixels, read back,
// update a sub-rect, read back again, render into a target and read it.

#include <cstdio>
#include <filesystem>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static bool px_eq(const RGBACapture &c, int x, int y, int r, int g, int b) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return i + 2 < c.pixels.size() && c.pixels[i] == r && c.pixels[i + 1] == g &&
         c.pixels[i + 2] == b;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("texture_raii_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.title = "texture raii test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  std::vector<uint8_t> red(4 * 4 * 4);
  for (size_t i = 0; i < red.size(); i += 4) {
    red[i] = 255;
    red[i + 3] = 255;
  }
  auto tex = OwnedTexture::from_rgba(red, 4, 4, g::TEXTURE_FILTER_POINT);
  check(tex.valid(), "from_rgba creates a texture");
  check(tex.width() == 4 && tex.height() == 4, "dimensions round-trip");

  auto back = tex.readback();
  check(back.has_value(), "readback succeeds");
  check(back && px_eq(*back, 2, 2, 255, 0, 0), "readback pixels match upload");

  std::vector<uint8_t> green(2 * 2 * 4);
  for (size_t i = 0; i < green.size(); i += 4) {
    green[i + 1] = 255;
    green[i + 3] = 255;
  }
  check(tex.update(green, RectangleType{1, 1, 2, 2}), "rect update succeeds");
  back = tex.readback();
  check(back && px_eq(*back, 1, 1, 0, 255, 0), "rect update lands");
  check(back && px_eq(*back, 0, 0, 255, 0, 0), "outside rect untouched");
  check(!tex.update(green, RectangleType{3, 3, 2, 2}),
        "out-of-bounds update rejected");

  auto cropped = tex.readback(RectangleType{1, 1, 2, 2});
  check(cropped && cropped->width == 2 && px_eq(*cropped, 0, 0, 0, 255, 0),
        "cropped readback matches");

  // Move semantics: the moved-from owner is empty, the target owns.
  OwnedTexture moved = std::move(tex);
  check(!tex.valid() && moved.valid(), "move transfers ownership");
  moved.reset();
  check(!moved.valid(), "reset unloads");

  // Render target: draw red, read back red; resize recreates.
  RenderTarget rt;
  rt.ensure(16, 16);
  check(rt.valid() && rt.width() == 16, "render target creates");
  g::begin_drawing();
  {
    RenderTarget::Scope scope(rt);
    draw_rectangle(RectangleType{0, 0, 16, 16}, ColorType{255, 0, 0, 255});
  }
  g::end_drawing();
  auto shot = capture_render_texture_rgba(rt.rt);
  check(shot.has_value(), "render target capture succeeds");
  // Capture orientation differs by backend (raylib flips); red everywhere
  // makes the check orientation-proof.
  check(shot && px_eq(*shot, 8, 8, 255, 0, 0), "render target holds the draw");
  rt.ensure(8, 8);
  check(rt.width() == 8, "render target resizes");

  {
    auto borrowed = RenderTarget::borrow(rt.rt);
    check(borrowed.valid(), "borrowed target views the original");
    borrowed.reset();
    check(rt.valid(), "borrow reset leaves the original alive");
  }

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
