#include "ui_test_harness.h"
#include <afterhours/src/capture_async.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/screenshot_baseline.h>

#include <cstdlib>
#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr Color kClear{14, 18, 30, 255};

raylib::Texture make_stamp(int w, int h) {
  raylib::Image img = raylib::GenImageColor(w, h, Color{214, 64, 170, 255});
  raylib::ImageDrawRectangle(&img, 10, 10, w - 20, h - 20,
                             Color{245, 240, 230, 255});
  raylib::ImageDrawRectangle(&img, 22, 22, w - 44, h - 44,
                             Color{58, 96, 150, 255});
  raylib::ImageDrawCircle(&img, w / 2, h / 2, std::min(w, h) / 5,
                          Color{250, 205, 90, 255});
  raylib::Texture tex = raylib::LoadTextureFromImage(img);
  raylib::UnloadImage(img);
  return tex;
}

void write_shot(const RGBACapture &c, const char *name) {
  if (const char *dir = std::getenv("RENDER_PARITY_SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    capture_async::save_png(c, std::filesystem::path(dir) / name);
  }
}

void build_scene(ui_test::ImmTestHarness &h, raylib::Texture tex) {
  h.begin_frame();
  auto &ctx = h.context();
  int slot = 0;
  auto next = [&] { return mk(h.root(), slot++); };
  const auto at = [](float x, float y, float w, float h) {
    return ComponentConfig{}
        .with_size({pixels(w), pixels(h)})
        .with_absolute_position(x, y);
  };

  div(ctx, next(),
      at(32, 26, 736, 548)
          .with_custom_background(Color{32, 40, 64, 255})
          .with_roundness(0.05f)
          .with_soft_shadow(0.f, 6.f, 14.f, Color{0, 0, 0, 130})
          .with_border(Color{96, 120, 170, 255}, pixels(3)));
  div(ctx, next(),
      at(64, 46, 400, 46)
          .with_transparent_bg()
          .with_label("Route settings")
          .with_font_size(pixels(36)));
  div(ctx, next(),
      at(64, 96, 380, 56)
          .with_transparent_bg()
          .with_label("Everything here applies to the next loop, and the "
                      "warehouse keeps your old route until you save.")
          .with_text_overflow(TextOverflow::Wrap)
          .with_font_size(pixels(18)));

  float master = 0.8f, music = 0.35f;
  slider(ctx, next(), master,
         at(64, 164, 380, 44).with_label("master volume"));
  slider(ctx, next(), music,
         at(64, 216, 380, 44).with_label("music volume"));
  bool fullscreen = true, music_on = true;
  checkbox(ctx, next(), fullscreen,
           at(64, 270, 300, 40).with_label("fullscreen"));
  toggle_switch(ctx, next(), music_on,
                at(64, 316, 300, 40).with_label("music"));
  size_t res = 1;
  const std::array<std::string_view, 3> resolutions{"1280x720", "1920x1080",
                                                    "2560x1440"};
  dropdown(ctx, next(), resolutions, res,
           at(64, 364, 380, 44).with_label("resolution"));
  progress_bar(ctx, next(), 0.62f,
               at(64, 420, 380, 28).with_label("loading"));
  button(ctx, next(),
         at(64, 468, 180, 50).with_label("Save route"));
  button(ctx, next(),
         at(264, 468, 180, 50).with_label("Discard")
             .with_disabled(true));

  image(ctx, next(),
        at(484, 52, 160, 120)
            .with_transparent_bg()
            .with_texture(tex,
                          texture_manager::HasTexture::Alignment::Center));
  div(ctx, next(),
      at(484, 188, 260, 64)
          .with_gradient(Color{40, 90, 180, 255}, Color{210, 90, 160, 255})
          .with_roundness(0.18f)
          .with_label("gradient")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(22)));
  div(ctx, next(),
      at(484, 272, 260, 54)
          .with_custom_background(Color{24, 60, 52, 255})
          .with_roundness(0.5f)
          .with_rounded_corners(std::bitset<4>(15))
          .with_glow(Color{90, 255, 190, 160}, 18.f)
          .with_label("glow")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(22)));
  div(ctx, next(),
      at(484, 344, 260, 30)
          .with_transparent_bg()
          .with_label("A label far too long for the box it was given, "
                      "honestly")
          .with_text_overflow(TextOverflow::Ellipsis)
          .with_font_size(pixels(20)));
  div(ctx, next(),
      at(484, 384, 120, 44)
          .with_custom_background(Color{46, 54, 82, 255})
          .with_on_draw_fg([](RectangleType r) {
            draw_circle((int)(r.x + r.width / 2.f),
                        (int)(r.y + r.height / 2.f), 16.f,
                        Color{250, 205, 90, 255});
            draw_line_ex(Vector2Type{r.x + 8.f, r.y + r.height - 8.f},
                         Vector2Type{r.x + r.width - 8.f, r.y + 8.f}, 3.f,
                         Color{240, 120, 90, 255});
          }));

  auto list = div(ctx, next(),
                  at(484, 440, 260, 112)
                      .with_custom_background(Color{24, 30, 50, 255})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_render_layer(10));
  for (int i = 0; i < 12; i++)
    div(ctx, mk(list.ent(), i),
        ComponentConfig{}
            .with_size({pixels(260), pixels(34)})
            .with_custom_background(i % 2 ? Color{38, 48, 76, 255}
                                          : Color{30, 38, 62, 255})
            .with_label("Stop " + std::to_string(i + 1) + " - parcels")
            .with_font_size(pixels(19))
            .with_render_layer(10));

  div(ctx, next(),
      at(360, 494, 300, 90)
          .with_custom_background(Color{220, 90, 70, 255})
          .with_opacity(0.55f)
          .with_roundness(0.2f)
          .with_render_layer(20)
          .with_label("translucent overlay")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(22)));
}

