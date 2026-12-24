// texture_div_center_test.cpp
// A fixed-size div.with_texture(tex) inside a Column + AlignItems::Center
// container has to paint the texture in the middle of that container.
//
// Mailboy filed this as a layout bug, and the layout turned out to be
// innocent: the div's own rect was centred all along, it was the texture
// inside it that wasn't. position_texture() hands back the bottom-right
// corner, because both renderers pass the whole size as draw_texture_pro's
// origin, but its Left arm returned the container's left edge as if that
// corner were the top-left. with_texture() defaults to Alignment::None,
// and None is Left, so the default texture painted one full texture width
// to the left of its div — mostly outside the box layout had centred, and
// with its y from size.x besides, so a non-square texture sat low as well.
// Right had the mirror-image error and painted outside on the other side.
// Only Center, which the image helpers pass explicitly, was right, which
// is why image() looked fine while a plain div didn't.
//
// The assertions read pixels back from a headless GL frame. A rect check
// would have passed before the fix, since the rect was never wrong.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cstdlib>
#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr Color kStamp{214, 64, 170, 255};
constexpr Color kClear{16, 20, 34, 255};

// A real uploaded texture, drawn procedurally: a stamp with a white inner
// frame and a dark postmark. The edge colour stays kStamp all the way
// round, so the tight bounds of that colour are the texture's painted
// bounds even though the middle isn't solid.
raylib::Texture make_stamp(int w, int h) {
  raylib::Image img = raylib::GenImageColor(w, h, kStamp);
  raylib::ImageDrawRectangle(&img, 10, 10, w - 20, h - 20,
                             Color{245, 240, 230, 255});
  raylib::ImageDrawRectangle(&img, 22, 22, w - 44, h - 44,
                             Color{58, 96, 150, 255});
  raylib::ImageDrawCircle(&img, w / 2, h / 2, std::min(w, h) / 5,
                          Color{250, 205, 90, 255});
  raylib::Texture tex = raylib::LoadTextureFromImage(img);
  raylib::SetTextureFilter(tex, raylib::TEXTURE_FILTER_POINT);
  raylib::UnloadImage(img);
  return tex;
}

Rectangle colour_bounds(const RGBACapture &c, Color want, int tol = 6) {
  int x0 = c.width, y0 = c.height, x1 = -1, y1 = -1;
  for (int y = 0; y < c.height; y++)
    for (int x = 0; x < c.width; x++) {
      const size_t i = ((size_t)y * (size_t)c.width + (size_t)x) * 4;
      if (std::abs((int)c.pixels[i] - want.r) > tol ||
          std::abs((int)c.pixels[i + 1] - want.g) > tol ||
          std::abs((int)c.pixels[i + 2] - want.b) > tol)
        continue;
      x0 = std::min(x0, x);
      y0 = std::min(y0, y);
      x1 = std::max(x1, x);
      y1 = std::max(y1, y);
    }
  if (x1 < 0)
    return {0, 0, 0, 0};
  return {(float)x0, (float)y0, (float)(x1 - x0 + 1), (float)(y1 - y0 + 1)};
}

FontManager make_fonts() {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  return fonts;
}

RGBACapture capture_frame(ui_test::ImmTestHarness &h, FontManager &fonts,
                          bool batched, float guide_x = -1.f) {
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(kClear);
  // A centre guide under the UI, so a screenshot shows what the numbers
  // below assert. It never touches the stamp colour the test measures.
  if (guide_x >= 0.f)
    draw_rectangle(RectangleType{guide_x - 1.f, 40.f, 2.f, 520.f},
                   Color{90, 200, 220, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  return capture.value_or(RGBACapture{});
}

void write_shot(const RGBACapture &c) {
  const char *dir = std::getenv("TEXTURE_CENTER_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) /
                            "texture-div-center.png")
                               .string()
                               .c_str());
  img.data = nullptr;
}

struct Scene {
  Rectangle container;
  Rectangle div_rect;
  Rectangle painted;
};

// Mailboy's shape exactly: a fixed-size texture div, no alignment named,
// directly inside Column + AlignItems::Center. The div carries a pale
// background on purpose. When the texture painted outside it, that empty
// box sitting in the middle was the whole diagnosis in one screenshot.
Scene render_centered(bool batched, bool shot = false) {
  auto tex = make_stamp(160, 120);
  ui_test::ImmTestHarness h;
  auto fonts = make_fonts();
  h.begin_frame();
  auto container = div(h.context(), mk(h.root(), 0),
                       ComponentConfig{}
                           .with_size({pixels(620), pixels(440)})
                           .with_absolute_position(90, 70)
                           .with_flex_direction(FlexDirection::Column)
                           .with_align_items(AlignItems::Center)
                           .with_custom_background(Color{34, 42, 66, 255})
                           .with_roundness(0.05f)
                           .with_padding(Padding::all(pixels(28))));
  div(h.context(), mk(container.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(460), pixels(40)})
          .with_transparent_bg()
          .with_label("Column + AlignItems::Center")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(28)));
  auto stamp = div(h.context(), mk(container.ent(), 1),
                   ComponentConfig{}
                       .with_size({pixels(160), pixels(120)})
                       .with_custom_background(Color{150, 165, 190, 255})
                       .with_texture(tex));
  div(h.context(), mk(container.ent(), 2),
      ComponentConfig{}
          .with_size({pixels(460), pixels(32)})
          .with_transparent_bg()
          .with_label("div.with_texture(tex), 160x120")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(22)));
  h.layout_only();
  const Rectangle container_rect = container.cmp().rect();
  const Rectangle div_rect = stamp.cmp().rect();
  RGBACapture capture = capture_frame(
      h, fonts, batched, container_rect.x + container_rect.width / 2.f);
  if (shot)
    write_shot(capture);
  Scene scene{container_rect, div_rect, colour_bounds(capture, kStamp)};
  raylib::UnloadTexture(tex);
  return scene;
}

