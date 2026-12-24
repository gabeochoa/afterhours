// render_parity_test.cpp
// The unbatched renderer is the default, and this is the evidence behind
// leaving it that way.
//
// ui::register_render_systems() passes use_batched=false, and ui::run()
// calls that, so a game that doesn't ask gets RenderImm. Mailboy asked
// whether the default should flip. Flipping it moves pixels for every game
// that never chose, so the question worth answering first is narrower: do
// the two renderers even agree on a representative screen, and what does
// the batched path buy there?
//
// The scene is a settings screen with the awkward parts left in — sliders,
// a checkbox, a toggle, a closed dropdown, a clipped scroll list, a
// texture, a gradient, a shadow, a glow, a thick border, wrapped and
// ellipsized text, a translucent overlay, a custom on-draw and elements on
// three render layers. It wasn't tuned to make the answer come out clean.
// The test renders it both ways in one headless GL process, counts every
// differing pixel, and prints where they are.
//
// Timing is printed, never asserted. Headless GL on a shared machine
// doesn't owe anyone a stable number, and a timing assertion here would
// flake for reasons that have nothing to do with parity.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>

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
  const char *dir = std::getenv("RENDER_PARITY_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img,
                      (std::filesystem::path(dir) / name).string().c_str());
  img.data = nullptr;
}

// One settings screen. Everything is placed absolutely at the root so the
// two runs can't disagree about layout — layout isn't what's under test,
// and both renderers read the same rects either way.
void build_scene(ui_test::ImmTestHarness &h, raylib::Texture tex) {
  h.begin_frame();
  auto &ctx = h.context();
  int slot = 0;
  auto next = [&] { return mk(h.root(), slot++); };

  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(736), pixels(548)})
          .with_absolute_position(32, 26)
          .with_custom_background(Color{32, 40, 64, 255})
          .with_roundness(0.05f)
          .with_soft_shadow(0.f, 6.f, 14.f, Color{0, 0, 0, 130})
          .with_border(Color{96, 120, 170, 255}, pixels(3)));
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(400), pixels(46)})
          .with_absolute_position(64, 46)
          .with_transparent_bg()
          .with_label("Route settings")
          .with_font_size(pixels(36)));
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(380), pixels(56)})
          .with_absolute_position(64, 96)
          .with_transparent_bg()
          .with_label("Everything here applies to the next loop, and the "
                      "warehouse keeps your old route until you save.")
          .with_text_overflow(TextOverflow::Wrap)
          .with_font_size(pixels(18)));

  float master = 0.8f, music = 0.35f;
  slider(ctx, next(), master,
         ComponentConfig{}.with_label("master volume").with_size(
             ComponentSize{pixels(380), pixels(44)})
             .with_absolute_position(64, 164));
  slider(ctx, next(), music,
         ComponentConfig{}.with_label("music volume").with_size(
             ComponentSize{pixels(380), pixels(44)})
             .with_absolute_position(64, 216));
  bool fullscreen = true, music_on = true;
  checkbox(ctx, next(), fullscreen,
           ComponentConfig{}.with_label("fullscreen").with_size(
               ComponentSize{pixels(300), pixels(40)})
               .with_absolute_position(64, 270));
  toggle_switch(ctx, next(), music_on,
                ComponentConfig{}.with_label("music").with_size(
                    ComponentSize{pixels(300), pixels(40)})
                    .with_absolute_position(64, 316));
  size_t res = 1;
  const std::array<std::string_view, 3> resolutions{"1280x720", "1920x1080",
                                                    "2560x1440"};
  dropdown(ctx, next(), resolutions, res,
           ComponentConfig{}.with_label("resolution").with_size(
               ComponentSize{pixels(380), pixels(44)})
               .with_absolute_position(64, 364));
  progress_bar(ctx, next(), 0.62f,
               ComponentConfig{}.with_label("loading").with_size(
                   ComponentSize{pixels(380), pixels(28)})
                   .with_absolute_position(64, 420));
  button(ctx, next(),
         ComponentConfig{}.with_label("Save route").with_size(
             ComponentSize{pixels(180), pixels(50)})
             .with_absolute_position(64, 468));
  button(ctx, next(),
         ComponentConfig{}.with_label("Discard").with_size(
             ComponentSize{pixels(180), pixels(50)})
             .with_absolute_position(264, 468)
             .with_disabled(true));

  // The right column carries the painters most likely to diverge: a
  // texture, a gradient, a glow, a custom draw and a clipped list.
  image(ctx, next(),
        ComponentConfig{}
            .with_size({pixels(160), pixels(120)})
            .with_absolute_position(484, 52)
            .with_transparent_bg()
            .with_texture(tex,
                          texture_manager::HasTexture::Alignment::Center));
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(260), pixels(64)})
          .with_absolute_position(484, 188)
          .with_gradient(Color{40, 90, 180, 255}, Color{210, 90, 160, 255})
          .with_roundness(0.18f)
          .with_label("gradient")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(22)));
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(260), pixels(54)})
          .with_absolute_position(484, 272)
          .with_custom_background(Color{24, 60, 52, 255})
          .with_roundness(0.5f)
          .with_rounded_corners(std::bitset<4>(15))
          .with_glow(Color{90, 255, 190, 160}, 18.f)
          .with_label("glow")
          .with_alignment(TextAlignment::Center)
          .with_font_size(pixels(22)));
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(260), pixels(30)})
          .with_absolute_position(484, 344)
          .with_transparent_bg()
          .with_label("A label far too long for the box it was given, "
                      "honestly")
          .with_text_overflow(TextOverflow::Ellipsis)
          .with_font_size(pixels(20)));
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(120), pixels(44)})
          .with_absolute_position(484, 384)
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
                  ComponentConfig{}
                      .with_size({pixels(260), pixels(112)})
                      .with_absolute_position(484, 440)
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

  // Translucent, on a higher layer, overlapping the panel edge and the
  // buttons. Blending order is where a command buffer can quietly differ
  // from immediate draws.
  div(ctx, next(),
      ComponentConfig{}
          .with_size({pixels(300), pixels(90)})
          .with_absolute_position(360, 494)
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
  double ms_per_frame = 0.0;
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
  const auto commands = h.context().render_cmds;

  const auto draw_once = [&] {
    h.context().render_cmds = commands;
    graphics::begin_frame();
    graphics::clear_background(kClear);
    if (batched)
      RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts, 0.f);
    else
      RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts, 0.f);
    graphics::end_frame();
  };

  // Warm the font atlas and text caches before either side is timed.
  draw_once();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());

  constexpr int kFrames = 30;
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < kFrames; i++)
    draw_once();
  // Readback is what makes the GPU finish, so the clock has to include it
  // or this measures how fast commands queue.
  auto synced = capture_render_texture_rgba(graphics::get_render_texture());
  const auto elapsed = std::chrono::steady_clock::now() - start;
  CHECK(synced.has_value());
  raylib::UnloadTexture(tex);
  return {capture.value_or(RGBACapture{}),
          std::chrono::duration<double, std::milli>(elapsed).count() /
              kFrames,
          commands.size()};
}

} // namespace

