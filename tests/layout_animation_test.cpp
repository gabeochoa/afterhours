// Layout animation and shared elements, over several real frames: build,
// lay out, run the post-layout system, render, advance the tracks. The
// interesting assertions are about where the ink is on the frame layout
// changed, because that's the frame a naive version gets wrong.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui_motion.h>

#include <cmath>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}
bool near_color(Color a, Color b, int tol = 16) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

RGBACapture render(ui_test::ImmTestHarness &h, bool batched) {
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
  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  return cap.value_or(RGBACapture{});
}

// The box round every pixel near `color`, or an empty rect.
RectangleType ink_bounds(const RGBACapture &cap, Color color,
                         RectangleType within = {0, 0, 800, 600}) {
  int x0 = 10000, y0 = 10000, x1 = -1, y1 = -1;
  for (int y = static_cast<int>(within.y);
       y < within.y + within.height && y < cap.height; ++y)
    for (int x = static_cast<int>(within.x);
         x < within.x + within.width && x < cap.width; ++x)
      if (near_color(pixel_at(cap, x, y), color, 40)) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
      }
  if (x1 < 0)
    return {};
  return {float(x0), float(y0), float(x1 - x0 + 1), float(y1 - y0 + 1)};
}

Entity &named(ui_test::ImmTestHarness &h, const char *name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return *e;
  std::abort();
}

void advance(ui_test::ImmTestHarness &h, float dt) {
  for (auto &e : h.coll.get_entities())
    if (e && e->has<motion::HasTracks>())
      e->get<motion::HasTracks>().advance(dt);
}

void frame(ui_test::ImmTestHarness &h) {
  h.layout_only();
  ui_motion::apply_layout_animations();
}

// Three rows in a column, each identified by its item rather than its
// position, which is what makes a reorder a move instead of three
// widgets changing their labels.
void build_rows(ui_test::ImmTestHarness &h, const std::vector<int> &order,
                bool animate = true, bool size = true) {
  h.begin_frame();
  auto list = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(300), pixels(300)})
                      .with_absolute_position(100, 100)
                      .with_gap(pixels(10))
                      .with_debug_name("list"));
  const Color colors[] = {Color{255, 0, 0, 255}, Color{0, 255, 0, 255},
                          Color{0, 0, 255, 255}};
  const char *names[] = {"a", "b", "c"};
  for (int item : order) {
    ComponentConfig cfg;
    cfg.with_size({pixels(200), pixels(50)})
        .with_custom_background(colors[item])
        .disable_rounded_corners()
        .with_debug_name(names[item]);
    if (animate)
      cfg.with(ui_motion::with_layout_animation(
          motion::ease(1.f, motion::linear()), size));
    div(h.context(), mk(list.ent(), item), cfg);
  }
}

void check_reorder(bool batched) {
  ui_test::ImmTestHarness h;
  build_rows(h, {0, 1, 2});
  frame(h);
  // Row a sits at y=100. Move it to the bottom, where layout puts it at
  // 220, and look at that very frame.
  build_rows(h, {1, 2, 0});
  frame(h);
  auto cap = render(h, batched);
  RectangleType red = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK(std::fabs(red.y - 100.f) < 3.f); // hasn't teleported
  CHECK(std::fabs(named(h, "a").get<UIComponent>().rect().y - 220.f) < 3.f);
  advance(h, 0.5f);
  build_rows(h, {1, 2, 0});
  frame(h);
  cap = render(h, batched);
  red = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK(std::fabs(red.y - 160.f) < 6.f); // halfway, on a linear track
  advance(h, 1.f);
  build_rows(h, {1, 2, 0});
  frame(h);
  cap = render(h, batched);
  red = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK(std::fabs(red.y - 220.f) < 3.f);
  // Settled work carries no transform, so it goes back to the fast path.
  CHECK(!named(h, "a").has<HasUIModifiers>() ||
        !named(h, "a").get<HasUIModifiers>().layout_transform.has_value());
}

} // namespace

TEST(imm_reorder_glides) { check_reorder(false); }
TEST(batched_reorder_glides) { check_reorder(true); }

