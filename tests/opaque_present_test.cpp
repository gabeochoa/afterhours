#include <afterhours/src/plugins/present.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static Color at(const RGBACapture &c, int x, int y) {
  const auto i = (std::size_t(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i+1], c.pixels[i+2], c.pixels[i+3]};
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 128; config.height = 128;
  if (!graphics::init(config)) return 1;

  // A finished frame whose panel is translucent: the render texture holds
  // the composited RGB and alpha under 1.
  RenderTarget frame; frame.ensure(64, 64);
  {
    RenderTarget::Scope scope(frame);
    graphics::clear_background(Color{0,0,0,0});
    draw_rectangle({0,0,64,64}, Color{220,120,60,128});
  }
  const auto stored = capture_render_texture_rgba(frame.rt);
  const Color panel = at(*stored, 32, 32);
  check(panel.a > 30 && panel.a < 160, "the frame really is translucent");

  RenderTarget screen; screen.ensure(128, 64);
  {
    RenderTarget::Scope scope(screen);
    graphics::clear_background(Color{0,0,255,255});  // not black, on purpose
    // Old way on the left, opaque on the right.
    draw_texture_pro(frame.texture(), {0,0,64,-64}, {0,0,64,64}, {0,0}, 0,
                     colors::WHITE);
    draw_texture_opaque(frame.texture(), {0,0,64,-64}, {64,0,64,64});
  }
  const auto shot = capture_render_texture_rgba(screen.rt);
  const Color blended = at(*shot, 32, 32), opaque = at(*shot, 96, 32);
  std::printf("  stored %d,%d,%d,%d blended %d,%d,%d,%d opaque %d,%d,%d,%d\n",
              panel.r,panel.g,panel.b,panel.a, blended.r,blended.g,blended.b,
              blended.a, opaque.r,opaque.g,opaque.b,opaque.a);
  check(std::abs(int(opaque.r) - panel.r) <= 2 &&
            std::abs(int(opaque.g) - panel.g) <= 2 &&
            std::abs(int(opaque.b) - panel.b) <= 2,
        "opaque present is the frame's own RGB");
  check(opaque.a == 255, "with alpha the compositor cannot darken");
  check(std::abs(int(blended.b) - panel.b) > 40,
        "the blended blit really does composite it again");
  check(blend::current() == blend::Mode::Alpha,
        "blend state restored after the blit");
  graphics::shutdown();
  std::printf("opaque_present_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
