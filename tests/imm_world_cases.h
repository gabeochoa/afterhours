// Imm panels in the world pass, shared by the raylib and sokol suites.
// The picture that matters is a control tucked partly under a node in
// front of it, at zooms where screen and world coordinates disagree.
#pragma once

#include "ui_test_harness.h"
#include <afterhours/src/capture_async.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

namespace imm_world_cases {
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

inline const Color BACKDROP{22, 26, 42, 255};
inline const Color PANEL{38, 92, 110, 255};
inline const Color CONTROL{240, 180, 70, 255};
inline const Color FRONT{130, 80, 210, 255};
inline const Color BEHIND{190, 70, 60, 255};
inline const Color CHROME{245, 240, 230, 255};

inline Font fixture_font() {
  static Font font = [] {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    return load_font_from_file(path.c_str(), 128);
  }();
  return font;
}
inline WorldCamera camera_at(float zoom) {
  return {{400.f, 300.f}, {330.f, 260.f}, zoom};
}

struct Built {
  EntityID panel = -1;
  EntityID button = -1;
  EntityID screen_button = -1;
  float slider_value = 0.25f;
};

inline Built build(ui_test::ImmTestHarness &h, float zoom,
                   bool showcase = false, bool screen_chrome = false) {
  h.begin_frame();
  Built built;
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(300), pixels(200)})
                       .with_absolute_position(180, 160)
                       .with_world_anchor(camera_at(zoom), 5.f)
                       .with_corner_radius(14)
                       .with_overflow(Overflow::Hidden)
                       .with_custom_background(PANEL)
                       .with_debug_name("delay_node"));
  built.panel = panel.ent().id;
  div(h.context(), mk(panel.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(260), pixels(36)})
          .with_absolute_position(20, 14)
          .with_skip_grid_snap(true)
          .with_transparent_bg()
          .with_label("DELAY")
          .with_alignment(TextAlignment::Left)
          .with_font(UIComponent::DEFAULT_FONT, pixels(24))
          .with_custom_text_color(CHROME));
  auto btn = button(h.context(), mk(panel.ent(), 1),
                    ComponentConfig{}
                        .with_size({pixels(240), pixels(60)})
                        .with_absolute_position(30, 70)
                        .with_skip_grid_snap(true)
                        .with_corner_radius(8)
                        .with_custom_background(CONTROL)
                        .with_label("SEND")
                        .with_font(UIComponent::DEFAULT_FONT, pixels(22))
                        .with_custom_text_color(Color{40, 32, 20, 255})
                        .with_debug_name("send"));
  built.button = btn.ent().id;
  if (showcase) {
    auto row = div(h.context(), mk(panel.ent(), 2),
                   ComponentConfig{}
                       .with_size({pixels(240), pixels(40)})
                       .with_absolute_position(30, 146)
                       .with_skip_grid_snap(true)
                       .with_transparent_bg());
    slider(h.context(), mk(row.ent(), 0), built.slider_value,
           ComponentConfig{}
               .with_size({pixels(230), pixels(32)})
               .with_debug_name("mix"),
           SliderHandleValueLabelPosition::None);
  }
  if (screen_chrome || showcase) {
    auto chrome = button(h.context(), mk(h.root(), 1),
                         ComponentConfig{}
                             .with_size({pixels(800), pixels(52)})
                             .with_absolute_position(0, 0)
                             .with_skip_grid_snap(true)
                             .with_corner_radius(0)
                             .with_custom_background(CHROME)
                             .with_label("Broadcast Operator")
                             .with_alignment(TextAlignment::Left)
                             .with_text_offset(20.f, 0.f)
                             .with_font(UIComponent::DEFAULT_FONT, pixels(22))
                             .with_custom_text_color(Color{30, 30, 46, 255})
                             .with_debug_name("chrome"));
    built.screen_button = chrome.ent().id;
  }
  h.layout_only();
  return built;
}

