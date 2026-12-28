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
  // A gradient whose parent turns instead: the child inherits the
  // transform, corners included.
  auto parent = div(h.context(), mk(h.root(), 2),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(200), pixels(100)})
                        .with_absolute_position(100, 100)
                        .with_rotation(90.f));
  div(h.context(), mk(parent.ent(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(60), pixels(30)})
          .with_absolute_position(10, 10)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255}));
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  const Color top = frame.pixel(150, 70);
  const Color bottom = frame.pixel(150, 150);
  const Color unrotated = frame.pixel(110, 110);
  CHECK(top.r > 180 && top.b < 80);
  CHECK(bottom.b > 180 && bottom.r < 80);
  CHECK(unrotated.r < 40 && unrotated.b < 40);
  // The theme's corners turn with it: the ends of the standing bar are
  // rounded, not squared off by the rotation.
  const Color rotated_corner = frame.pixel(141, 61);
  const Color rotated_end = frame.pixel(150, 61);
  CHECK(rotated_corner.r < 40 && rotated_corner.b < 40);
  CHECK(rotated_end.r > 180);

  const Color line_top = frame.pixel(350, 70);
  const Color line_unrotated = frame.pixel(310, 110);
  CHECK(line_top.r > 200 && line_top.g > 180);
  CHECK(line_unrotated.r < 40 && line_unrotated.g < 40);

  const Color child_top = frame.pixel(225, 65);
  const Color child_bottom = frame.pixel(225, 115);
  const Color child_corner = frame.pixel(211, 61);
  CHECK(child_top.r > 180 && child_top.b < 80);
  CHECK(child_bottom.b > 180 && child_bottom.r < 80);
  CHECK(child_corner.r < 40 && child_corner.b < 40);
}

bool dark(Color c) { return c.r < 40 && c.g < 40 && c.b < 40; }

void check_rounded_gradient_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Rounded on top, sharp underneath, with a radius big enough that the
  // cut corners can't be an antialiasing artefact. The sharp corners are
  // the control: a gradient clipped to some generic rounded shape would
  // lose them too.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(80)})
          .with_absolute_position(20, 20)
          .with_rounded_corners(RoundedCorners().top_round())
          .with_corner_radius(30.f)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255}));
  // Every corner rounded, inside a border: fill and border walk the same
  // perimeter, so nothing shows outside the border and no background
  // shows inside it.
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(80)})
          .with_absolute_position(160, 20)
          .with_corner_radius(24.f)
          .with_border(Color{255, 255, 255, 255}, pixels(3))
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255},
                         false));
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  CHECK(dark(frame.pixel(22, 22)));
  CHECK(dark(frame.pixel(117, 22)));
  const Color inside_arc = frame.pixel(35, 35);
  CHECK(inside_arc.r > 180 && inside_arc.b < 80);
  const Color top = frame.pixel(70, 22);
  CHECK(top.r > 80 && top.b > 80);
  const Color sharp_left = frame.pixel(22, 97);
  const Color sharp_right = frame.pixel(117, 97);
  CHECK(sharp_left.r > 200 && sharp_left.b < 60);
  CHECK(sharp_right.b > 200 && sharp_right.r < 60);

  CHECK(dark(frame.pixel(162, 22)));
  CHECK(dark(frame.pixel(257, 97)));
  const Color border_top = frame.pixel(210, 21);
  CHECK(border_top.r > 200 && border_top.g > 200 && border_top.b > 200);
  // Just inside the border the vertical gradient is already painting.
  const Color inside_top = frame.pixel(210, 27);
  const Color inside_bottom = frame.pixel(210, 93);
  CHECK(inside_top.r > 180 && inside_top.g < 80);
  CHECK(inside_bottom.b > 180 && inside_bottom.g < 80);
  const Color inside_arc_bordered = frame.pixel(172, 32);
  CHECK(!dark(inside_arc_bordered));
}