TEST(first_appearance_and_opt_out_do_not_animate) {
  ui_test::ImmTestHarness h;
  build_rows(h, {0, 1, 2}, false);
  frame(h);
  build_rows(h, {1, 2, 0}, false);
  frame(h);
  const auto cap = render(h, true);
  CHECK(std::fabs(ink_bounds(cap, Color{255, 0, 0, 255}).y - 220.f) < 3.f);

  ui_test::ImmTestHarness h2;
  build_rows(h2, {1, 2, 0});
  frame(h2);
  const auto cap2 = render(h2, true);
  CHECK(std::fabs(ink_bounds(cap2, Color{255, 0, 0, 255}).y - 220.f) < 3.f);
}

TEST(accordion_resize_and_the_size_knob) {
  const auto build = [](ui_test::ImmTestHarness &h, float height, bool size) {
    h.begin_frame();
    ComponentConfig cfg;
    cfg.with_size({pixels(200), pixels(height)})
        .with_absolute_position(100, 100)
        .with_custom_background(Color{255, 0, 0, 255})
        .disable_rounded_corners()
        .with_debug_name("card");
    cfg.with(ui_motion::with_layout_animation(
        motion::ease(1.f, motion::linear()), size));
    div(h.context(), mk(h.root(), 0), cfg);
  };
  ui_test::ImmTestHarness h;
  build(h, 60, true);
  frame(h);
  build(h, 180, true);
  frame(h);
  advance(h, 0.5f);
  build(h, 180, true);
  frame(h);
  CHECK(std::fabs(ink_bounds(render(h, true), Color{255, 0, 0, 255}).height -
                  120.f) < 6.f);

  ui_test::ImmTestHarness h2;
  build(h2, 60, false);
  frame(h2);
  build(h2, 180, false);
  frame(h2);
  advance(h2, 0.5f);
  build(h2, 180, false);
  frame(h2);
  // Position only: the card is its new size straight away.
  CHECK(std::fabs(ink_bounds(render(h2, true), Color{255, 0, 0, 255}).height -
                  180.f) < 3.f);
}

TEST(interrupted_move_retargets_from_where_it_is) {
  ui_test::ImmTestHarness h;
  build_rows(h, {0, 1, 2});
  frame(h);
  build_rows(h, {1, 2, 0});
  frame(h);
  advance(h, 0.5f);
  // Shuffle it back before it arrives.
  build_rows(h, {0, 1, 2});
  frame(h);
  const auto cap = render(h, true);
  const float y = ink_bounds(cap, Color{255, 0, 0, 255}).y;
  CHECK(y > 130.f && y < 190.f); // still mid-air, didn't snap to either end
  advance(h, 2.f);
  build_rows(h, {0, 1, 2});
  frame(h);
  CHECK(std::fabs(ink_bounds(render(h, true), Color{255, 0, 0, 255}).y -
                  100.f) < 3.f);
}

TEST(nested_layout_animation_moves_a_child_once) {
  const auto build = [](ui_test::ImmTestHarness &h, float x) {
    h.begin_frame();
    ComponentConfig panel;
    panel.with_size({pixels(240), pixels(160)})
        .with_absolute_position(x, 100)
        .with_custom_background(Color{40, 40, 80, 255})
        .with_debug_name("panel");
    panel.with(ui_motion::with_layout_animation(
        motion::ease(1.f, motion::linear())));
    auto p = div(h.context(), mk(h.root(), 0), panel);
    ComponentConfig child;
    child.with_size({pixels(60), pixels(40)})
        .with_absolute_position(20, 20)
        .with_custom_background(Color{255, 0, 0, 255})
        .disable_rounded_corners()
        .with_debug_name("child");
    child.with(ui_motion::with_layout_animation(
        motion::ease(1.f, motion::linear())));
    div(h.context(), mk(p.ent(), 0), child);
  };
  ui_test::ImmTestHarness h;
  build(h, 100);
  frame(h);
  build(h, 400);
  frame(h);
  advance(h, 0.5f);
  build(h, 400);
  frame(h);
  // Both changed layout by 300. Correcting both in full would put the
  // child 150px behind where a single correction puts it.
  const RectangleType red = ink_bounds(render(h, true), Color{255, 0, 0, 255});
  CHECK(std::fabs(red.x - 270.f) < 8.f);
}

