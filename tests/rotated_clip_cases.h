// A turned card clips its content to the rectangle it paints, in both
// renderers and on both GPU backends. Samples are chosen where the old
// axis-aligned scissor and the real shape disagree, so a square clip cannot
// pass by looking close.
#pragma once

#include "ui_test_harness.h"
#include <afterhours/src/capture_async.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>

namespace rotated_clip_cases {
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

inline const Color BACKDROP{24, 30, 58, 255};
inline const Color FEED{240, 180, 70, 255};
inline const Color CARD{38, 44, 72, 255};
inline const Color SIBLING{130, 80, 210, 255};

inline Font fixture_font() {
  static Font font = [] {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    return load_font_from_file(path.c_str(), 128);
  }();
  return font;
}

struct Frame {
  std::optional<RGBACapture> capture;
  RectangleType card{};
  float rotation = 0.f;
  Color pixel(Vector2Type p) const {
    const int x = static_cast<int>(std::round(p.x * graphics::render_scale()));
    const int y = static_cast<int>(std::round(p.y * graphics::render_scale()));
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
  // A point named in the card's own unturned coordinates.
  Vector2Type at(float x, float y) const {
    const Vector2Type c{card.x + card.width * .5f,
                        card.y + card.height * .5f};
    const float rad = rotation * 3.14159265f / 180.f;
    const float dx = card.x + x - c.x, dy = card.y + y - c.y;
    return {c.x + dx * std::cos(rad) - dy * std::sin(rad),
            c.y + dx * std::sin(rad) + dy * std::cos(rad)};
  }
};

inline bool near(Color a, Color b, int tol = 10) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

struct Scene {
  float rotation = 24.f;
  bool opt_in = true;
  bool sibling = false;
  bool nested = false;
  Color feed = FEED;
  bool showcase = false;
};

inline Frame render_scene(bool batched, Scene scene = {}) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, fixture_font());
  fonts.load_font(UIComponent::UNSET_FONT, fixture_font());
  h.begin_frame();
  auto cfg = ComponentConfig{}
                 .with_size({pixels(360), pixels(220)})
                 .with_absolute_position(200, 170)
                 .with_skip_grid_snap(true)
                 .with_custom_background(CARD)
                 .with_corner_radius(36)
                 .with_overflow(Overflow::Hidden)
                 .with_debug_name("crt_card");
  if (scene.rotation != 0.f)
    cfg.with_rotation(scene.rotation);
  if (scene.opt_in)
    cfg.with_rotated_clip();
  auto card = div(h.context(), mk(h.root(), 0), cfg);
  // Bigger than the card on every side, which is the whole point.
  auto feed_cfg = ComponentConfig{}
                      .with_size({pixels(560), pixels(360)})
                      .with_absolute_position(-100, -70)
                      .with_skip_grid_snap(true)
                      .with_corner_radius(0)
                      .with_custom_background(scene.feed)
                      .with_debug_name("feed");
  if (scene.showcase)
    feed_cfg.with_on_draw_fg([](RectangleType r) {
      for (int i = 0; i < 14; ++i)
        draw_rectangle({r.x, r.y + i * 26.f, r.width, 13.f},
                       i % 2 ? Color{214, 92, 64, 255}
                             : Color{240, 180, 70, 255});
      draw_circle_v({r.x + 390.f, r.y + 150.f}, 62.f, Color{42, 110, 128, 255});
      draw_circle_v({r.x + 390.f, r.y + 150.f}, 34.f, Color{232, 222, 190, 255});
    });
  auto feed = div(h.context(), mk(card.ent(), 0), feed_cfg);
  (void)feed;
  if (scene.nested) {
    auto inner = div(h.context(), mk(card.ent(), 1),
                     ComponentConfig{}
                         .with_size({pixels(150), pixels(100)})
                         .with_absolute_position(250, 90)
                         .with_skip_grid_snap(true)
                         .with_corner_radius(20)
                         .with_custom_background(Color{30, 90, 110, 255})
                         .with_overflow(Overflow::Hidden)
                         .with_rotated_clip()
                         .with_debug_name("inner"));
    div(h.context(), mk(inner.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(300), pixels(200)})
            .with_absolute_position(-75, -50)
            .with_skip_grid_snap(true)
            .with_corner_radius(0)
            .with_custom_background(Color{70, 200, 170, 255}));
  }
  if (scene.showcase) {
    div(h.context(), mk(card.ent(), 2),
        ComponentConfig{}
            .with_size({pixels(300), pixels(44)})
            .with_absolute_position(84, 18)
            .with_skip_grid_snap(true)
            .with_transparent_bg()
            .with_label("STUDIO FEED")
            .with_alignment(TextAlignment::Left)
            .with_font(UIComponent::DEFAULT_FONT, pixels(26))
            .with_custom_text_color(Color{28, 24, 40, 255}));
    div(h.context(), mk(card.ent(), 3),
        ComponentConfig{}
            .with_size({pixels(340), pixels(34)})
            .with_absolute_position(64, 176)
            .with_skip_grid_snap(true)
            .with_transparent_bg()
            .with_label("the feed stops at the tube")
            .with_alignment(TextAlignment::Left)
            .with_font(UIComponent::DEFAULT_FONT, pixels(20))
            .with_custom_text_color(Color{28, 24, 40, 255}));
  }
  if (scene.sibling || scene.showcase)
    div(h.context(), mk(h.root(), 1),
        ComponentConfig{}
            .with_size({pixels(240), pixels(90)})
            .with_absolute_position(470, 430)
            .with_skip_grid_snap(true)
            .with_corner_radius(14)
            .with_custom_background(SIBLING)
            .with_label(scene.showcase ? "next node paints over" : "")
            .with_alignment(TextAlignment::Left)
            .with_text_offset(18.f, 0.f)
            .with_font(UIComponent::DEFAULT_FONT, pixels(20))
            .with_custom_text_color(Color{245, 240, 255, 255}));
  h.layout_only();
  Frame frame;
  frame.rotation = scene.rotation;
  frame.card = card.ent().get<UIComponent>().rect();
  if (card.ent().has<HasUIModifiers>())
    frame.card = card.ent().get<HasUIModifiers>().apply_modifier(frame.card);
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  return frame;
}