struct Run {
  RGBACapture frame;
  size_t commands = 0;
};

Run render_scene(bool batched) {
  auto tex = make_stamp(160, 120);
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  build_scene(h, tex);
  h.layout_only();
  const size_t commands = h.context().render_cmds.size();
  graphics::begin_frame();
  graphics::clear_background(kClear);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  raylib::UnloadTexture(tex);
  return {capture.value_or(RGBACapture{}), commands};
}

Image image_of(const RGBACapture &c) { return {c.width, c.height, c.pixels}; }

}

TEST(batched_and_unbatched_agree_on_a_settings_screen) {
  const Run unbatched = render_scene(false);
  const Run batched = render_scene(true);
  write_shot(unbatched.frame, "unbatched.png");
  write_shot(batched.frame, "batched.png");
  CHECK(unbatched.commands == batched.commands);
  CHECK(unbatched.commands > 40);

  const Image a = image_of(unbatched.frame), b = image_of(batched.frame);
  // Exact diff, plus the tolerant one the screenshot baselines use.
  const auto exact = testing::diff_images(a, b, 0);
  const auto tolerant = testing::diff_images(a, b, 8);
  printf("  differing pixels: %lld of %lld, over 8/255: %lld, max delta %d\n",
         exact.mismatched_pixels, exact.total_pixels,
         tolerant.mismatched_pixels, exact.max_channel_delta);
  CHECK(exact.status == testing::ScreenshotDiffStatus::Compared);

  size_t painted = 0;
  for (size_t i = 0; i + 3 < a.rgba.size(); i += 4)
    painted += a.rgba[i] != kClear.r || a.rgba[i + 1] != kClear.g ||
               a.rgba[i + 2] != kClear.b;
  printf("  painted pixels: %zu of %lld\n", painted, exact.total_pixels);
  CHECK(painted > (size_t)exact.total_pixels / 2);
  // Zero on Aspen; bounds allow driver rounding, not a missing widget.
  CHECK(tolerant.mismatched_pixels == 0);
  CHECK(exact.mismatched_pixels <= 512);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("render parity");
  graphics::shutdown();
  return result;
}
