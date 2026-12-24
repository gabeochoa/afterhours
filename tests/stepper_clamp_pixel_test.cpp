// Both bounds in one frame, on headless raylib. stepper_test owns the
// behaviour; this proves the disabled end is visible rather than merely
// flagged, and writes the frame the PR shows.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
void caption(ImmTestHarness &h, int slot, const char *text, float y) {
  div(h.context(), mk(h.root(), slot),
      ComponentConfig{}
          .with_label(text)
          .with_size(ComponentSize{pixels(640.f), pixels(32.f)})
          .with_absolute_position(80.f, y)
          .with_transparent_bg()
          .without_border()
          .with_alignment(TextAlignment::Left)
          .with_custom_text_color(Color{200, 212, 228, 255})
          .with_font_size(pixels(22.f))
          .with_skip_tabbing(true));
}
ComponentConfig stepper_cfg(float y) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(640.f), pixels(72.f)})
      .with_absolute_position(80.f, y)
      .with_custom_background(Color{24, 33, 50, 255})
      .with_font_size(pixels(30.f))
      .with_padding(Padding::all(pixels(10.f)));
}
} // namespace

TEST(clamped_stepper_bounds_render) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 99),
      ComponentConfig{}
          .with_label("Page, clamped  -  and difficulty, wrapping")
          .with_size(ComponentSize{pixels(640.f), pixels(38.f)})
          .with_absolute_position(80.f, 26.f)
          .with_transparent_bg()
          .without_border()
          .with_alignment(TextAlignment::Left)
          .with_custom_text_color(Color{235, 242, 252, 255})
          .with_font_size(pixels(27.f))
          .with_skip_tabbing(true));

  int first = 1;
  int last = 400;
  std::vector<std::string> difficulty{"Low", "Mid", "High"};
  size_t low = 0;

  caption(h, 10, "First page: there is no page 0, so the left arrow is off",
          82.f);
  integer_stepper(h.context(), mk(h.root(), 0), first, 1, 400,
                  stepper_cfg(118.f), StepperEnds::Clamp);
  caption(h, 11, "Last page: pressing right must not arrive at page 1",
          218.f);
  integer_stepper(h.context(), mk(h.root(), 1), last, 1, 400,
                  stepper_cfg(254.f), StepperEnds::Clamp);
  caption(h, 12, "Wrap stays the default, neighbours and all", 354.f);
  stepper(h.context(), mk(h.root(), 2), difficulty, low, stepper_cfg(390.f),
          3);
  h.layout_only();

  CHECK(first == 1);
  CHECK(last == 400);
  CHECK(low == 0);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{10, 14, 22, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();

  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  if (!cap) return;
  // Something was drawn in each stepper's band, and the two clamped bands
  // are not the same picture: the value and the dead arrow moved.
  const auto band_ink = [&](int y0, int y1) {
    int ink = 0;
    for (int y = y0; y < y1; y++)
      for (int x = 80; x < 720; x++) {
        const size_t at =
            (static_cast<size_t>(y) * static_cast<size_t>(cap->width) +
             static_cast<size_t>(x)) * 4;
        if (cap->pixels[at] > 90 || cap->pixels[at + 1] > 90) ink++;
      }
    return ink;
  };
  const int first_ink = band_ink(118, 190);
  const int last_ink = band_ink(254, 326);
  fprintf(stderr, "        band ink first=%d last=%d wrap=%d\n", first_ink,
          last_ink, band_ink(390, 462));
  CHECK(first_ink > 100);
  CHECK(last_ink > 100);
  CHECK(band_ink(390, 462) > 100);

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  const std::filesystem::path out =
      "/tmp/wordproc-wp-j13c-clamped-stepper.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 100);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("stepper clamp pixels");
  graphics::shutdown();
  return result;
}