void check_gradient_stop_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Red, green, blue across, and the same stops down. The samples near the
  // edges are the point: a triangle fan from the centre puts purple at the
  // middle of the top edge, because that triangle's corners are red, blue,
  // and the green centre, while slab clipping puts green there.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(160), pixels(80)})
          .with_absolute_position(20, 20)
          .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                {0.5f, Color{0, 255, 0, 255}},
                                {1.f, Color{0, 0, 255, 255}}}));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(80), pixels(160)})
          .with_absolute_position(220, 20)
          .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                {0.5f, Color{0, 255, 0, 255}},
                                {1.f, Color{0, 0, 255, 255}}},
                               false));
  // Two stops at one position: a hard edge, with no blend across it.
  div(h.context(), mk(h.root(), 2),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(160), pixels(40)})
          .with_absolute_position(20, 140)
          .disable_rounded_corners()
          .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                {0.5f, Color{255, 0, 0, 255}},
                                {0.5f, Color{0, 0, 255, 255}},
                                {1.f, Color{0, 0, 255, 255}}}));
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  for (int y : {23, 60, 97}) {
    const Color middle = frame.pixel(100, y);
    CHECK(middle.g > 200 && middle.r < 40 && middle.b < 40);
  }
  const Color quarter = frame.pixel(60, 60);
  CHECK(quarter.r > 80 && quarter.r < 180 && quarter.g > 80 &&
        quarter.g < 180 && quarter.b < 40);
  const Color three_quarter = frame.pixel(140, 60);
  CHECK(three_quarter.g > 80 && three_quarter.g < 180 &&
        three_quarter.b > 80 && three_quarter.b < 180 &&
        three_quarter.r < 40);
  for (int x : {223, 260, 297}) {
    const Color middle = frame.pixel(x, 100);
    CHECK(middle.g > 200 && middle.r < 40 && middle.b < 40);
  }
  const Color before_edge = frame.pixel(96, 160);
  const Color after_edge = frame.pixel(104, 160);
  CHECK(before_edge.r > 200 && before_edge.b < 40);
  CHECK(after_edge.b > 200 && after_edge.r < 40);
}

void check_gradient_hover_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  const auto gradient = [](float y) {
    return ComponentConfig{}
        .with_size(ComponentSize{pixels(160), pixels(60)})
        .with_absolute_position(20, y)
        .with_gradient(Color{40, 40, 40, 255}, Color{240, 240, 240, 255});
  };
  auto hot = div(h.context(), mk(h.root(), 0), gradient(20));
  div(h.context(), mk(h.root(), 1), gradient(120));
  h.context().set_hot(hot.ent().id);
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  // The dark end lightens and the pale end darkens, by about the flat
  // fill's amounts, rather than the widget going one flat hover colour.
  const int hot_left = frame.pixel(25, 50).r;
  const int cold_left = frame.pixel(25, 150).r;
  const int hot_right = frame.pixel(175, 50).r;
  const int cold_right = frame.pixel(175, 150).r;
  CHECK(hot_left > cold_left + 15);
  CHECK(hot_right < cold_right - 15);
  CHECK(hot_right > hot_left + 60);
}

void check_cross_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Both diagonals of an X on one widget, in different colours so a
  // renderer painting only one of them can't pass on the other.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 20)
          .with_line(Vector2Type{0.f, 0.f}, Vector2Type{1.f, 1.f},
                     Color{255, 220, 60, 255}, 3.f)
          .with_line(Vector2Type{0.f, 1.f}, Vector2Type{1.f, 0.f},
                     Color{60, 220, 255, 255}, 3.f));
  // An L turned a quarter turn: the long stroke stands vertical and the
  // short one runs along its top, which only happens if both rotated.
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(20)})
          .with_absolute_position(300, 100)
          .with_rotation(90.f)
          .with_line(Vector2Type{0.f, 0.5f}, Vector2Type{1.f, 0.5f},
                     Color{255, 220, 60, 255}, 3.f)
          .with_line(Vector2Type{0.f, 0.f}, Vector2Type{0.f, 1.f},
                     Color{60, 220, 255, 255}, 3.f));
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  const Color falling = frame.pixel(35, 29);
  const Color rising = frame.pixel(35, 71);
  CHECK(falling.r > 200 && falling.g > 180 && falling.b < 120);
  CHECK(rising.b > 200 && rising.g > 180 && rising.r < 120);
  // They cross in the middle, where the later stroke wins.
  const Color crossing = frame.pixel(70, 50);
  CHECK(crossing.b > 150);
  CHECK(dark(frame.pixel(70, 25)));
  CHECK(dark(frame.pixel(25, 50)));

  const Color vertical = frame.pixel(350, 70);
  const Color top_stroke = frame.pixel(345, 60);
  CHECK(vertical.r > 200 && vertical.g > 180);
  CHECK(top_stroke.b > 150 && top_stroke.g > 150);
  CHECK(dark(frame.pixel(310, 110)));
}

