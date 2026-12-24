// Raylib pixels: recorded-call backends do not carry the corner.
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>

using namespace afterhours;

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}
bool near(float a, float b) { return std::abs(a - b) < 1e-5f; }

struct Frame {
  std::optional<RGBACapture> shot;
  bool painted(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * shot->width + static_cast<size_t>(x)) * 4;
    return shot->pixels[i] > 128;
  }
  // Band, not exact edge: raylib strokes outlines outward, sokol inward.
  bool any(int x0, int y0, int x1, int y1) const {
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x)
        if (painted(x, y))
          return true;
    return false;
  }
  int count() const {
    int n = 0;
    for (size_t i = 0; i < shot->pixels.size(); i += 4)
      n += shot->pixels[i] > 128 ? 1 : 0;
    return n;
  }
};

Frame draw(const std::function<void()> &paint) {
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  paint();
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture())};
  check(f.shot.has_value(), "frame captured");
  return f;
}
const Color kInk{255, 255, 255, 255};
} // namespace

int main() {
  check(near(roundness_for_px({0, 0, 44, 26}, 13), 1.f),
        "a capsule is 1, not a half");
  check(near(roundness_for_px({0, 0, 120, 22}, 6), 12.f / 22.f),
        "6px on a 22px track, past the old 0.5 cap");
  check(near(roundness_for_px({0, 0, 400, 200}, 6), 12.f / 200.f),
        "the same 6px on a panel");
  check(near(roundness_for_px({0, 0, 100, 40}, 999), 1.f),
        "a radius past half the short side is already a pill");
  check(roundness_for_px({0, 0, 100, 40}, 0) == 0.f &&
            roundness_for_px({0, 0, 100, 40}, -3) == 0.f &&
            roundness_for_px({0, 0, 0, 40}, 6) == 0.f &&
            roundness_for_px({0, 0, 100, 40},
                             std::numeric_limits<float>::quiet_NaN()) == 0.f,
        "zero, negative, empty and NaN are sharp, not undefined");
  check(near(roundness_for_px({0, 0, 30, 90}, 9), 18.f / 30.f),
        "the short side is the width when the rect is tall");

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 480;
  config.height = 320;
  if (!graphics::init(config))
    return 1;

  Frame capsule = draw(
      [] { draw_rectangle_rounded_radius({20, 20, 160, 44}, 22, kInk, 16); });
  check(!capsule.painted(24, 24), "capsule corner is cut to the end circle");
  check(capsule.painted(21, 42) && capsule.painted(178, 42),
        "capsule ends reach both edges");
  check(capsule.painted(100, 21) && capsule.painted(100, 62),
        "capsule keeps its full height in the middle");
  Frame over = draw(
      [] { draw_rectangle_rounded_radius({20, 20, 160, 44}, 500, kInk, 16); });
  check(over.count() == capsule.count(), "an over-large radius is the capsule");

  Frame two = draw([] {
    draw_rectangle_rounded_radius({20, 20, 160, 22}, 6, kInk, 12);
    draw_rectangle_rounded_radius({20, 80, 300, 160}, 6, kInk, 12);
  });
  for (int top : {20, 80}) {
    check(!two.painted(21, top + 1), "6px corner cuts the corner pixel");
    check(two.painted(25, top + 2), "6px corner is back inside by 5px");
    check(two.painted(40, top + 1), "the top edge is where the rect says");
  }

  Frame by_radius = draw(
      [] { draw_rectangle_rounded_radius({30, 30, 180, 50}, 13, kInk, 12); });
  Frame by_fraction = draw([] {
    draw_rectangle_rounded({30, 30, 180, 50}, 26.f / 50.f, 12, kInk,
                           std::bitset<4>().set());
  });
  check(by_radius.count() == by_fraction.count(),
        "radius 13 paints what the hand conversion paints");

  const std::bitset<4> top_only(0b1100);
  Frame masked = draw([&] {
    draw_rectangle_rounded_radius({20, 20, 140, 80}, 20, kInk, 12, top_only);
  });
  check(!masked.painted(22, 22) && masked.painted(21, 98),
        "masked fill rounds the top and keeps the bottom corner");
  Frame outline = draw([&] {
    draw_rectangle_rounded_lines_radius({20, 20, 140, 80}, 20, 3, kInk, 12,
                                        top_only);
  });
  check(!outline.painted(21, 21), "thick partial outline cuts its round corner");
  check(outline.any(19, 96, 24, 100),
        "thick partial outline reaches its sharp corner");
  check(outline.painted(90, 20) || outline.painted(90, 21),
        "outline runs along the top");
  check(!outline.painted(90, 60), "an outline is not a fill");

  Frame ring = draw([] {
    draw_rectangle_rounded_lines_radius({20, 20, 140, 80}, 20, 3, kInk, 12);
    draw_rectangle_rounded_px({200, 20, 100, 26}, 13, kInk, 12);
    draw_rectangle_rounded_lines_px({200, 80, 100, 60}, 10, 2, kInk, 12);
  });
  check(!ring.painted(90, 60) && ring.any(90, 16, 90, 22),
        "all-corners outline is a ring");
  check(!ring.painted(202, 22) && ring.painted(201, 33),
        "draw_rectangle_rounded_px can draw a capsule now");
  check(ring.any(250, 77, 250, 82), "draw_rectangle_rounded_lines_px still draws");

  Frame turned = draw([] {
    draw_rectangle_rounded_rotated_radius({180, 130, 140, 40}, 20, kInk, 90,
                                          16);
  });
  check(turned.painted(250, 215) && turned.painted(250, 85),
        "rotated capsule reaches its turned ends");
  check(!turned.painted(190, 150) && !turned.painted(310, 150),
        "nothing remains along the unrotated rect");
  check(!turned.painted(232, 84), "the turned end is still round");

  Frame still = draw([] {
    draw_rectangle_rounded_rotated_radius({180, 130, 140, 40}, 20, kInk, 0, 16);
  });
  check(still.count() > 0 && std::abs(still.count() - turned.count()) < 200,
        "a quarter turn keeps the area");

  graphics::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