TEST(batched_and_unbatched_agree_on_a_settings_screen) {
  const Run unbatched = render_scene(false);
  const Run batched = render_scene(true);
  write_shot(unbatched.frame, "unbatched.png");
  write_shot(batched.frame, "batched.png");

  CHECK(unbatched.frame.width == batched.frame.width);
  CHECK(unbatched.frame.height == batched.frame.height);
  CHECK(unbatched.commands == batched.commands);

  const auto &a = unbatched.frame;
  const auto &b = batched.frame;
  size_t differing = 0, differing_over_8 = 0;
  int max_delta = 0;
  double total_delta = 0.0;
  int x0 = a.width, y0 = a.height, x1 = -1, y1 = -1;
  // Which horizontal band each differing pixel falls in, so a failure
  // names the widget row instead of only counting.
  std::map<int, size_t> by_band;
  for (int y = 0; y < a.height; y++)
    for (int x = 0; x < a.width; x++) {
      const size_t i = ((size_t)y * (size_t)a.width + (size_t)x) * 4;
      int worst = 0;
      for (int c = 0; c < 4; c++)
        worst = std::max(worst,
                         std::abs((int)a.pixels[i + c] - (int)b.pixels[i + c]));
      if (worst == 0)
        continue;
      differing++;
      if (worst > 8)
        differing_over_8++;
      max_delta = std::max(max_delta, worst);
      total_delta += worst;
      x0 = std::min(x0, x);
      y0 = std::min(y0, y);
      x1 = std::max(x1, x);
      y1 = std::max(y1, y);
      by_band[y / 60 * 60]++;
    }

  const size_t pixels = (size_t)a.width * (size_t)a.height;
  printf("  scene: %zu render commands, %dx%d\n", unbatched.commands,
         a.width, a.height);
  printf("  differing pixels: %zu of %zu (%.4f%%), over 8/255: %zu, "
         "max delta %d, mean delta over differing %.2f\n",
         differing, pixels, 100.0 * (double)differing / (double)pixels,
         differing_over_8, max_delta,
         differing ? total_delta / (double)differing : 0.0);
  if (differing) {
    printf("  differing bounds: %d,%d to %d,%d\n", x0, y0, x1, y1);
    for (const auto &[band, count] : by_band)
      printf("    y %d..%d: %zu px\n", band, band + 59, count);
  }
  printf("  render only, 30 frames plus one readback: unbatched %.3f "
         "ms/frame, batched %.3f ms/frame\n",
         unbatched.ms_per_frame, batched.ms_per_frame);

  // The scene has to have painted something, or agreement means nothing.
  size_t painted = 0;
  for (size_t i = 0; i + 3 < a.pixels.size(); i += 4)
    if (a.pixels[i] != kClear.r || a.pixels[i + 1] != kClear.g ||
        a.pixels[i + 2] != kClear.b)
      painted++;
  printf("  painted pixels: %zu of %zu\n", painted, pixels);
  CHECK(painted > pixels / 2);
  CHECK(unbatched.commands > 40);

  // Measured at zero on Aspen (Apple M4 Max, headless GL), repeatedly and
  // in an -O2 build as well. The bounds leave room for a driver rounding
  // an edge differently; they don't leave room for a renderer that stops
  // painting a widget, since the smallest one here is thousands of pixels.
  CHECK(differing_over_8 == 0);
  CHECK(differing <= 512);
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