inline void check_card(bool batched) {
  Frame f = render_scene(batched);
  CHECK(f.capture.has_value());
  if (!f.capture)
    return;
  std::printf("    card %.0f,%.0f %.0fx%.0f centre %d,%d,%d\n", f.card.x,
              f.card.y, f.card.width, f.card.height, f.pixel(f.at(180, 110)).r,
              f.pixel(f.at(180, 110)).g, f.pixel(f.at(180, 110)).b);
  CHECK(near(f.pixel(f.at(180, 110)), FEED));
  // Just inside the long edge, and just past it.
  CHECK(near(f.pixel(f.at(180, 8)), FEED));
  CHECK(near(f.pixel(f.at(180, -10)), BACKDROP));
  CHECK(near(f.pixel(f.at(180, 212)), FEED));
  CHECK(near(f.pixel(f.at(180, 230)), BACKDROP));
  // Near the right end the turned card reaches well below where its
  // unturned rectangle stopped; the old scissor cut the feed off there.
  const Vector2Type reach = f.at(330, 200);
  CHECK(reach.y > f.card.y + f.card.height + 20.f);
  CHECK(near(f.pixel(reach), FEED));
  // And the unturned rectangle's own top-right corner is empty now.
  CHECK(near(f.pixel({f.card.x + f.card.width - 12.f, f.card.y + 12.f}),
             BACKDROP));
  // Inside the sharp corner, outside the rounded one.
  CHECK(near(f.pixel(f.at(7, 7)), BACKDROP));
  CHECK(near(f.pixel(f.at(352, 212)), BACKDROP));
}

} // namespace rotated_clip_cases

using namespace rotated_clip_cases;

TEST(immediate_rotated_card_clips_to_its_own_rectangle) { check_card(false); }
TEST(batched_rotated_card_clips_to_its_own_rectangle) { check_card(true); }

TEST(without_the_opt_in_the_rectangle_stays) {
  Frame f = render_scene(false, {.opt_in = false});
  CHECK(f.capture.has_value());
  if (!f.capture)
    return;
  // The pre-existing picture, measured: the feed fills the axis-aligned
  // box's corner and never reaches the turned card's lower right.
  const Color corner =
      f.pixel({f.card.x + f.card.width - 12.f, f.card.y + 12.f});
  std::printf("    square corner %d,%d,%d reach %d,%d,%d\n", corner.r,
              corner.g, corner.b, f.pixel(f.at(330, 200)).r,
              f.pixel(f.at(330, 200)).g, f.pixel(f.at(330, 200)).b);
  CHECK(!near(f.pixel(f.at(330, 200)), FEED));
}

TEST(unturned_opt_in_changes_nothing) {
  Frame f = render_scene(false, {.rotation = 0.f});
  CHECK(f.capture.has_value());
  if (!f.capture)
    return;
  // The rotated opt-in changes nothing unturned: the rounded clip owns
  // this corner either way, so the feed does not fill it.
  CHECK(near(f.pixel(f.at(7, 7)), BACKDROP));
  CHECK(near(f.pixel(f.at(180, 110)), FEED));
  CHECK(near(f.pixel(f.at(-10, 110)), BACKDROP));
  CHECK(near(f.pixel(f.at(370, 110)), BACKDROP));
}

TEST(nested_card_clips_inside_the_outer_one) {
  for (bool batched : {false, true}) {
    Frame f = render_scene(batched, {.nested = true});
    CHECK(f.capture.has_value());
    if (!f.capture)
      continue;
    // Inner content in the middle of the inner card...
    CHECK(near(f.pixel(f.at(300, 130)), Color{70, 200, 170, 255}));
    // ...gone where only the outer feed should be...
    CHECK(near(f.pixel(f.at(230, 130)), FEED));
    // ...and the inner card hangs past the outer edge, where the outer
    // clip still has the last word.
    CHECK(near(f.pixel(f.at(375, 140)), BACKDROP));
  }
}