inline void draw_node(RectangleType r, Color body, const char *title) {
  draw_rectangle_rounded_px(r, 14.f, body);
  draw_text_ex(fixture_font(), title, {r.x + 18.f, r.y + 14.f}, 24.f, 1.f,
               CHROME);
  for (int i = 0; i < 3; ++i)
    draw_circle_v({r.x + 26.f, r.y + 76.f + i * 38.f}, 8.f,
                  Color{240, 220, 180, 255});
}

inline std::optional<RGBACapture> render(float zoom, bool batched_screen,
                                         bool showcase = false) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, fixture_font());
  fonts.load_font(UIComponent::UNSET_FONT, fixture_font());
  Built built = build(h, zoom, showcase);
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  WorldQueue<ui_test::TestInputAction> queue(camera_at(zoom));
  // Deliberately queued out of order: z decides, not submission.
  queue.draw(10.f, [] { draw_node({360, 220, 260, 190}, FRONT, "OUTPUT"); });
  queue.panel(built.panel);
  queue.draw(1.f, [] { draw_node({60, 90, 260, 180}, BEHIND, "CAMERA"); });
  queue.flush(h.context(), fonts);
  if (batched_screen)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

inline Color pixel(const RGBACapture &cap, Vector2Type screen) {
  const int x = static_cast<int>(std::round(screen.x * graphics::render_scale()));
  const int y = static_cast<int>(std::round(screen.y * graphics::render_scale()));
  const size_t i =
      (static_cast<size_t>(y) * cap.width + static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[i], cap.pixels[i + 1], cap.pixels[i + 2],
               cap.pixels[i + 3]};
}
inline bool near(Color a, Color b, int tol = 12) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}
inline Color at_world(const RGBACapture &cap, float zoom, Vector2Type world) {
  return pixel(cap, camera_at(zoom).world_to_screen(world));
}

inline void press(ui_test::ImmTestHarness &h, Vector2Type screen) {
  h.context().mouse.pos = input::MousePosition{screen.x, screen.y};
  h.context().mouse.left_down = true;
  h.context().mouse.just_pressed = true;
  h.context().mouse.press_moved = false;
  h.context().set_hot(h.context().ROOT);
  h.context().set_active(h.context().ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
}

} // namespace imm_world_cases

using namespace imm_world_cases;

TEST(panel_tucks_under_a_higher_z_node_at_every_zoom) {
  for (float zoom : {0.5f, 1.f, 1.6f}) {
    for (bool batched : {false, true}) {
      auto cap = render(zoom, batched);
      CHECK(cap.has_value());
      if (!cap)
        continue;
      std::printf("    zoom %.1f batched %d control %d,%d,%d covered "
                  "%d,%d,%d behind %d,%d,%d\n",
                  zoom, batched, at_world(*cap, zoom, {260, 260}).r,
                  at_world(*cap, zoom, {260, 260}).g,
                  at_world(*cap, zoom, {260, 260}).b,
                  at_world(*cap, zoom, {420, 260}).r,
                  at_world(*cap, zoom, {420, 260}).g,
                  at_world(*cap, zoom, {420, 260}).b,
                  at_world(*cap, zoom, {100, 130}).r,
                  at_world(*cap, zoom, {100, 130}).g,
                  at_world(*cap, zoom, {100, 130}).b);
      CHECK(near(at_world(*cap, zoom, {260, 260}), CONTROL));
      // The whole ask: partial overlap tucks, it does not hide or float.
      CHECK(near(at_world(*cap, zoom, {420, 260}), FRONT));
      CHECK(near(at_world(*cap, zoom, {100, 130}), BEHIND));
      CHECK(near(at_world(*cap, zoom, {205, 335}), PANEL));
    }
  }
}