// The strongest form of "respects the corners": at ordinary segment
// counts a gradient covers exactly the pixels a flat fill of the same
// shape covers, and adding a stop doesn't move the outline either.
// Samples alone would happily pass a shape that was a few pixels off
// along every arc.
void check_gradient_coverage_matches_flat(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  const auto shape = [](float x, float y, int kind) {
    auto cfg = ComponentConfig{}
                   .with_size(ComponentSize{pixels(120), pixels(70)})
                   .with_absolute_position(x, y);
    if (kind == 0)
      cfg.with_corner_radius(24.f);
    if (kind == 1)
      cfg.with_rounded_corners(RoundedCorners().top_round())
          .with_corner_radius(30.f);
    if (kind == 2)
      cfg.with_roundness_fraction(1.f); // a pill, where the arcs meet
    return cfg;
  };
  int id = 0;
  for (int kind = 0; kind < 3; ++kind) {
    const float y = 20.f + static_cast<float>(kind) * 100.f;
    div(h.context(), mk(h.root(), id++),
        shape(20, y, kind).with_custom_background(Color{255, 255, 255, 255}));
    div(h.context(), mk(h.root(), id++),
        shape(200, y, kind)
            .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255}));
    div(h.context(), mk(h.root(), id++),
        shape(380, y, kind)
            .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                  {0.5f, Color{0, 255, 0, 255}},
                                  {1.f, Color{0, 0, 255, 255}}}));
  }
  Frame frame = render_frame(h, batched);
  if (!frame.capture)
    return;
  const auto painted = [&](int x, int y) {
    const Color c = frame.pixel(x, y);
    return c.r || c.g || c.b;
  };
  for (int kind = 0; kind < 3; ++kind)
    for (int gx : {200, 380}) {
      int different = 0;
      for (int y = 0; y < 80; ++y)
        for (int x = 0; x < 130; ++x)
          different += painted(15 + x, 15 + kind * 100 + y) !=
                       painted(gx - 5 + x, 15 + kind * 100 + y);
      CHECK(different == 0);
      if (different != 0)
        fprintf(stderr, "        kind=%d gradient at x=%d differs in %d px\n",
                kind, gx, different);
    }
}

} // namespace

TEST(render_imm_gradient_pixels) { check_gradient_pixels(false); }
TEST(render_batched_gradient_pixels) { check_gradient_pixels(true); }
TEST(render_imm_line_pixels) { check_line_pixels(false); }
TEST(render_batched_line_pixels) { check_line_pixels(true); }
TEST(render_imm_rotated_pixels) { check_rotated_pixels(false); }
TEST(render_batched_rotated_pixels) { check_rotated_pixels(true); }
TEST(render_imm_rounded_gradient_pixels) { check_rounded_gradient_pixels(false); }
TEST(render_batched_rounded_gradient_pixels) {
  check_rounded_gradient_pixels(true);
}
TEST(render_imm_gradient_stop_pixels) { check_gradient_stop_pixels(false); }
TEST(render_batched_gradient_stop_pixels) { check_gradient_stop_pixels(true); }
TEST(render_imm_gradient_hover_pixels) { check_gradient_hover_pixels(false); }
TEST(render_batched_gradient_hover_pixels) { check_gradient_hover_pixels(true); }
TEST(render_imm_cross_pixels) { check_cross_pixels(false); }
TEST(render_batched_cross_pixels) { check_cross_pixels(true); }
TEST(render_imm_gradient_coverage) { check_gradient_coverage_matches_flat(false); }
TEST(render_batched_gradient_coverage) {
  check_gradient_coverage_matches_flat(true);
}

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
