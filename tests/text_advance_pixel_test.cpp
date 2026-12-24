#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static Font fixture_font() {
  static Font font = [] {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    return load_font_from_file(path.c_str(), 128);
  }();
  return font;
}

static ComponentConfig label(const std::string &text, float x, float y,
                             float w, float h, float size = 40.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_corner_radius(0)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(text)
      .with_font(UIComponent::DEFAULT_FONT, pixels(size))
      .with_text_inset(0)
      .with_alignment(TextAlignment::Left)
      .with_custom_text_color(Color{240, 244, 250, 255});
}

struct Ink {
  int left = 1 << 20, right = -1, top = 1 << 20, bottom = -1, count = 0;
};

static Ink ink_of(bool batched, const std::vector<ComponentConfig> &configs) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  int i = 0;
  for (const auto &c : configs)
    div(h.context(), mk(h.root(), i++), c);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, fixture_font());
  fonts.load_font(UIComponent::UNSET_FONT, fixture_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{18, 24, 36, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  const auto capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  Ink ink;
  if (!capture)
    return ink;
  for (int y = 0; y < capture->height; ++y)
    for (int x = 0; x < capture->width; ++x) {
      const size_t at = (static_cast<size_t>(y) * capture->width + x) * 4;
      if (capture->pixels[at] < 90) // background is 18
        continue;
      ink.left = std::min(ink.left, x);
      ink.right = std::max(ink.right, x);
      ink.top = std::min(ink.top, y);
      ink.bottom = std::max(ink.bottom, y);
      ink.count++;
    }
  return ink;
}

TEST(tabular_glyphs_end_where_their_neighbours_do) {
  for (bool batched : {false, true}) {
    const Ink p1 = ink_of(batched, {label("1111x", 60, 60, 600, 90)});
    const Ink p8 = ink_of(batched, {label("8888x", 60, 60, 600, 90)});
    const Ink t1 = ink_of(batched, {label("1111x", 60, 60, 600, 90).with_tabular_numbers()});
    const Ink t8 = ink_of(batched, {label("8888x", 60, 60, 600, 90).with_tabular_numbers()});
    fprintf(stderr,
            "        %s ink right: proportional 1s %d 8s %d, tabular 1s %d 8s %d\n",
            batched ? "batched" : "immediate", p1.right, p8.right, t1.right,
            t8.right);
    CHECK(p1.count > 300 && t1.count > 300);
    CHECK(p8.right - p1.right > 12);          // the face really is proportional
    CHECK(std::abs(t8.right - t1.right) <= 2); // the x didn't move
    CHECK(t1.right >= p8.right - 4);           // widened to the widest digit
  }
}

TEST(em_tracking_widens_real_glyphs_with_the_size) {
  const Ink plain = ink_of(false, {label("TRACKING", 60, 60, 680, 90, 40.f)});
  const Ink loose =
      ink_of(false, {label("TRACKING", 60, 60, 680, 90, 40.f).with_letter_spacing_em(0.15f)});
  const Ink tight =
      ink_of(false, {label("TRACKING", 60, 60, 680, 90, 40.f).with_letter_spacing_em(0.f)});
  fprintf(stderr, "        ink width plain %d, 0.15em %d, 0em %d\n",
          plain.right - plain.left, loose.right - loose.left,
          tight.right - tight.left);
  CHECK(loose.right - plain.right >= 28);
  CHECK(plain.right - tight.right >= 4); // dropping the constant is visible
}

int main() {
  afterhours::graphics::Config config;
  config.display = afterhours::graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!afterhours::graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("text advance pixels");
  afterhours::graphics::shutdown();
  return result;
}