TEST(clipping_follows_the_camera) {
  // The button runs to the panel's edge in the scene above; here a child
  // plainly overhangs, and a scissor left in screen coordinates would cut
  // it in the wrong place at zoom 2.
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, fixture_font());
  fonts.load_font(UIComponent::UNSET_FONT, fixture_font());
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(160), pixels(120)})
                       .with_absolute_position(250, 200)
                       .with_world_anchor(camera_at(2.f), 5.f)
                       .with_corner_radius(0)
                       .with_overflow(Overflow::Hidden)
                       .with_custom_background(PANEL));
  div(h.context(), mk(panel.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(400), pixels(300)})
          .with_absolute_position(-120, -90)
          .with_skip_grid_snap(true)
          .with_corner_radius(0)
          .with_custom_background(CONTROL));
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  WorldQueue<ui_test::TestInputAction> queue(camera_at(2.f));
  queue.panel(panel.ent().id);
  queue.flush(h.context(), fonts);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(at_world(*cap, 2.f, {330, 260}), CONTROL));
  CHECK(near(at_world(*cap, 2.f, {405, 300}), CONTROL));
  CHECK(near(at_world(*cap, 2.f, {420, 260}), BACKDROP));
  CHECK(near(at_world(*cap, 2.f, {240, 260}), BACKDROP));
  CHECK(near(at_world(*cap, 2.f, {330, 330}), BACKDROP));
}

TEST(click_uses_the_camera_it_was_drawn_with) {
  for (float zoom : {0.5f, 1.f, 2.f}) {
    ui_test::ImmTestHarness h;
    Built built = build(h, zoom);
    press(h, camera_at(zoom).world_to_screen({260, 260}));
    CHECK(h.context().hot_id == built.button);
    // Just past the button in world units is just past it on screen too.
    press(h, camera_at(zoom).world_to_screen({260, 300}));
    CHECK(h.context().hot_id != built.button);
  }
}

TEST(covered_control_stops_taking_clicks) {
  ui_test::ImmTestHarness h;
  Built built = build(h, 1.6f);
  h.context().add_world_occluder(camera_at(1.6f), 10.f, {360, 220, 260, 190});
  press(h, camera_at(1.6f).world_to_screen({420, 260}));
  CHECK(h.context().hot_id != built.button);
  // The uncovered half still works, which the old hide hack could not do.
  press(h, camera_at(1.6f).world_to_screen({260, 260}));
  CHECK(h.context().hot_id == built.button);
}

TEST(screen_chrome_wins_over_the_canvas) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(300), pixels(200)})
                       .with_absolute_position(180, 160)
                       .with_world_anchor(camera_at(1.f), 99.f)
                       .with_render_layer(50)
                       .with_custom_background(PANEL));
  auto world_btn = button(h.context(), mk(panel.ent(), 0),
                          ComponentConfig{}
                              .with_size({pixels(240), pixels(60)})
                              .with_absolute_position(30, 70)
                              .with_skip_grid_snap(true)
                              .with_custom_background(CONTROL));
  const Vector2Type screen =
      camera_at(1.f).world_to_screen({260, 260});
  auto chrome = button(h.context(), mk(h.root(), 1),
                       ComponentConfig{}
                           .with_size({pixels(200), pixels(100)})
                           .with_absolute_position(screen.x - 50, screen.y - 25)
                           .with_skip_grid_snap(true)
                           .with_custom_background(CHROME));
  h.layout_only();
  press(h, screen);
  CHECK(h.context().hot_id == chrome.ent().id);
  CHECK(h.context().hot_id != world_btn.ent().id);
}

