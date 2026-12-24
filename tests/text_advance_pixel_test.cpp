// Tabular digits and em tracking against a real face. The recording
// suite proves the arithmetic; this proves the glyphs actually land in
// the columns the arithmetic promised, on both renderers.
//
// Set AH_TEXT_ADVANCE_SHOT=<path> to also write the demo scene as a PNG.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cstdlib>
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

static Ink ink_of(bool batched, const std::vector<ComponentConfig> &configs,
                  const char *shot = nullptr) {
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
  if (shot)
    CHECK(graphics::capture_frame(shot));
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
    // A letter after the number is the tell: its ink is the right edge,
    // and it can't line up unless the digits gave it the same start.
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
  // 7 gaps at 6px, less the 1px constant the plain label carried.
  CHECK(loose.right - plain.right >= 28);
  CHECK(plain.right - tight.right >= 4); // dropping the constant is visible
}

TEST(demo_scene_renders) {
  std::vector<ComponentConfig> scene;
  const auto muted = [](ComponentConfig c) {
    return c.with_custom_text_color(Color{150, 165, 190, 255});
  };
  scene.push_back(muted(label("PROPORTIONAL", 60, 36, 260, 30, 17.f))
                      .with_letter_spacing_em(0.12f));
  scene.push_back(muted(label("TABULAR", 430, 36, 260, 30, 17.f))
                      .with_letter_spacing_em(0.12f));
  const char *rows[] = {"1,111.11 cr", "8,888.88 cr", "1,818.18 cr",
                        "7,171.71 cr"};
  float y = 74.f;
  for (const char *row : rows) {
    scene.push_back(label(row, 60, y, 300, 46, 34.f));
    scene.push_back(label(row, 430, y, 300, 46, 34.f).with_tabular_numbers());
    y += 50.f;
  }
  scene.push_back(muted(label("FONT TIERS - SIZE, TRACKING, LEADING", 60, 300, 600, 30, 17.f))
                      .with_letter_spacing_em(0.12f));
  auto xl = label("", 60, 338, 680, 60);
  xl.with_label("Extra large, tight").with_font_tier(FontSize::XL);
  scene.push_back(xl);
  auto large = label("", 60, 408, 680, 48);
  large.with_label("Large tier, a little tight").with_font_tier(FontSize::Large);
  scene.push_back(large);
  auto medium = label("", 60, 464, 680, 64);
  medium.with_label("Medium tier stacks its rows\nat its own leading")
      .with_font_tier(FontSize::Medium);
  scene.push_back(medium);
  auto small = label("", 60, 540, 680, 40);
  small.with_label("Small tier opens its tracking up a touch")
      .with_font_tier(FontSize::Small);
  scene.push_back(small);
  const Ink ink = ink_of(false, scene, std::getenv("AH_TEXT_ADVANCE_SHOT"));
  CHECK(ink.count > 4000);
  CHECK(ink.right < 790); // nothing ran off the canvas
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
