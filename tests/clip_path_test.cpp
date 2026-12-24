#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color BG{220, 208, 182, 255};
const Color DESK{232, 222, 198, 255};
const Color TEAL{36, 90, 96, 255};
const Color BRASS{212, 160, 55, 255};

ComponentConfig at(float x, float y, float w, float h) {
  return ComponentConfig{}.with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y);
}

std::optional<RGBACapture> render(ImmTestHarness &h, bool batched = false) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BG);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

Color pixel(const RGBACapture &cap, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * cap.width + x) * 4;
  return Color{cap.pixels[i], cap.pixels[i + 1], cap.pixels[i + 2],
               cap.pixels[i + 3]};
}

bool near(Color a, Color b, int tol = 14) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

void stripes(ImmTestHarness &h, Entity &panel, float hgt) {
  for (int i = 0; i < 17; ++i)
    div(h.context(), mk(panel, i),
        at(i * 40.f, 0, 40, hgt)
            .with_custom_background(i % 2 ? BRASS : TEAL).disable_rounded_corners());
}
} // namespace

TEST(polygon_math_including_the_refusals) {
  const std::vector<Vector2Type> arrow{{0, 0}, {60, 0}, {100, 50},
                                       {60, 100}, {0, 100}, {35, 50}};
  CHECK(clip_path_contains(arrow, {60, 50}));
  CHECK(!clip_path_contains(arrow, {10, 50})); // the notch
  CHECK(ui::detail::triangulate_clip_path(arrow).size() == 4);
  // Either winding.
  std::vector<Vector2Type> reversed(arrow.rbegin(), arrow.rend());
  CHECK(ui::detail::triangulate_clip_path(reversed).size() == 4);
  CHECK(ui::detail::triangulate_clip_path({{0, 0}, {10, 10}}).empty());
  CHECK(ui::detail::triangulate_clip_path({{0, 0}, {10, 0}, {20, 0}}).empty());
  // A bowtie is not a simple polygon, so it gets refused whole.
  CHECK(ui::detail::triangulate_clip_path(
            {{0, 0}, {100, 100}, {100, 0}, {0, 100}})
            .empty());
}

void check_scene(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 1),
                   at(60, 90, 680, 280)
                       .with_custom_background(TEAL)
                       .with_clip_path({{0, 0}, {0.64f, 0}, {0.36f, 1}, {0, 1}}));
  stripes(h, panel.ent(), 280);
  button(h.context(), mk(panel.ent(), 41),
         at(28, 200, 120, 44)
             .with_label("Cancel")
             .with_custom_background(Color{220, 40, 40, 255})
             .with_custom_text_color(Color{255, 240, 230, 255})
             .with_auto_text_color(false)
             .with_debug_name("cancel"));
  div(h.context(), mk(h.root(), 2),
      at(60, 420, 340, 110)
          .with_custom_background(Color{180, 84, 52, 255})
          .with_clip_path(
              {{0, 0}, {0.62f, 0}, {1, 0.5f}, {0.62f, 1}, {0, 1}, {0.3f, 0.5f}}));
  div(h.context(), mk(h.root(), 10),
      at(450, 440, 92, 56)
          .with_custom_background(TEAL)
          .with_clip_path({{0.14f, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0.24f}}));
  auto cap = render(h, batched);
  CHECK(cap.has_value());
  if (!cap)
    return;
  // x=400 is kept at y=120 and clipped at y=340: the front is diagonal.
  CHECK(near(pixel(*cap, 80, 200), TEAL));
  CHECK(near(pixel(*cap, 120, 200), BRASS));
  CHECK(!near(pixel(*cap, 400, 120), BG));
  CHECK(near(pixel(*cap, 400, 340), BG));
  CHECK(near(pixel(*cap, 700, 150), BG));
  CHECK(near(pixel(*cap, 330, 475), Color{180, 84, 52, 255}));
  CHECK(near(pixel(*cap, 80, 475), BG));
  CHECK(near(pixel(*cap, 453, 443), BG));
  CHECK(near(pixel(*cap, 520, 490), TEAL));
}

TEST(diagonal_and_concave_reach_the_frame_imm) { check_scene(false); }
TEST(diagonal_and_concave_reach_the_frame_batched) { check_scene(true); }

TEST(an_ancestor_scissor_still_wins) {
  ImmTestHarness h;
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    at(100, 100, 300, 200)
                        .with_custom_background(DESK)
                        .with_overflow(Overflow::Hidden));
  auto panel = div(h.context(), mk(parent.ent(), 0),
                   at(0, 0, 480, 320)
                       .with_custom_background(TEAL)
                       .with_clip_path({{0, 0}, {1, 0}, {0.5f, 1}, {0, 1}}));
  stripes(h, panel.ent(), 320);
  auto cap = render(h);
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, 130, 180), TEAL));
  // Inside the polygon, outside the parent's rect on both axes.
  CHECK(near(pixel(*cap, 450, 130), BG));
  CHECK(near(pixel(*cap, 140, 360), BG));
}

TEST(clipped_corners_dont_take_clicks) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   at(60, 90, 400, 200)
                       .with_clip_path({{0, 0}, {0.6f, 0}, {0.3f, 1}, {0, 1}}));
  button(h.context(), mk(panel.ent(), 0),
         at(0, 0, 400, 200).with_debug_name("wide"));
  h.layout_only();
  UIComponent *btn = h.find("wide");
  CHECK(btn != nullptr);
  if (!btn)
    return;
  Entity &ent = UICollectionHolder::getEntityForID(btn->id).asE();
  CHECK(ui::detail::point_in_hit_rect(ent, *btn, {100.f, 150.f}));
  CHECK(!ui::detail::point_in_hit_rect(ent, *btn, {420.f, 250.f}));
  CHECK(!ui::detail::point_in_hit_rect(ent, *btn, {290.f, 280.f}));
}

TEST(no_clip_no_component_and_overrides_forward_it) {
  ImmTestHarness h;
  auto plain = div(h.context(), mk(h.root(), 0), at(0, 0, 100, 100));
  CHECK(!plain.ent().has<HasClipPath>());
  ComponentConfig over{};
  over.with_clip_path({{0, 0}, {1, 0}, {0, 1}});
  ComponentConfig merged = ComponentConfig{}.apply_overrides(over);
  CHECK(merged.clip_path.has_value());
  CHECK(merged.clip_path->points.size() == 3);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("clip path");
  graphics::shutdown();
  return result;
}