TEST(higher_panel_wins_and_covers_the_lower_one) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  EntityID lower = -1, upper_panel = -1;
  for (int i = 0; i < 2; ++i) {
    auto panel = div(h.context(), mk(h.root(), i),
                     ComponentConfig{}
                         .with_size({pixels(260), pixels(180)})
                         .with_absolute_position(180.f + i * 100.f, 160)
                         .with_world_anchor(camera_at(1.f), i ? 9.f : 5.f)
                         .with_custom_background(PANEL));
    auto btn = button(h.context(), mk(panel.ent(), 0),
                      ComponentConfig{}
                          .with_size({pixels(200), pixels(60)})
                          .with_absolute_position(30, 70)
                          .with_skip_grid_snap(true)
                          .with_custom_background(CONTROL));
    if (i == 0)
      lower = btn.ent().id;
    else
      upper_panel = panel.ent().id;
    (void)upper_panel;
  }
  h.layout_only();
  // Inside the lower button and under the upper panel's plain body.
  press(h, camera_at(1.f).world_to_screen({300, 200}));
  CHECK(h.context().hot_id != lower);
  press(h, camera_at(1.f).world_to_screen({230, 260}));
  CHECK(h.context().hot_id == lower);
}

TEST(slider_drag_maps_through_the_camera) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(300), pixels(200)})
                       .with_absolute_position(180, 160)
                       .with_world_anchor(camera_at(2.f), 5.f)
                       .with_custom_background(PANEL));
  auto row = div(h.context(), mk(panel.ent(), 0),
                 ComponentConfig{}
                     .with_size({pixels(240), pixels(40)})
                     .with_absolute_position(30, 70)
                     .with_skip_grid_snap(true)
                     .with_transparent_bg());
  float value = 0.f;
  slider(h.context(), mk(row.ent(), 0), value,
         ComponentConfig{}
             .with_size({pixels(230), pixels(32)})
             .with_debug_name("mix"),
         SliderHandleValueLabelPosition::None);
  h.layout_only();
  UIComponent *track = h.find("slider_background");
  CHECK(track != nullptr);
  if (!track)
    return;
  Entity &bg = AutoLayout::to_ent_static(track->id);
  RectangleType rect = track->rect();
  if (bg.has<HasUIModifiers>())
    rect = bg.get<HasUIModifiers>().apply_modifier(rect);
  rect = ::afterhours::ui::detail::resolve_world_transform(bg, rect).rect;
  std::printf("    track %.0f,%.0f %.0fx%.0f\n", rect.x, rect.y, rect.width,
              rect.height);
  const Vector2Type target{rect.x + rect.width * 0.625f,
                           rect.y + rect.height * 0.5f};
  press(h, camera_at(2.f).world_to_screen(target));
  HandleDrags<ui_test::TestInputAction> drags;
  drags.context = &h.context();
  if (bg.has<HasDragListener>())
    drags.for_each_with(bg, bg.get<UIComponent>(),
                        bg.get<HasDragListener>(), 0.f);
  std::printf("    slider value %.3f hot %lld active %lld bg %lld\n", bg.get<HasSliderState>().value,
              (long long)h.context().hot_id, (long long)h.context().active_id,
              (long long)bg.id);
  CHECK(std::abs(bg.get<HasSliderState>().value - 0.6667f) < 0.03f);
}

TEST(camera_maths_and_config) {
  const WorldCamera c = camera_at(1.6f);
  const Vector2Type back = c.screen_to_world(c.world_to_screen({123, 456}));
  CHECK(std::abs(back.x - 123.f) < 0.01f && std::abs(back.y - 456.f) < 0.01f);
  CHECK(c.world_to_screen(c.target).x == c.offset.x);
  ComponentConfig base;
  ComponentConfig over;
  over.with_world_anchor(c, 7.f);
  base.apply_overrides_from(over);
  CHECK(base.world_anchor && base.world_anchor->z == 7.f);
  if (const char *dir = std::getenv("AH_IMM_WORLD_SHOTS")) {
    for (auto [zoom, name] :
         {std::pair{0.7f, "wide.png"}, {1.6f, "zoomed.png"}}) {
      auto cap = render(zoom, false, true);
      CHECK(cap.has_value());
      if (cap)
        CHECK(capture_async::save_png(
            *cap, std::filesystem::path(dir) / name));
    }
  }
}
