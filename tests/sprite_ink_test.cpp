#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
bool exact(float a, float b) { return std::fabs(a - b) < 0.01f; }
bool rect_is(RectangleType r, float x, float y, float w, float h) {
  return exact(r.x, x) && exact(r.y, y) && exact(r.width, w) &&
         exact(r.height, h);
}
Image atlas() {
  auto img = make_image(64, 32, Color{0, 0, 0, 0});
  draw_rectangle(*img, RectangleType{8, 4, 16, 24}, Color{255, 255, 255, 20});
  draw_rectangle(*img, RectangleType{10, 6, 12, 20}, Color{240, 90, 70, 255});
  return *img;
}
} // namespace

TEST(ink_bounds_are_tight_clipped_and_thresholded) {
  Image img = atlas();
  auto all = ink_bounds(img, RectangleType{0, 0, 32, 32});
  CHECK(all.has_value() && rect_is(*all, 8, 4, 16, 24));
  auto mark = ink_bounds(img, RectangleType{0, 0, 32, 32}, 20);
  CHECK(mark.has_value() && rect_is(*mark, 10, 6, 12, 20));
  CHECK(!ink_bounds(img, RectangleType{32, 0, 32, 32}).has_value());
  CHECK(!ink_bounds(img, RectangleType{200, 200, 32, 32}).has_value());
  CHECK(!ink_bounds(Image{}).has_value());
  auto cut = ink_bounds(img, RectangleType{0, 0, 16, 32}, 20);
  CHECK(cut.has_value() && rect_is(*cut, 10, 6, 6, 20));
  auto frac = ink_bounds(img, RectangleType{10.5f, 6.5f, 4.f, 4.f}, 20);
  CHECK(frac.has_value() && rect_is(*frac, 10, 6, 5, 5));
}

TEST(rendered_ink_and_dest_are_inverses) {
  Image img = atlas();
  auto ink = sprite_ink(img, RectangleType{0, 0, 32, 32}, 20);
  CHECK(ink.has_value());
  if (!ink)
    return;
  CHECK(rect_is(ink->rendered_ink(RectangleType{100, 50, 64, 64}), 120, 62,
                24, 40));
  const RectangleType wanted{200, 80, 24, 40};
  CHECK(rect_is(ink->rendered_ink(ink->dest_for_ink(wanted)), wanted.x,
                wanted.y, wanted.width, wanted.height));
  const RectangleType dest = ink->dest_for_ink_height(8.f, {400.f, 300.f});
  const RectangleType landed = ink->rendered_ink(dest);
  CHECK(exact(landed.height, 8.f));
  CHECK(exact(landed.x + landed.width / 2.f, 400.f));
  CHECK(exact(landed.y + landed.height / 2.f, 300.f));
  CHECK(exact(landed.width, 12.f * 8.f / 20.f));
  const RectangleType wide =
      ink->rendered_ink(ink->dest_for_ink_width(30.f, {10.f, 10.f}));
  CHECK(exact(wide.width, 30.f) && exact(wide.height, 50.f));
}

TEST(a_texture_nobody_kept_the_pixels_for_measures_the_same) {
  Image img = atlas();
  OwnedTexture tex = texture_from_image(img, graphics::TEXTURE_FILTER_POINT);
  CHECK(tex.valid());
  auto ink = sprite_ink(tex.handle, RectangleType{0, 0, 32, 32}, 20);
  CHECK(ink.has_value());
  if (ink)
    CHECK(rect_is(ink->ink, 10, 6, 12, 20));
  CHECK(!sprite_ink(tex.handle, RectangleType{32, 0, 32, 32}).has_value());
}

TEST(the_drawn_ink_lands_where_rendered_ink_says) {
  Image img = atlas();
  auto ink = sprite_ink(img, RectangleType{0, 0, 32, 32}, 20);
  CHECK(ink.has_value());
  if (!ink)
    return;
  OwnedTexture tex = texture_from_image(img, graphics::TEXTURE_FILTER_POINT);
  const RectangleType dest = ink->dest_for_ink_height(80.f, {200.f, 200.f});
  const RectangleType want = ink->rendered_ink(dest);
  graphics::begin_frame();
  graphics::clear_background(Color{16, 19, 26, 255});
  draw_texture_pro(tex.handle, ink->source, dest, {0, 0}, 0.f,
                   Color{255, 255, 255, 255});
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot)
    return;
  int x0 = shot->width, y0 = shot->height, x1 = -1, y1 = -1;
  for (int y = 0; y < shot->height; y++)
    for (int x = 0; x < shot->width; x++) {
      const auto *px = &shot->pixels[(static_cast<size_t>(y) * shot->width + x) * 4];
      if (px[0] > 150 && px[0] > px[1] + 50) {
        x0 = std::min(x0, x); y0 = std::min(y0, y);
        x1 = std::max(x1, x); y1 = std::max(y1, y);
      }
    }
  CHECK(std::abs(x0 - want.x) <= 1 && std::abs(y0 - want.y) <= 1);
  CHECK(std::abs(x1 + 1 - (want.x + want.width)) <= 1);
  CHECK(std::abs(y1 + 1 - (want.y + want.height)) <= 1);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("sprite ink");
  graphics::shutdown();
  return result;
}