TEST(shared_id_carries_a_widget_across_screens) {
  ui_motion::clear_shared_elements();
  ui_test::ImmTestHarness h;
  const auto thumb = [&](bool hero) {
    h.begin_frame();
    ComponentConfig cfg;
    if (hero)
      cfg.with_size({pixels(360), pixels(240)}).with_absolute_position(200, 140);
    else
      cfg.with_size({pixels(90), pixels(60)}).with_absolute_position(60, 420);
    cfg.with_custom_background(Color{255, 0, 0, 255})
        .disable_rounded_corners()
        .with_debug_name(hero ? "hero" : "thumb");
    cfg.with(ui_motion::with_shared_id(
        "wyrm", motion::ease(1.f, motion::linear())));
    // Different call sites and ids, as two screens really are.
    if (hero)
      div(h.context(), mk(h.root(), 7), cfg);
    else
      div(h.context(), mk(h.root(), 3), cfg);
  };
  thumb(false);
  frame(h);
  thumb(true);
  frame(h);
  auto cap = render(h, true);
  RectangleType red = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK(std::fabs(red.x - 60.f) < 4.f);
  CHECK(std::fabs(red.width - 90.f) < 4.f);
  advance(h, 0.5f);
  thumb(true);
  frame(h);
  red = ink_bounds(render(h, true), Color{255, 0, 0, 255});
  CHECK(red.x > 100.f && red.x < 170.f);
  CHECK(red.width > 180.f && red.width < 270.f);
  advance(h, 1.f);
  thumb(true);
  frame(h);
  red = ink_bounds(render(h, true), Color{255, 0, 0, 255});
  CHECK(std::fabs(red.x - 200.f) < 3.f);
  CHECK(std::fabs(red.width - 360.f) < 3.f);
  // And back again, from where the hero left it.
  thumb(false);
  frame(h);
  red = ink_bounds(render(h, true), Color{255, 0, 0, 255});
  CHECK(std::fabs(red.x - 200.f) < 4.f);
  ui_motion::clear_shared_elements();
}

TEST(hit_testing_follows_the_glide) {
  ui_test::ImmTestHarness h;
  build_rows(h, {0, 1, 2});
  frame(h);
  build_rows(h, {1, 2, 0});
  frame(h);
  advance(h, 0.5f);
  build_rows(h, {1, 2, 0});
  frame(h);
  Entity &a = named(h, "a");
  // Mid-flight at y=160, layout says 220. The pointer should find it
  // where it's painted.
  CHECK(afterhours::ui::detail::point_in_hit_rect(a, a.get<UIComponent>(),
                                                  {200.f, 180.f}));
  CHECK(!afterhours::ui::detail::point_in_hit_rect(a, a.get<UIComponent>(),
                                                   {200.f, 240.f}));
}

TEST(reduced_motion_lands_layout) {
  ui_test::ImmTestHarness h;
  build_rows(h, {0, 1, 2});
  frame(h);
  motion::set_reduced(true);
  build_rows(h, {1, 2, 0});
  frame(h);
  motion::set_reduced(false);
  CHECK(std::fabs(ink_bounds(render(h, true), Color{255, 0, 0, 255}).y -
                  220.f) < 3.f);
}

TEST(layout_animation_composes_with_a_flip) {
  const auto build = [](ui_test::ImmTestHarness &h, float x) {
    h.begin_frame();
    ComponentConfig cfg;
    cfg.with_size({pixels(200), pixels(120)})
        .with_absolute_position(x, 150)
        .with_rotate_y(50.f)
        .with_perspective(600.f)
        .with_custom_background(Color{255, 0, 0, 255})
        .disable_rounded_corners()
        .with_debug_name("card");
    cfg.with(ui_motion::with_layout_animation(
        motion::ease(1.f, motion::linear())));
    div(h.context(), mk(h.root(), 0), cfg);
  };
  ui_test::ImmTestHarness h;
  build(h, 80);
  frame(h);
  const RectangleType before = ink_bounds(render(h, true), Color{255, 0, 0, 255});
  build(h, 480);
  frame(h);
  const RectangleType first = ink_bounds(render(h, true), Color{255, 0, 0, 255});
  // The correction sits outside the tilt, so the card starts exactly
  // where it was rather than somewhere the tilt bent the offset to.
  CHECK(std::fabs(first.x - before.x) < 3.f);
  CHECK(std::fabs(first.width - before.width) < 3.f);
}

TEST(the_bridge_registers_a_post_layout_system) {
  // Including ui_motion.h is the registration, as it is for tracks. A
  // consumer shouldn't have to know layout animation needs a system
  // after autolayout.
  CHECK(!imm::ui_post_layout_system_factories().empty());
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("layout animation");
  graphics::shutdown();
  return result;
}