void check_centered(bool batched) {
  const Scene s = render_centered(batched, /*shot=*/!batched);
  const float container_cx = s.container.x + s.container.width / 2.f;
  const float div_cx = s.div_rect.x + s.div_rect.width / 2.f;
  const float painted_cx = s.painted.x + s.painted.width / 2.f;
  printf("  %s: container %.0f,%.0f %.0fx%.0f (cx %.1f), div %.0f,%.0f "
         "%.0fx%.0f (cx %.1f), painted %.0f,%.0f %.0fx%.0f (cx %.1f)\n",
         batched ? "batched " : "unbatched", s.container.x, s.container.y,
         s.container.width, s.container.height, container_cx, s.div_rect.x,
         s.div_rect.y, s.div_rect.width, s.div_rect.height, div_cx,
         s.painted.x, s.painted.y, s.painted.width, s.painted.height,
         painted_cx);
  // Layout was never the problem, and this says so out loud so the next
  // person doesn't go looking in autolayout again.
  CHECK_APPROX(div_cx, container_cx);
  CHECK(s.painted.width > 150.f);
  CHECK(s.painted.height > 110.f);
  CHECK_APPROX(painted_cx, container_cx);
  // Inside the box layout gave it, on both axes. The old y came from the
  // texture's width, so a 160x120 stamp also sat 40px low.
  CHECK_APPROX(s.painted.x, s.div_rect.x);
  CHECK_APPROX(s.painted.y, s.div_rect.y);
}

} // namespace

TEST(texture_div_centers_in_a_column_unbatched) { check_centered(false); }
TEST(texture_div_centers_in_a_column_batched) { check_centered(true); }

// The other arms of the same function, with a div wider than the texture
// the renderer derives from its height. Center was the only one that was
// right; Right painted a whole texture outside the div, the mirror of the
// Left bug above.
TEST(texture_alignment_stays_inside_a_wider_div) {
  using Alignment = texture_manager::HasTexture::Alignment;
  for (Alignment alignment :
       {Alignment::Left, Alignment::Center, Alignment::Right}) {
    for (bool batched : {false, true}) {
      auto tex = make_stamp(120, 120);
      ui_test::ImmTestHarness h;
      auto fonts = make_fonts();
      h.begin_frame();
      auto box = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(300), pixels(120)})
                         .with_absolute_position(200, 200)
                         .with_custom_background(Color{34, 42, 66, 255})
                         .with_texture(tex, alignment));
      h.layout_only();
      const Rectangle rect = box.cmp().rect();
      const Rectangle painted =
          colour_bounds(capture_frame(h, fonts, batched), kStamp);
      printf("  alignment %d %s: div %.0f..%.0f painted %.0f..%.0f "
             "y %.0f..%.0f\n",
             (int)alignment, batched ? "batched" : "unbatched", rect.x,
             rect.x + rect.width, painted.x, painted.x + painted.width,
             painted.y, painted.y + painted.height);
      CHECK_APPROX(painted.width, 120.f);
      CHECK_APPROX(painted.y, rect.y);
      CHECK(painted.x >= rect.x - 1.f);
      CHECK(painted.x + painted.width <= rect.x + rect.width + 1.f);
      if (alignment == Alignment::Left)
        CHECK_APPROX(painted.x, rect.x);
      if (alignment == Alignment::Center)
        CHECK_APPROX(painted.x + painted.width / 2.f,
                     rect.x + rect.width / 2.f);
      if (alignment == Alignment::Right)
        CHECK_APPROX(painted.x + painted.width, rect.x + rect.width);
      raylib::UnloadTexture(tex);
    }
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result =
      ui_test::run_registered_tests("texture div center");
  graphics::shutdown();
  return result;
}