TEST(translucent_content_is_not_darkened_twice) {
  Frame f = render_scene(false, {.feed = Color{240, 180, 70, 128}});
  CHECK(f.capture.has_value());
  if (!f.capture)
    return;
  const Color got = f.pixel(f.at(180, 110));
  std::printf("    translucent %d,%d,%d\n", got.r, got.g, got.b);
  // Half the feed over the card colour. Compositing a premultiplied target
  // as if it were straight alpha would land near 75 red instead.
  CHECK(near(got, Color{139, 112, 71, 255}, 8));
}

TEST(paint_order_around_the_card_does_not_move) {
  Frame f = render_scene(false, {.sibling = true});
  CHECK(f.capture.has_value());
  if (!f.capture)
    return;
  CHECK(near(f.pixel({590.f, 475.f}), SIBLING));
  CHECK(near(f.pixel(f.at(180, 110)), FEED));
  // Drawing after the detour lands in logical coordinates again.
  Frame again = render_scene(false, {.sibling = true});
  CHECK(again.capture && near(again.pixel({590.f, 475.f}), SIBLING));
}

TEST(targets_are_reused_at_steady_state) {
  render_scene(false);
  const size_t pooled = ::afterhours::detail::clip_target_pool().targets.size();
  render_scene(true);
  render_scene(false);
  CHECK(::afterhours::detail::clip_target_pool().targets.size() == pooled);
  CHECK(pooled <= 8);
}

TEST(hit_testing_uses_the_painted_shape) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(360), pixels(220)})
                      .with_absolute_position(200, 170)
                      .with_skip_grid_snap(true)
                      .with_rotation(24.f)
                      .with_corner_radius(36)
                      .with_overflow(Overflow::Hidden)
                      .with_rotated_clip());
  auto btn = button(h.context(), mk(card.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(560), pixels(360)})
                        .with_absolute_position(-100, -70)
                        .with_skip_grid_snap(true)
                        .with_debug_name("feed_button"));
  h.layout_only();
  Frame f;
  f.rotation = 24.f;
  f.card = card.ent().get<UIComponent>().rect();
  if (card.ent().has<HasUIModifiers>())
    f.card = card.ent().get<HasUIModifiers>().apply_modifier(f.card);
  Entity &ent = btn.ent();
  const auto &cmp = ent.get<UIComponent>();
  const auto hits = [&](Vector2Type p) {
    return ::afterhours::ui::detail::point_in_hit_rect(ent, cmp,
                                     input::MousePosition{p.x, p.y});
  };
  CHECK(hits(f.at(180, 110)));
  CHECK(hits(f.at(330, 200)));
  CHECK(!hits(f.at(7, 7)));
  CHECK(!hits({f.card.x + f.card.width - 12.f, f.card.y + 12.f}));
  CHECK(!hits(f.at(180, -10)));
}

TEST(shape_contains_and_bounds) {
  const RotatedClipShape shape{{0.f, 0.f, 200.f, 100.f}, 90.f, 0.f, 8, {}};
  CHECK(shape.contains({100.f, 140.f}));
  CHECK(!shape.contains({10.f, 10.f}));
  const RectangleType b = shape.bounds();
  CHECK(std::abs(b.width - 100.f) < 1.f && std::abs(b.height - 200.f) < 1.f);
  ComponentConfig base;
  ComponentConfig over;
  over.with_rotated_clip();
  base.apply_overrides_from(over);
  CHECK(base.rotated_clip);
}

TEST(drawing_level_clip_and_showcase) {
  // The raw-draw form a CRT feed uses when it is not a widget at all.
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  const bool ok = with_rotated_clip(
      RotatedClipShape{{300.f, 200.f, 200.f, 140.f}, -18.f, 0.4f, 8,
                       std::bitset<4>().set()},
      [] { draw_rectangle({0.f, 0.f, 800.f, 600.f}, FEED); });
  graphics::end_frame();
  CHECK(ok);
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (capture) {
    Frame f;
    f.capture = capture;
    CHECK(near(f.pixel({400.f, 270.f}), FEED));
    CHECK(near(f.pixel({300.f, 200.f}), BACKDROP));
    CHECK(near(f.pixel({100.f, 100.f}), BACKDROP));
  }
  if (const char *path = std::getenv("AH_ROTATED_CLIP_SHOT")) {
#ifdef AFTER_HOURS_SOKOL
    Frame shot = render_scene(false, {.nested = true, .showcase = true});
#else
    Frame shot = render_scene(true, {.nested = true, .showcase = true});
#endif
    CHECK(shot.capture.has_value());
    if (shot.capture)
      CHECK(capture_async::save_png(*shot.capture, std::filesystem::path(path)));
  }
}
