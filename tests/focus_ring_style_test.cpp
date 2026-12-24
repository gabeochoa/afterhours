#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstring>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// Cartographer C-036: the desk hand-draws its outlines because the ring
// couldn't spread a halo, move on hover, lift the object, or take 0.16s
// getting there.

namespace {

std::string SHOT_PATH;
constexpr Color RUST{178, 62, 48, 255};
constexpr Color SLATE{64, 78, 92, 255};
constexpr Color BACKDROP{52, 66, 58, 255};

ComponentConfig desk_button(float x, std::optional<FocusRingStyle> style) {
  ComponentConfig config = ComponentConfig{}
                               .with_label("Survey")
                               .with_size(ComponentSize{pixels(120), pixels(64)})
                               .with_absolute_position(x, 220)
                               .with_custom_background(SLATE)
                               .with_corner_radius(10.f)
                               .with_font_size(pixels(20))
                               .with_debug_name("desk_object");
  if (style) {
    config.with_focus_ring_offset(-6.f).with_focus_ring_style(*style);
  }
  return config;
}

FocusRingStyle desk_style(float transition = 0.f) {
  return {.halo_spread = 10.f,
          .halo_color = RUST,
          .hover_offset = -16.f,
          .brightness = 0.25f,
          .transition_seconds = transition};
}

Entity &build(ui_test::ImmTestHarness &h, float x = 200,
              std::optional<FocusRingStyle> style = std::nullopt) {
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0), desk_button(x, style));
  h.layout_only();
  h.context().visual_focus_id = btn.ent().id;
  return btn.ent();
}

std::optional<FocusRing> ring_of(ui_test::ImmTestHarness &h, Entity &e) {
  return focus_ring_for(h.context(), e, e.get<UIComponent>());
}

bool near_color(Color a, Color b, int tol = 16) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}

FontManager make_fonts() {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  return fonts;
}

} // namespace

TEST(unstyled_ring_is_exactly_the_old_ring) {
  ui_test::ImmTestHarness h;
  Entity &e = build(h);
  h.context().hot_id = e.id; // hovering an unstyled ring moves nothing
  const auto ring = ring_of(h, e);
  CHECK(ring.has_value());
  if (!ring)
    return;
  const auto &theme = h.context().theme;
  const RectangleType want =
      e.get<UIComponent>().focus_rect(theme.focus_ring_offset);
  CHECK_APPROX(ring->rect.x, want.x);
  CHECK_APPROX(ring->rect.y, want.y);
  CHECK_APPROX(ring->thickness, theme.focus_ring_thickness);
  CHECK(ring->halo_spread == 0.f);
  CHECK(ring->brightness == 0.f);
  CHECK(ring->transition_progress == 1.f);
  CHECK(ring->color.a == theme.from_usage(Theme::Usage::Focus).a);
  CHECK(ring->contrast_edges == theme.focus_ring_contrast);
}

TEST(theme_style_applies_and_component_fields_win) {
  ui_test::ImmTestHarness h;
  h.context().theme.focus_ring_style = {.halo_spread = 13.f,
                                        .brightness = 0.12f,
                                        .transition_seconds = 0.f};
  Entity &e = build(h, 200, FocusRingStyle{.halo_spread = 6.f});
  const auto ring = ring_of(h, e);
  CHECK(ring.has_value());
  if (!ring)
    return;
  CHECK_APPROX(ring->halo_spread, 6.f);   // the component said 6
  CHECK_APPROX(ring->brightness, 0.12f);  // brightness still comes from the theme

  const ComponentConfig base = ComponentConfig{}.with_focus_ring_offset(-5.f);
  const ComponentConfig merged = base.apply_overrides(
      ComponentConfig{}.with_focus_ring_style(desk_style()));
  CHECK(merged.focus_ring_style.has_value());
  CHECK(merged.focus_ring_style->halo_spread == 10.f);
}

