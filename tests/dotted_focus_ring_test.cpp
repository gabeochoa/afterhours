// Wordproc FR05b: the focus ring exists, but only solid. A classic chrome
// wants the dotted focus rect inside its buttons, and a dotted border
// couldn't stand in for it because the ring follows visual focus, clipping
// and rotation that a resting border knows nothing about.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
constexpr Color FILL{192, 192, 192, 255};
constexpr Color RING{200, 0, 0, 255};
constexpr Color BACK{0, 90, 90, 255};

void draw_harness(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
}
void focus(ImmTestHarness &h, EntityID id) {
  h.context().set_focus(id, FocusSource::Explicit);
  ComputeVisualFocusId<ui_test::TestInputAction> derive;
  derive.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(h.context().visual_focus_id == id);
}
struct Frame {
  std::optional<RGBACapture> shot;
  Color pixel(int x, int y) const {
    const size_t i = (static_cast<size_t>(y) * shot->width + x) * 4;
    return {shot->pixels[i], shot->pixels[i + 1], shot->pixels[i + 2],
            shot->pixels[i + 3]};
  }
  bool is(int x, int y, Color c) const {
    const Color p = pixel(x, y);
    return p.r == c.r && p.g == c.g && p.b == c.b;
  }
  int count(int x0, int y0, int x1, int y1, Color c) const {
    int n = 0;
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x)
        n += is(x, y, c);
    return n;
  }
};
// A 200x80 button at (100,100), ring inset 6: the main band of a 2px ring
// sits at y=105..106 across x=105..294, whatever its style.
Frame render(bool batched, bool theme_dotted,
             std::optional<bool> config_dotted = {}, bool rounded = false,
             bool contrast = false, float thickness = 2.f,
             float rotation = 0.f) {
  ImmTestHarness h;
  auto &theme = h.context().theme;
  theme.focus = RING;
  theme.focus_ring_dotted = theme_dotted;
  theme.focus_ring_contrast = contrast;
  theme.focus_ring_offset = 6.f;
  theme.focus_ring_thickness = thickness;
  h.begin_frame();
  ComponentConfig config = ComponentConfig{}
      .with_size(ComponentSize{pixels(200), pixels(80)})
      .with_absolute_position(100, 100)
      .with_skip_grid_snap(true)
      .with_custom_background(FILL)
      .with_rotation(rotation);
  if (rounded)
    config.with_corner_radius(24.f)
        .with_rounded_corners(RoundedCorners().all_round());
  else
    config.disable_rounded_corners();
  if (config_dotted)
    config.with_focus_ring_dotted(*config_dotted);
  auto b = button(h.context(), mk(h.root(), 0), config);
  h.layout_only();
  focus(h, b.ent().id);
  const auto ring = focus_ring_for(h.context(), b.ent(),
                                   b.ent().get<UIComponent>());
  if (thickness > 0.f) {
    CHECK(ring.has_value());
    CHECK(ring->dotted == config_dotted.value_or(theme_dotted));
  } else {
    CHECK(!ring.has_value());
  }
  graphics::begin_frame();
  graphics::clear_background(BACK);
  draw_harness(h, batched);
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture())};
  CHECK(f.shot.has_value());
  return f;
}
} // namespace

TEST(dots_and_gaps_where_the_solid_ring_was) {
  std::vector<std::vector<unsigned char>> frames;
  for (bool batched : {false, true}) {
    const Frame solid = render(batched, false);
    CHECK(solid.count(105, 105, 295, 106, RING) == 190);
    const Frame dotted = render(batched, true);
    const int ink = dotted.count(105, 105, 295, 106, RING);
    // 4 on, 4 off from a 2px thickness: about half the row, in runs.
    CHECK(ink > 80 && ink < 110);
    CHECK(std::abs(dotted.count(105, 106, 295, 107, RING) - ink) <= 4);
    // The band didn't move: nothing above it, fill below it.
    CHECK(dotted.count(100, 100, 300, 105, RING) == 0);
    CHECK(dotted.count(120, 107, 280, 170, RING) == 0);
    // All four sides carry dots, so this is a ring and not a top rule.
    CHECK(dotted.count(105, 105, 107, 175, RING) > 40);
    CHECK(dotted.count(293, 105, 295, 175, RING) > 40);
    CHECK(dotted.count(105, 173, 295, 175, RING) > 160);
    frames.push_back(dotted.shot->pixels);
  }
  CHECK(frames[0] == frames[1]);
}

TEST(rounded_ring_follows_its_corners) {
  std::vector<std::vector<unsigned char>> frames;
  for (bool batched : {false, true}) {
    const Frame f = render(batched, true, {}, true);
    // The cut corner stays empty, and ink appears on the arc between the
    // top run and the left one. Four straight runs would ink (105,105).
    CHECK(f.count(100, 100, 110, 110, RING) == 0);
    CHECK(f.count(105, 105, 130, 130, RING) > 10);
    const int ink = f.count(140, 105, 260, 106, RING);
    CHECK(ink > 45 && ink < 75);
    frames.push_back(f.shot->pixels);
  }
  CHECK(frames[0] == frames[1]);
}

