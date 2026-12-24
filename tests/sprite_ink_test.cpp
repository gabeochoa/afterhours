#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>

#include <filesystem>
#include <fstream>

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
// One 32x32 cell with a faint halo and a 12x20 mark inside it, one empty.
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
  // An empty cell has no extent, and neither does a region off the image.
  CHECK(!ink_bounds(img, RectangleType{32, 0, 32, 32}).has_value());
  CHECK(!ink_bounds(img, RectangleType{200, 200, 32, 32}).has_value());
  CHECK(!ink_bounds(Image{}).has_value());
  // A region that cuts the mark measures only what it touches.
  auto cut = ink_bounds(img, RectangleType{0, 0, 16, 32}, 20);
  CHECK(cut.has_value() && rect_is(*cut, 10, 6, 6, 20));
  // Fractional rects measure the texels a draw would sample.
  auto frac = ink_bounds(img, RectangleType{10.5f, 6.5f, 4.f, 4.f}, 20);
  CHECK(frac.has_value() && rect_is(*frac, 10, 6, 5, 5));
}

TEST(rendered_ink_and_dest_are_inverses) {
  Image img = atlas();
  auto ink = sprite_ink(img, RectangleType{0, 0, 32, 32}, 20);
  CHECK(ink.has_value());
  if (!ink)
    return;
  // Cell drawn at 64px: the 12x20 mark is 24x40, 20 in and 12 down.
  CHECK(rect_is(ink->rendered_ink(RectangleType{100, 50, 64, 64}), 120, 62,
                24, 40));
  const RectangleType wanted{200, 80, 24, 40};
  CHECK(rect_is(ink->rendered_ink(ink->dest_for_ink(wanted)), wanted.x,
                wanted.y, wanted.width, wanted.height));
  // The friction-log question: an 8px mark, centred there, in one build.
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

TEST(render_sprite_ink_to_png) {
  // A pin in a padded cell, drawn big with its cell and ink outlined, then
  // at three asked-for ink heights centred on crosses.
  auto img = make_image(32, 32, Color{0, 0, 0, 0});
  draw_circle(*img, 16, 11, 7, Color{240, 90, 70, 255});
  draw_circle(*img, 16, 11, 3, Color{255, 235, 220, 255});
  for (int y = 16; y < 29; y++) {
    const int half = std::max(0, 5 - (y - 16) * 5 / 12);
    draw_rectangle(*img,
                   RectangleType{static_cast<float>(16 - half),
                                 static_cast<float>(y),
                                 static_cast<float>(half * 2 + 1), 1},
                   Color{240, 90, 70, 255});
  }
  auto ink = sprite_ink(*img, RectangleType{0, 0, 32, 32});
  CHECK(ink.has_value());
  if (!ink)
    return;
  OwnedTexture tex = texture_from_image(*img, graphics::TEXTURE_FILTER_POINT);

  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
          .with_custom_background(Color{16, 19, 26, 255})
          .with_flex_direction(FlexDirection::Column)
          .with_padding(Padding::all(pixels(40.f)))
          .with_gap(pixels(20.f)));
  div(h.context(), mk(screen.ent(), 90),
      ComponentConfig{}
          .with_label("The cell is not the mark")
          .with_size(ComponentSize{pixels(460.f), pixels(32.f)})
          .with_custom_text_color(Color{238, 242, 250, 255})
          .with_font_size(pixels(26.f)));
  div(h.context(), mk(screen.ent(), 91),
      ComponentConfig{}
          .with_label("grey: 32px atlas cell      teal: measured ink      "
                      "right: ink at 16 / 32 / 64px, centred")
          .with_size(ComponentSize{pixels(700.f), pixels(22.f)})
          .with_custom_text_color(Color{160, 172, 195, 255})
          .with_font_size(pixels(15.f)));
  h.layout_only();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{16, 19, 26, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);

  const RectangleType big{60, 170, 256, 256};
  draw_rectangle(big, Color{28, 33, 45, 255});
  draw_texture_pro(tex.handle, ink->source, big, {0, 0}, 0.f,
                   Color{255, 255, 255, 255});
  draw_rectangle_lines_ex(big, 2.f, Color{130, 140, 165, 255});
  draw_rectangle_lines_ex(ink->rendered_ink(big), 2.f,
                          Color{40, 210, 190, 255});
  const float heights[] = {16.f, 32.f, 64.f};
  for (int i = 0; i < 3; i++) {
    const Vector2Type center{460.f + static_cast<float>(i) * 120.f, 300.f};
    draw_line_ex({center.x - 40, center.y}, {center.x + 40, center.y}, 1.f,
                 Color{70, 80, 105, 255});
    draw_line_ex({center.x, center.y - 40}, {center.x, center.y + 40}, 1.f,
                 Color{70, 80, 105, 255});
    const RectangleType dest = ink->dest_for_ink_height(heights[i], center);
    draw_texture_pro(tex.handle, ink->source, dest, {0, 0}, 0.f,
                     Color{255, 255, 255, 255});
    draw_rectangle_lines_ex(ink->rendered_ink(dest), 1.f,
                            Color{40, 210, 190, 200});
  }
  graphics::end_frame();

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories("/tmp/ah-wm-ui-shots");
  const std::filesystem::path out = "/tmp/ah-wm-ui-shots/wm-sprite-ink.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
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