TEST(transition_runs_on_dt_and_frame_not_the_clock) {
  ui_test::ImmTestHarness h;
  Entity &e = build(h, 200, desk_style(0.16f));
  h.context().hot_id = e.id;
  h.context().dt = 0.04f;

  h.context().frame_index = 1;
  auto ring = ring_of(h, e);
  CHECK(ring.has_value());
  CHECK_APPROX(ring->transition_progress, 0.25f);
  CHECK_APPROX(ring->hover_progress, 0.25f);
  // Offset -6 heading for -16: a quarter of the way is -8.5 from the box.
  CHECK_APPROX(ring->rect.x, 200.f - 8.5f);
  // Resolving again in the same frame is a read, not another step.
  CHECK_APPROX(ring_of(h, e)->transition_progress, 0.25f);

  h.context().frame_index = 2;
  ring = ring_of(h, e);
  CHECK_APPROX(ring->transition_progress, 0.5f);
  CHECK_APPROX(ring->rect.x, 200.f - 11.f);
  CHECK(ring->color.a < 200); // still arriving

  h.context().frame_index = 5;
  h.context().dt = 0.2f;
  ring = ring_of(h, e);
  CHECK_APPROX(ring->transition_progress, 1.f);
  CHECK_APPROX(ring->rect.x, 200.f - 16.f);

  // The pointer leaves; the ring walks back over the same duration.
  h.context().hot_id = -1;
  h.context().frame_index = 6;
  h.context().dt = 0.08f;
  ring = ring_of(h, e);
  CHECK_APPROX(ring->hover_progress, 0.5f);
  CHECK_APPROX(ring->transition_progress, 1.f);
}

TEST(reduced_motion_snaps_to_the_final_state) {
  ui_test::ImmTestHarness h;
  Entity &e = build(h, 200, desk_style(0.16f));
  h.context().hot_id = e.id;
  h.context().dt = 0.001f;
  motion::set_instant(true);
  const auto ring = ring_of(h, e);
  motion::set_instant(false);
  CHECK(ring.has_value());
  CHECK_APPROX(ring->transition_progress, 1.f);
  CHECK_APPROX(ring->rect.x, 200.f - 16.f);
}

TEST(batched_renderer_paints_the_halo_too) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  build(h, 200, desk_style());
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (capture)
    CHECK(near_color(pixel_at(*capture, 186, 252), RUST));
}

TEST(ring_states_row) {
  FontManager fonts = make_fonts();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  draw_text("Focus ring states, one real render each", 60, 120, 24,
            Color{240, 236, 220, 255});

  // One widget has the ring at a time, so the row is four real contexts in
  // one frame rather than four rings faked into one tree.
  struct State {
    float x;
    std::optional<FocusRingStyle> style;
    bool hovered;
    float dt;
    const char *label;
  };
  const State states[] = {
      {45, std::nullopt, false, 0.f, "default"},
      {235, desk_style(), false, 0.f, "halo + lift"},
      {425, desk_style(), true, 0.f, "hover offset"},
      {615, desk_style(0.16f), true, 0.08f, "mid-transition"},
  };
  for (const State &state : states) {
    ui_test::ImmTestHarness h;
    if (state.style)
      h.context().theme.focus = Color{240, 220, 160, 255};
    Entity &e = build(h, state.x, state.style);
    if (state.hovered)
      h.context().hot_id = e.id;
    h.context().dt = state.dt;
    h.context().frame_index = 1;
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
    draw_text(state.label, state.x, 330, 18, Color{220, 224, 210, 255});
  }
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;

  // No halo on the default; rust halo on the styled states.
  CHECK(near_color(pixel_at(*capture, 36, 252), BACKDROP));
  CHECK(near_color(pixel_at(*capture, 221, 252), RUST));
  // Hover moved the ring out: halo reaches where the unhovered one doesn't.
  CHECK(near_color(pixel_at(*capture, 401, 252), RUST));
  CHECK(near_color(pixel_at(*capture, 211, 252), BACKDROP));
  // The lift lightens the widget itself against the same unstyled fill.
  const Color plain = pixel_at(*capture, 60, 252);
  const Color lifted = pixel_at(*capture, 250, 252);
  CHECK(lifted.r > plain.r + 20);
  // Mid-transition blends toward the backdrop instead of arriving solid.
  const Color mid = pixel_at(*capture, 596, 252);
  CHECK(!near_color(mid, RUST, 10));
  CHECK(mid.r > BACKDROP.r);

  if (!SHOT_PATH.empty()) {
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, SHOT_PATH.c_str()));
    img.data = nullptr;
  }
}

int main(int argc, char **argv) {
  for (int i = 1; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], "--shot") == 0)
      SHOT_PATH = argv[i + 1];
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("focus ring style");
  graphics::shutdown();
  return result;
}