TEST(contrast_edges_take_the_same_dots) {
  for (bool batched : {false, true}) {
    const Frame f = render(batched, true, {}, false, true);
    // Outer hairline at y=104, inner at y=107. Solid hairlines would fence
    // the dots in, so both rows must have gaps of bare fill.
    CHECK(f.count(120, 104, 280, 105, FILL) > 40);
    CHECK(f.count(120, 104, 280, 105, FILL) < 160);
    CHECK(f.count(120, 107, 280, 108, FILL) > 40);
    CHECK(f.count(120, 107, 280, 108, FILL) < 160);
  }
}

TEST(component_overrides_theme_and_zero_still_opts_out) {
  for (bool batched : {false, true}) {
    CHECK(render(batched, true, false).count(105, 105, 295, 106, RING) == 190);
    const int ink =
        render(batched, false, true).count(105, 105, 295, 106, RING);
    CHECK(ink > 80 && ink < 110);
    CHECK(render(batched, true, {}, false, true, 0.f)
              .count(90, 90, 310, 190, RING) == 0);
    // Rotation rides the same paint, so ink leaves the unrotated band.
    const Frame turned = render(batched, true, {}, false, false, 2.f, 20.f);
    CHECK(turned.count(60, 60, 340, 230, RING) > 200);
    CHECK(turned.count(100, 60, 300, 100, RING) > 20);
  }
  ComponentConfig base;
  base.apply_overrides_from(ComponentConfig{}.with_focus_ring_dotted(false));
  CHECK(base.focus_ring_dotted == std::optional<bool>(false));
}

TEST(screenshot) {
  // One widget holds visual focus at a time, so each focused control below
  // is its own real render with its own focus, composed into one capture.
  graphics::begin_frame();
  graphics::clear_background(Color{0, 128, 128, 255});
  const auto label = [](ImmTestHarness &h, int i, const char *text, float x,
                        float y, float w, Color ink = Color{20, 20, 20, 255},
                        float size = 20.f) {
    div(h.context(), mk(h.root(), i),
        ComponentConfig{}
            .with_label(text)
            .with_size(ComponentSize{pixels(w), pixels(32)})
            .with_absolute_position(x, y)
            .with_skip_grid_snap(true)
            .with_transparent_bg()
            .with_custom_text_color(ink)
            .with_font_size(pixels(size)));
  };
  {
    ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(720), pixels(520)})
            .with_absolute_position(40, 40)
            .with_skip_grid_snap(true)
            .disable_rounded_corners()
            .with_custom_background(Color{192, 192, 192, 255})
            .with_bevel(BevelStyle::Raised, Color{255, 255, 255, 255},
                        Color{64, 64, 64, 255}, 2.f));
    div(h.context(), mk(h.root(), 1),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(720), pixels(190)})
            .with_absolute_position(40, 370)
            .with_skip_grid_snap(true)
            .disable_rounded_corners()
            .with_custom_background(Color{30, 38, 52, 255}));
    label(h, 2, "Dotted focus, square and rounded", 70, 66, 660,
          Color{20, 20, 20, 255}, 26.f);
    label(h, 3, "square button, dotted rect", 70, 122, 300);
    label(h, 4, "solid default, for comparison", 430, 122, 300);
    label(h, 5, "rounded control: the dots follow the corner as one run", 70,
          392, 660, Color{225, 232, 242, 255});
    h.layout_only();
    draw_harness(h, false);
  }
  const struct {
    float x, y, w, h;
    const char *text;
    bool dotted, rounded;
    Color fill, ring, ink;
    float thickness, offset;
    bool contrast;
  } items[] = {
      {70, 164, 300, 96, "OK", true, false, FILL, Color{10, 10, 10, 255},
       Color{10, 10, 10, 255}, 2.f, 7.f, false},
      {430, 164, 300, 96, "OK", false, false, FILL, Color{0, 70, 200, 255},
       Color{10, 10, 10, 255}, 3.f, 4.f, true},
      {70, 438, 660, 88, "Publish", true, true, Color{53, 101, 201, 255},
       Color{255, 255, 255, 255}, Color{255, 255, 255, 255}, 3.f, 6.f, false},
  };
  bool batched = false;
  for (const auto &item : items) {
    ImmTestHarness h;
    auto &theme = h.context().theme;
    theme.focus = item.ring;
    theme.focus_ring_dotted = item.dotted;
    theme.focus_ring_contrast = item.contrast;
    theme.focus_ring_thickness = item.thickness;
    theme.focus_ring_offset = item.offset;
    h.begin_frame();
    ComponentConfig config = ComponentConfig{}
        .with_label(item.text)
        .with_size(ComponentSize{pixels(item.w), pixels(item.h)})
        .with_absolute_position(item.x, item.y)
        .with_skip_grid_snap(true)
        .with_custom_background(item.fill)
        .with_custom_text_color(item.ink)
        .with_alignment(TextAlignment::Center)
        .with_font_size(pixels(28));
    if (item.rounded)
      config.with_corner_radius(28.f)
          .with_rounded_corners(RoundedCorners().all_round());
    else
      config.disable_rounded_corners()
          .with_bevel(BevelStyle::Raised, Color{255, 255, 255, 255},
                      Color{64, 64, 64, 255}, 3.f);
    auto b = button(h.context(), mk(h.root(), 0), config);
    h.layout_only();
    focus(h, b.ent().id);
    draw_harness(h, batched);
    batched = !batched;
  }
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::ofstream file("/tmp/wordproc-wp-fr05b-dotted-focus-ring.png",
                     std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(
            "/tmp/wordproc-wp-fr05b-dotted-focus-ring.png") > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("dotted focus ring");
  graphics::shutdown();
  return result;
}
