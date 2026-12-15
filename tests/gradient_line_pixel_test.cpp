// Pixel coverage for gradient fills and lines in both renderers.
// gradient_line_test covers the math, the command buffer, and (on the none
// backend) the recorded draw calls; this suite renders for real on raylib
// and samples the frame, so a renderer that drops or flattens the gradient
// fails here even if every recorded call looked right.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

struct Frame {
  std::optional<RGBACapture> capture;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

Frame render_frame(ui_test::ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame frame;
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  return frame;
}

void check_gradient_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Horizontal red -> blue over a green custom background: the sampled
  // green channel stays near zero only if the gradient, not the flat
  // fill, is what got painted.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 20)
          .with_custom_background(Color{0, 255, 0, 255})
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255}));
  // Vertical red -> blue below it.
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 100)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255}, false));
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  const Color left = frame.pixel(25, 50);
  const Color mid = frame.pixel(70, 50);
  const Color right = frame.pixel(115, 50);
  CHECK(left.r > 200 && left.b < 60);
  CHECK(right.b > 200 && right.r < 60);
  CHECK(mid.r > 80 && mid.r < 180 && mid.b > 80 && mid.b < 180);
  CHECK(left.g < 80 && mid.g < 80 && right.g < 80);
  const Color top = frame.pixel(70, 105);
  const Color bottom = frame.pixel(70, 155);
  CHECK(top.r > 200 && top.b < 60);
  CHECK(bottom.b > 200 && bottom.r < 60);
}

void check_line_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Explicit-size diagonal.
  line(h.context(), mk(h.root(), 0), Vector2Type{0.f, 0.f},
       Vector2Type{1.f, 1.f}, Color{255, 220, 60, 255}, 3.f,
       ComponentConfig{}
           .with_size(ComponentSize{pixels(100), pixels(60)})
           .with_absolute_position(20, 20));
  // Default-size diagonal inside a fixed panel: the line must get a box
  // tall enough to be diagonal in, not a 3px strip.
  auto panel = div(h.context(), mk(h.root(), 1),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(100), pixels(60)})
                       .with_absolute_position(20, 100));
  auto diag = line(h.context(), mk(panel.ent(), 0), Vector2Type{0.f, 0.f},
                   Vector2Type{1.f, 1.f}, Color{255, 220, 60, 255}, 3.f);
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  const Color mid = frame.pixel(70, 50);
  CHECK(mid.r > 200 && mid.g > 180 && mid.b < 100);
  const Color off = frame.pixel(30, 70);
  CHECK(off.r < 40 && off.g < 40);
  const auto rect = diag.ent().get<UIComponent>().rect();
  CHECK(rect.height > 30.f);
  const int cx = static_cast<int>(rect.x + rect.width / 2.f);
  const int cy = static_cast<int>(rect.y + rect.height / 2.f);
  const Color default_mid = frame.pixel(cx, cy);
  CHECK(default_mid.r > 200 && default_mid.g > 180 && default_mid.b < 100);
  const int ox = static_cast<int>(rect.x + 5.f);
  const int oy = static_cast<int>(rect.y + rect.height - 5.f);
  const Color default_off = frame.pixel(ox, oy);
  CHECK(default_off.r < 40 && default_off.g < 40);
}

void check_rotated_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // A wide horizontal gradient turned a quarter turn: it should stand
  // vertical around its centre, red at the top and blue at the bottom,
  // with nothing left where the unrotated bar would have been.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(20)})
          .with_absolute_position(100, 100)
          .with_rotation(90.f)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255}));
  line(h.context(), mk(h.root(), 1), Vector2Type{0.f, 0.5f},
       Vector2Type{1.f, 0.5f}, Color{255, 220, 60, 255}, 3.f,
       ComponentConfig{}
           .with_size(ComponentSize{pixels(100), pixels(20)})
           .with_absolute_position(300, 100)
           .with_rotation(90.f));
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  const Color top = frame.pixel(150, 70);
  const Color bottom = frame.pixel(150, 150);
  const Color unrotated = frame.pixel(110, 110);
  CHECK(top.r > 180 && top.b < 80);
  CHECK(bottom.b > 180 && bottom.r < 80);
  CHECK(unrotated.r < 40 && unrotated.b < 40);

  const Color line_top = frame.pixel(350, 70);
  const Color line_unrotated = frame.pixel(310, 110);
  CHECK(line_top.r > 200 && line_top.g > 180);
  CHECK(line_unrotated.r < 40 && line_unrotated.g < 40);
}

} // namespace

TEST(render_imm_gradient_pixels) { check_gradient_pixels(false); }
TEST(render_batched_gradient_pixels) { check_gradient_pixels(true); }
TEST(render_imm_line_pixels) { check_line_pixels(false); }
TEST(render_batched_line_pixels) { check_line_pixels(true); }
TEST(render_imm_rotated_pixels) { check_rotated_pixels(false); }
TEST(render_batched_rotated_pixels) { check_rotated_pixels(true); }

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("gradient_line pixels");
  graphics::shutdown();
  return result;
}
