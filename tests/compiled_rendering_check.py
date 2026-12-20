#!/usr/bin/env python3
"""Render the same widgets compiled and header-only, and compare.

The renderer tests own what the pixels should be. This owns the split:
a none game that collects every command kind, executes the buffer, and
renders one widget scene through both renderers into the recorded draw
calls; a raylib game that renders that scene and a command buffer
headless and samples the frame; and, on Apple, a sokol game that
collects commands so the ui units link on that backend too. Each source
is also built header-only and the output has to match byte for byte.

It also checks the include claim from the dependency file rather than
from a comment: component configuration, compiled, must not reach the
command buffer, the arena, the text rasterisers or the render counters.

    python3 tests/compiled_rendering_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
        [--raylib-prefix /opt/homebrew/opt/raylib]
"""

import argparse
import platform
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

SCENE = r'''
struct Scene {
  EntityID scroll = -1;
  EntityID label = -1;
  EntityID button_id = -1;
  EntityID scrolled = -1;
};

// One scene with something for every moved body to do: a gradient with
// interior stops, lines, a border, glow and shadow, opacity, custom
// draws behind, in front and over the subtree, wrapped and styled text
// with effects, a focused button, a scroll view taller than its
// viewport, a diagonal and a hidden widget that must draw nothing.
Scene build_scene(ui_test::ImmTestHarness &h) {
  h.begin_frame();
  Scene scene;
  auto panel = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(360), pixels(230)})
          .with_absolute_position(20, 20)
          .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                {0.5f, Color{0, 200, 0, 255}},
                                {1.f, Color{0, 0, 255, 255}}})
          .with_border(Color{255, 255, 255, 255}, 3.f)
          .with_corner_radius(18.f)
          .with_line(Vector2Type{0.f, 1.f}, Vector2Type{1.f, 0.f},
                     Color{255, 220, 60, 255}, 3.f)
          .with_glow(Color{80, 120, 255, 160}, 10.f)
          .with_hard_shadow(5.f, 6.f, Color{0, 0, 0, 120})
          .with_opacity(0.9f)
          .with_on_draw_bg([](RectangleType r) {
            draw_rectangle(RectangleType{r.x + 6, r.y + 6, 24, 10},
                           Color{255, 255, 255, 255});
          })
          .with_on_draw_fg([](RectangleType r) {
            draw_rectangle(RectangleType{r.x + r.width - 30, r.y + 6, 24, 10},
                           Color{0, 0, 0, 255});
          })
          .with_on_draw_over([](RectangleType r) {
            draw_rectangle(
                RectangleType{r.x + 6, r.y + r.height - 16, 40, 8},
                Color{255, 128, 0, 255});
          })
          .with_debug_name("panel"));
  auto label = div(
      h.context(), mk(panel.ent(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(300), pixels(90)})
          .with_label("The quick brown fox jumps over the lazy dog "
                      "and keeps going past the end of the box")
          .with_font(UIComponent::DEFAULT_FONT, pixels(24))
          .with_text_overflow(TextOverflow::Wrap)
          .with_custom_text_color(Color{255, 255, 255, 255})
          .with_debug_name("wrapped"));
  scene.label = label.ent().id;
  div(h.context(), mk(panel.ent(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(300), pixels(50)})
          .with_styled_label({TextSpan{"AB", Color{255, 255, 255, 255}},
                              TextSpan{"CD", Color{200, 220, 255, 255}}})
          .with_font(UIComponent::DEFAULT_FONT, pixels(32))
          .with_text_effects(
              TextEffects{}
                  .with_shadow(TextShadow::blurred(Color{0, 0, 0, 200}, 6.f))
                  .with_gradient(Color{255, 0, 0, 255},
                                 Color{0, 0, 255, 255}))
          .with_debug_name("styled"));
  div(h.context(), mk(panel.ent(), 2),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(120), pixels(30)})
          .with_label("a label far too long for its box")
          .with_font(UIComponent::DEFAULT_FONT, pixels(24))
          .with_text_overflow(TextOverflow::Ellipsis)
          .with_debug_name("clipped"));
  auto btn = button(h.context(), mk(h.root(), 1),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(140), pixels(44)})
                        .with_absolute_position(20, 290)
                        .with_label("Press")
                        .with_debug_name("button"));
  scene.button_id = btn.ent().id;
  h.context().visual_focus_id = btn.ent().id;
  auto view = div(h.context(), mk(h.root(), 2),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(200), pixels(110)})
                      .with_absolute_position(430, 20)
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_debug_name("view"));
  scene.scroll = view.ent().id;
  view.ent().get<HasScrollView>().scrollbar_thumb_color =
      Color{231, 17, 53, 255};
  scene.scrolled = div(h.context(), mk(view.ent(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(200), pixels(420)})
          .with_custom_background(Color{40, 160, 90, 255})
          .with_label("scrolled")
          .with_debug_name("scrolled")).ent().id;
  line(h.context(), mk(h.root(), 3), Vector2Type{0.f, 0.f},
       Vector2Type{1.f, 1.f}, Color{255, 220, 60, 255}, 4.f,
       ComponentConfig{}
           .with_size(ComponentSize{pixels(160), pixels(90)})
           .with_absolute_position(430, 180)
           .with_debug_name("diagonal"));
  div(h.context(), mk(h.root(), 4),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(80), pixels(40)})
          .with_absolute_position(650, 300)
          .with_custom_background(Color{255, 0, 255, 255})
          .with_hidden(true)
          .with_debug_name("hidden"));
  return scene;
}

void settle_scroll(ui_test::ImmTestHarness &h, Scene scene) {
  h.layout_only();
  auto &entity = UICollectionHolder::getEntityForID(scene.scroll).asE();
  auto &scroll = entity.get<HasScrollView>();
  scroll.viewport_size = {200, 110};
  scroll.content_size = {200, 420};
  scroll.scroll_offset = {0.f, 40.f};
}
'''

NONE_MAIN = r'''
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Config first: the harness picks the none backend when no macro is
// visible, and in a compiled game the backend lives in the config file.
#include "src/config.h"
#include "tests/ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
''' + SCENE + r'''
void show_calls(const char *what) {
  std::printf("%s %zu calls\n", what, capture::calls().size());
  for (const auto &c : capture::calls())
    std::printf("  %-18s %7.2f %7.2f %7.2f %7.2f %d,%d,%d,%d layer %d %s\n",
                c.op.c_str(), c.rect.x, c.rect.y, c.rect.width, c.rect.height,
                c.color.r, c.color.g, c.color.b, c.color.a, c.layer,
                c.text.c_str());
}

void commands() {
  GradientFill fill{Color{20, 20, 20, 255}, Color{240, 240, 240, 255}, true,
                    {{0.5f, Color{255, 0, 0, 255}}}};
  Color hint = gradient_background_hint(fill);
  std::printf("gradient stops %zu hint %d,%d,%d visible %d point %.1f %.1f\n",
              fill.stops().size(), hint.r, hint.g, hint.b,
              fill.any_visible_stop(),
              line_point(RectangleType{10, 20, 100, 50}, {0.5f, 0.5f}).x,
              line_point(RectangleType{10, 20, 100, 50}, {0.5f, 0.5f}).y);
  std::printf("sizeof primitive %zu buffer %zu types %zu %zu\n",
              sizeof(RenderPrimitive), sizeof(RenderCommandBuffer),
              sizeof(TextEffectData), sizeof(GradientFill));

  Arena sorted_arena(64 * 1024);
  RenderCommandBuffer sorted(sorted_arena);
  sorted.add_rectangle({0, 0, 4, 4}, Color{1, 0, 0, 255}, 20, 1);
  sorted.add_rectangle({0, 0, 4, 4}, Color{2, 0, 0, 255}, 0, 2);
  sorted.add_rectangle({0, 0, 4, 4}, Color{3, 0, 0, 255}, 10, 3);
  sorted.add_rectangle({0, 0, 4, 4}, Color{4, 0, 0, 255}, 0, 4);
  sorted.sort();
  std::printf("sorted");
  for (const auto &c : sorted.commands())
    std::printf(" %d:%d", c.layer, static_cast<int>(c.entity_id));
  std::printf(" size %zu empty %d arena %zu\n", sorted.size(), sorted.empty(),
              get_render_arena().capacity());

  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  graphics::ShaderType shader{};
  shader.id = 7;
  TextureType texture{16.f, 16.f};
  const std::vector<GradientStop> stops{{0.25f, Color{0, 255, 0, 255}},
                                        {0.75f, Color{255, 255, 0, 255}}};
  RenderPrimitive::CustomDrawFn custom = [](RectangleType r) {
    draw_rectangle(r, Color{9, 8, 7, 255});
  };
  RenderPrimitive::CustomDrawContextFn context =
      [](const RenderPrimitive::DrawContext &d) {
        draw_rectangle(RectangleType{d.rect.x, d.rect.y, d.rect.width * d.scale,
                                     d.rect.height},
                       Color{7, 8, 9, 255});
      };
  buffer.add_scissor_start(0, 0, 640, 480, 0, 1);
  buffer.add_rectangle({10, 10, 80, 40}, Color{255, 0, 0, 255}, 0, 1, 15.f);
  buffer.add_rounded_rectangle({100, 10, 80, 40}, Color{0, 200, 0, 255}, 0.4f,
                               8, std::bitset<4>("1010"), 0, 2);
  buffer.add_gradient_rectangle({190, 10, 120, 40}, Color{255, 0, 0, 255},
                                Color{0, 0, 255, 255}, true, 0, 3, 0.f, 0.f,
                                0.f, 0.3f, 8, std::bitset<4>().set(), stops);
  buffer.add_border({10, 60, 80, 40}, Color{255, 255, 255, 255}, 0.3f, 8,
                    std::bitset<4>().set(), 3.f, 0, 4, BorderEdge::Top);
  buffer.add_rectangle_outline({100, 60, 80, 40}, Color{0, 0, 255, 255}, 0, 5,
                               2.f);
  buffer.add_rounded_rectangle_outline({190, 60, 80, 40},
                                       Color{255, 128, 0, 255}, 0.5f, 8,
                                       std::bitset<4>().set(), 0, 6, 2.f);
  buffer.add_line({10, 120}, {180, 110}, 3.f, Color{255, 220, 60, 255}, 0, 7);
  buffer.add_ring(230, 130, 12, 24, 24, Color{0, 255, 255, 255}, 0, 8);
  buffer.add_ring_segment(290, 130, 12, 24, 0.f, 180.f, 24,
                          Color{255, 0, 255, 255}, 0, 9);
  buffer.add_nine_slice({330, 100, 90, 60}, texture, 4, 4, 4, 4,
                        Color{255, 255, 255, 255}, 0, 10);
  buffer.add_image({430, 100, 64, 64}, {0, 0, 16, 16}, texture,
                   Color{200, 220, 255, 255}, 0, 11);
  buffer.add_text({10, 180, 300, 40}, "FLIGHT", UIComponent::DEFAULT_FONT,
                  32.f, Color{255, 255, 255, 255}, TextAlignment::Center, 0,
                  12, TextStroke{Color{0, 0, 0, 255}, 2.f}, std::nullopt, 0.f,
                  0.f, 0.f, 0.f,
                  TextEffects{}
                      .with_shadow(TextShadow::blurred(Color{0, 0, 0, 200}, 6.f))
                      .with_gradient(Color{255, 0, 0, 255},
                                     Color{0, 0, 255, 255})
                      .with_chromatic(Color{0, 255, 255, 200},
                                      Color{255, 0, 0, 200}, 2.f));
  const std::vector<TextUnitInstance> units{
      {"a", 0.f, 0.f, 24.f, Color{255, 255, 255, 255}, 30.f},
      {"b", 18.f, 4.f, 24.f, Color{200, 220, 255, 255}, -15.f}};
  buffer.add_text_units({10, 230, 300, 40}, units.data(), units.size(),
                        UIComponent::DEFAULT_FONT, 0, 13);
  buffer.add_custom({330, 180, 40, 20}, &custom, 0, 14);
  buffer.add_custom({380, 180, 40, 20}, &context, 2.f, 0, 15);
  buffer.add_blend_start(blend::Mode::Additive, 0, 16);
  buffer.add_rectangle({440, 180, 40, 20}, Color{10, 20, 30, 255}, 0, 16);
  buffer.add_blend_end(0, 16);
  buffer.add_shader_start(&shader, 0, 17);
  buffer.add_rectangle({490, 180, 40, 20}, Color{30, 20, 10, 255}, 0, 17);
  buffer.add_shader_end(0, 17);
  buffer.add_scissor_end(0, 1);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  capture::clear();
  BatchedRenderer renderer;
  renderer.render(buffer, fonts);
  const auto &s = renderer.stats();
  std::printf("buffer %zu stats %zu %zu %zu %zu %zu %zu %zu draws %zu "
              "binds %zu creates %zu\n",
              buffer.size(), s.total_commands, s.rectangle_batches,
              s.text_commands, s.image_commands, s.scissor_operations,
              s.blend_operations, s.shader_operations, s.draws, s.binds,
              s.creates);
  show_calls("commands");

  Arena tiny(320);
  RenderCommandBuffer small(tiny, 1);
  small.add_text({0, 0, 300, 40}, std::string(400, 'x'),
                 UIComponent::DEFAULT_FONT, 24.f, Color{255, 255, 255, 255},
                 TextAlignment::Left, 0, 1);
  std::printf("exhausted arena commands %zu\n", small.size());
}

void detail_calls() {
  ui_test::ImmTestHarness h;
  Scene scene = build_scene(h);
  settle_scroll(h, scene);
  Entity &label = UICollectionHolder::getEntityForID(scene.label).asE();
  Entity &scroll = UICollectionHolder::getEntityForID(scene.scroll).asE();
  Entity &scrolled = UICollectionHolder::getEntityForID(scene.scrolled).asE();
  FontManager &fonts = *h.render_font();
  RectangleType snapped =
      afterhours::ui::detail::snap_origin({10.4f, 20.6f, 100, 40}, ScalingMode::Adaptive, 2.f);
  RectangleType offset = afterhours::ui::detail::apply_text_offset(
      {10, 20, 100, 40}, TextAlignment::Right, 6.f, 3.f);
  Color tint = afterhours::ui::detail::resolve_image_tint(label, 0.5f);
  auto stroke = afterhours::ui::detail::border_stroke(
      Border::all(Color{255, 255, 255, 255}, pixels(2.f)), 0.3f,
      std::bitset<4>().set());
  RectangleType fill = afterhours::ui::detail::fill_rect_for(label, {10, 20, 100, 40});
  std::printf("geometry %.2f %.2f %.2f %.2f %.2f tint %d,%d,%d,%d border %d %d "
              "fill %.1f %.1f cursor %d %d\n",
              snapped.x, snapped.y, offset.x, offset.y, offset.width, tint.r,
              tint.g, tint.b, tint.a, stroke.has_value(),
              stroke ? static_cast<int>(stroke->first) : -1, fill.width,
              fill.height, to_cursor_id(CursorType::Pointer),
              to_cursor_id(CursorType::ResizeV));
  std::printf("walks opacity %.3f hidden %d clip %d scroll %.1f %.1f "
              "scissor %.1f %.1f\n",
              afterhours::ui::detail::compute_effective_opacity(label),
              afterhours::ui::detail::is_hidden_for_render(label),
              afterhours::ui::detail::find_clip_ancestor(scrolled).valid(),
              afterhours::ui::detail::get_scroll_offset(scrolled).x,
              afterhours::ui::detail::get_scroll_offset(scrolled).y,
              afterhours::ui::detail::get_scroll_scissor_rect(scrolled).width,
              afterhours::ui::detail::get_scroll_scissor_rect(scrolled).height);
  afterhours::ui::detail::update_scroll_view_content_size(scroll);
  std::printf("content %.1f %.1f\n",
              scroll.get<HasScrollView>().content_size.x,
              scroll.get<HasScrollView>().content_size.y);
  for (TextOverflow overflow :
       {TextOverflow::Clip, TextOverflow::Wrap, TextOverflow::Ellipsis}) {
    auto placed = position_text_ex(fonts, "the quick brown fox jumps over",
                                   {0, 0, 160, 70}, TextAlignment::Center,
                                   {5, 5}, 24.f, 0.f, overflow, false);
    std::printf("placed %d %.2f %.2f %.2f %.2f fits %d\n",
                static_cast<int>(overflow), placed.rect.x, placed.rect.y,
                placed.rect.width, placed.rect.height, placed.text_fits);
  }
  TextMeasureCache cache;
  cache.set_measure_function(
      [](std::string_view text, std::string_view, float size, float) {
        return Vector2Type{static_cast<float>(text.size()) * size * 0.5f, size};
      });
  auto wrapped = measure_text_wrapped(cache, "one two three four five six",
                                      UIComponent::DEFAULT_FONT, 20.f, 110.f);
  std::printf("wrapped %.2f %.2f %d\n", wrapped.width, wrapped.height,
              wrapped.line_count);
  const HasLabel &has_label = label.get<HasLabel>();
  Color colour = afterhours::ui::detail::resolve_label_color(has_label, h.context().theme);
  TextEffects effects =
      TextEffects{}
          .with_shadow(TextShadow::blurred(Color{0, 0, 0, 200}, 6.f))
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255});
  RectangleType clip = afterhours::ui::detail::label_clip_rect(
      {40, 40, 300, 60}, effects, TextStroke{Color{0, 0, 0, 255}, 2.f});
  auto part = afterhours::ui::detail::effects_for_part(effects, 50.f, 100.f, 200.f);
  auto origin = resolved_text_origin(label, fonts, h.context().theme, 600.f);
  std::printf("label colour %d,%d,%d,%d line %.2f opacity %d clip %.2f %.2f "
              "%.2f %.2f part %d,%d origin %.2f %.2f %.2f %d\n",
              colour.r, colour.g, colour.b, colour.a,
              afterhours::ui::detail::resolved_line_height(has_label, label.get<UIComponent>(),
                                           600.f),
              afterhours::ui::detail::effects_with_opacity(has_label, 0.5f).any(), clip.x,
              clip.y, clip.width, clip.height,
              part.gradient ? part.gradient->from.r : -1,
              part.gradient ? part.gradient->to.b : -1, origin->origin.x,
              origin->origin.y, origin->font_size, origin->text_fits);
  warn_ignored_label_padding(label, label.get<UIComponent>());
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
  afterhours::ui::detail::register_label_for_testing(label, "wrapped", {20, 20, 300, 90},
                                     800.f, 600.f);
#endif
  capture::clear();
  std::printf("draw text %d runs %d\n",
              draw_text_in_rect(fonts, "one two three four five six seven",
                                {0, 0, 180, 80}, TextAlignment::Left,
                                Color{255, 255, 255, 255}, true, std::nullopt,
                                std::nullopt, 0.f, 0.f, 0.f, TextOverflow::Wrap,
                                0.f, 24.f, false),
              draw_runs_in_rect(fonts,
                                {TextSpan{"AB", Color{255, 0, 0, 255}},
                                 TextSpan{"CD", Color{0, 0, 255, 255}}},
                                {0, 100, 300, 50}, TextAlignment::Left, false,
                                std::nullopt, std::nullopt, 0.f, 0.f, 0.f,
                                TextOverflow::Clip, 0.f, 32.f, "ABCD"));
  afterhours::ui::detail::draw_text_overflow_debug({0, 0, 180, 80});
  draw_radial_glow({100, 200}, 60.f, 30.f, Color{80, 120, 255, 180}, 6);
  TextureType texture{32.f, 16.f};
  Vector2Type at = position_texture(
      texture, {64, 32}, {10, 20, 200, 100},
      texture_manager::HasTexture::Alignment::Center, {5, 5});
  draw_texture_in_rect(texture, {10, 240, 200, 100},
                       texture_manager::HasTexture::Alignment::Center);
  std::printf("texture at %.2f %.2f\n", at.x, at.y);
  show_calls("detail");
}

int main() {
  commands();
  detail_calls();
  for (bool batched : {false, true}) {
    ui_test::ImmTestHarness h;
    Scene scene = build_scene(h);
    settle_scroll(h, scene);
    if (batched)
      h.render_batched();
    else
      h.render();
    show_calls(batched ? "batched scene" : "immediate scene");
  }
  return 0;
}
'''

RAYLIB_MAIN = r'''
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

// Config first: the harness picks the none backend when no macro is
// visible, and in a compiled game the backend lives in the config file.
#include "src/config.h"
#include "tests/ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
''' + SCENE + r'''
Color pixel(const RGBACapture &capture, int x, int y) {
  const size_t i =
      (static_cast<size_t>(y) * capture.width + static_cast<size_t>(x)) * 4;
  return Color{capture.pixels[i], capture.pixels[i + 1], capture.pixels[i + 2],
               capture.pixels[i + 3]};
}

void show_frame(const char *what, const RGBACapture &capture) {
  std::printf("%s %dx%d\n", what, capture.width, capture.height);
  // Interiors, not edges: a one-pixel antialiasing difference between an
  // -O2 library and an -O0 header is not what this test is about, and a
  // renderer that drops a gradient, a line, a scrollbar or a custom draw
  // still fails every one of these.
  for (auto [x, y] : {std::pair{40, 120}, {200, 120}, {350, 120}, {26, 30},
                      {355, 30}, {40, 240}, {90, 312}, {500, 70}, {510, 225},
                      {690, 320}, {700, 500}, {28, 140}, {620, 70}}) {
    Color c = pixel(capture, x, y);
    std::printf("  %3d,%3d %d,%d,%d,%d\n", x, y, c.r, c.g, c.b, c.a);
  }
  int red = 0, green = 0, blue = 0, yellow = 0, lit = 0;
  for (size_t i = 0; i + 3 < capture.pixels.size(); i += 4) {
    int r = capture.pixels[i], g = capture.pixels[i + 1],
        b = capture.pixels[i + 2];
    red += r > 180 && g < 90 && b < 90;
    green += g > 130 && r < 110 && b < 110;
    blue += b > 180 && r < 90 && g < 120;
    yellow += r > 200 && g > 170 && b < 120;
    lit += r + g + b > 60;
  }
  // Buckets of a hundred pixels, so the counts say the scene was painted
  // without pretending two optimisation levels rasterise identically.
  std::printf("  buckets red %d green %d blue %d yellow %d lit %d\n",
              red / 100, green / 100, blue / 100, yellow / 100, lit / 1000);
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_NONE);
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) {
    std::printf("headless init failed\n");
    return 0;
  }
  raylib::SetTraceLogLevel(raylib::LOG_NONE);
  for (bool batched : {false, true}) {
    ui_test::ImmTestHarness h;
    Scene scene = build_scene(h);
    FontManager fonts;
    fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
    settle_scroll(h, scene);
    graphics::begin_frame();
    graphics::clear_background(Color{0, 0, 0, 255});
    if (batched)
      RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts, 0.f);
    else
      RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts, 0.f);
    graphics::end_frame();
    auto capture = capture_render_texture_rgba(graphics::get_render_texture());
    std::printf("scene capture %d\n", capture.has_value());
    if (capture)
      show_frame(batched ? "batched scene" : "immediate scene", *capture);
  }

  // The buffer on its own, so a command kind the widget scene does not
  // emit still has to land on the frame.
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  const std::vector<GradientStop> stops{{0.5f, Color{0, 220, 0, 255}}};
  RenderPrimitive::CustomDrawFn custom = [](RectangleType r) {
    draw_rectangle(r, Color{255, 128, 0, 255});
  };
  buffer.add_scissor_start(0, 0, 800, 600, 0, 1);
  buffer.add_gradient_rectangle({20, 20, 240, 80}, Color{255, 0, 0, 255},
                                Color{0, 0, 255, 255}, true, 0, 1, 0.f, 0.f,
                                0.f, 0.3f, 8, std::bitset<4>().set(), stops);
  buffer.add_rounded_rectangle({300, 20, 120, 80}, Color{0, 200, 0, 255}, 0.5f,
                               12, std::bitset<4>().set(), 0, 2);
  buffer.add_border({460, 20, 120, 80}, Color{255, 255, 255, 255}, 0.3f, 12,
                    std::bitset<4>().set(), 6.f, 0, 3);
  buffer.add_line({20, 160}, {260, 140}, 5.f, Color{255, 220, 60, 255}, 0, 4);
  buffer.add_ring(340, 170, 18, 36, 32, Color{0, 255, 255, 255}, 0, 5);
  buffer.add_ring_segment(460, 170, 18, 36, 0.f, 180.f, 32,
                          Color{255, 0, 255, 255}, 0, 6);
  buffer.add_rectangle_outline({540, 130, 100, 80}, Color{255, 255, 255, 255},
                               0, 7, 5.f);
  buffer.add_text({20, 240, 360, 60}, "FLIGHT", UIComponent::DEFAULT_FONT,
                  44.f, Color{255, 255, 255, 255}, TextAlignment::Left, 0, 8,
                  std::nullopt, std::nullopt, 0.f, 0.f, 0.f, 0.f,
                  TextEffects{}
                      .with_shadow(TextShadow::blurred(Color{0, 0, 0, 220}, 6.f))
                      .with_gradient(Color{255, 0, 0, 255},
                                     Color{0, 0, 255, 255}));
  const std::vector<TextUnitInstance> units{
      {"a", 0.f, 0.f, 36.f, Color{255, 255, 255, 255}, 20.f},
      {"b", 30.f, 6.f, 36.f, Color{200, 220, 255, 255}, -12.f}};
  buffer.add_text_units({420, 240, 200, 60}, units.data(), units.size(),
                        UIComponent::DEFAULT_FONT, 0, 9);
  buffer.add_custom({20, 340, 90, 40}, &custom, 0, 10);
  buffer.add_blend_start(blend::Mode::Additive, 0, 11);
  buffer.add_rectangle({150, 340, 90, 40}, Color{0, 90, 160, 255}, 0, 11);
  buffer.add_blend_end(0, 11);
  buffer.add_scissor_start(300, 340, 60, 40, 0, 12);
  buffer.add_rectangle({280, 330, 160, 80}, Color{200, 40, 40, 255}, 0, 12);
  buffer.add_scissor_end(0, 12);
  buffer.add_scissor_end(0, 1);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  BatchedRenderer renderer;
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  renderer.render(buffer, fonts);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  const auto &s = renderer.stats();
  std::printf("commands %zu stats %zu %zu %zu %zu capture %d\n", buffer.size(),
              s.total_commands, s.text_commands, s.scissor_operations,
              s.blend_operations, capture.has_value());
  if (capture) {
    for (auto [x, y] : {std::pair{40, 60}, {140, 60}, {240, 60}, {360, 60},
                        {520, 23}, {140, 150}, {340, 140}, {590, 132},
                        {60, 360}, {190, 360}, {330, 360}, {290, 360},
                        {700, 500}}) {
      Color c = pixel(*capture, x, y);
      std::printf("  command %3d,%3d %d,%d,%d,%d\n", x, y, c.r, c.g, c.b, c.a);
    }
    show_frame("commands", *capture);
  }
  graphics::shutdown();
  return 0;
}
'''

SOKOL_MAIN = r'''
#include <cstdio>
#include <vector>

#include "src/plugins/ui/context.h"
#include "src/plugins/ui/component_config.h"
#include "src/plugins/ui/rendering.h"

using namespace afterhours;
using namespace afterhours::ui;

int main() {
  // Collecting, not executing: there is no GPU here, and the sokol
  // pixel tests own that. This is the ui units building and linking on
  // sokol with the one SOKOL_IMPL unit beside them.
  Arena arena(64 * 1024);
  RenderCommandBuffer buffer(arena);
  buffer.add_gradient_rectangle({10, 10, 120, 40}, Color{255, 0, 0, 255},
                                Color{0, 0, 255, 255}, true, 10, 3);
  buffer.add_text({10, 60, 300, 40}, "FLIGHT", UIComponent::DEFAULT_FONT,
                  32.f, Color{255, 255, 255, 255}, TextAlignment::Center, 0, 4,
                  std::nullopt, std::nullopt, 0.f, 0.f, 0.f, 0.f,
                  TextEffects{}.with_gradient(Color{255, 0, 0, 255},
                                              Color{0, 0, 255, 255}));
  buffer.add_ring(200, 130, 12, 24, 24, Color{0, 255, 255, 255}, 0, 5);
  buffer.sort();
  GradientFill fill{Color{20, 20, 20, 255}, Color{240, 240, 240, 255}};
  std::printf("commands %zu first %d hint %d cursor %d arena %zu types %zu\n",
              buffer.size(), static_cast<int>(buffer.commands()[0].type),
              gradient_background_hint(fill).r, to_cursor_id(CursorType::Text),
              get_render_arena().capacity(), sizeof(RenderPrimitive));
  for (const auto &c : buffer.commands())
    std::printf("  %d layer %d entity %d\n", static_cast<int>(c.type), c.layer,
                static_cast<int>(c.entity_id));
  return 0;
}
'''

CONFIG_PROBE = r'''
#include "src/plugins/ui/context.h"
#include "src/plugins/ui/component_config.h"
using namespace afterhours::ui::imm;
ComponentConfig probe() {
  return ComponentConfig{}
      .with_gradient({255, 0, 0, 255}, {0, 0, 255, 255})
      .with_line({0.f, 0.f}, {1.f, 1.f}, {255, 220, 60, 255}, 2.f)
      .with_on_draw_fg([](afterhours::RectangleType) {});
}
'''

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem {include} -isystem $(AH_ROOT)/vendor -isystem {brew} -DFMT_HEADER_ONLY {extra_include}
CXX := {cxx}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: main.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
{extra_rules}
game: game.o $(AH_CONFIG_CHECK_OBJ) {extra_objects} $(AH_LIB)
\t$(CXX) $^ {link} -o $@
-include game.o.d
"""

SOKOL_RULE = """
sokol_impl.o: $(AH_ROOT)/examples/web/sokol_impl.cc
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -x objective-c++ -c $< -o $@
"""


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-6000:])


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def symbols(obj):
    undefined, defined = set(), set()
    for line in run(["nm", str(obj)]).stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        kind, name = parts[-2], parts[-1]
        (undefined if kind == "U" else defined).add(name)
    return undefined, defined


def has(names, needle):
    return any(needle in name for name in names)


def build(work, args, main, config, extra_include="", link="", sokol=False):
    (work / "include").mkdir(parents=True, exist_ok=True)
    if not (work / "include" / "afterhours").exists():
        (work / "include" / "afterhours").symlink_to(ROOT)
    (work / "main.cpp").write_text(main)
    (work / "afterhours_config.h").write_text(config)
    (work / "Makefile").write_text(MAKEFILE.format(
        root=ROOT, include=work / "include", brew=args.brew_include,
        extra_include=extra_include, cxx=args.cxx,
        extra_rules=SOKOL_RULE if sokol else "",
        extra_objects="sokol_impl.o" if sokol else "", link=link))
    return run(["make", "-j2"], cwd=work)


def header_only(work, args, extra_include=None, link=(), sokol=False):
    common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
              "-isystem", str(work / "include"),
              "-isystem", str(ROOT / "vendor"),
              "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
              "-I", str(work),
              '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    if extra_include:
        common += ["-I", extra_include]
    steps = [run(common + ["-c", str(work / "main.cpp"),
                           "-o", str(work / "plain.o")])]
    objects = [str(work / "plain.o")]
    if sokol:
        steps.append(run(common + ["-x", "objective-c++", "-c",
                                   str(ROOT / "examples/web/sokol_impl.cc"),
                                   "-o", str(work / "plain_sokol_impl.o")]))
        objects.append(str(work / "plain_sokol_impl.o"))
    steps.append(run([args.cxx] + objects + list(link) +
                     ["-o", str(work / "game_header_only")]))
    return steps


def agree(work, what):
    compiled = run([str(work / "game")], cwd=work)
    plain = run([str(work / "game_header_only")], cwd=work)
    if compiled.stdout != plain.stdout:
        left, right = compiled.stdout.splitlines(), plain.stdout.splitlines()
        shown = [f"compiled {a}\nheader   {b}"
                 for a, b in zip(left, right) if a != b][:20]
        check(False, what, "\n".join(shown) +
              f"\n{len(left)} lines against {len(right)}\n" +
              compiled.stderr[-1000:] + plain.stderr[-1000:])
        return compiled.stdout
    check(compiled.returncode == 0 and plain.returncode == 0 and
          compiled.stdout, what, compiled.stderr + plain.stderr)
    print("".join("    " + line
                  for line in compiled.stdout.splitlines(True)[:70]))
    if len(compiled.stdout.splitlines()) > 70:
        print(f"    ... {len(compiled.stdout.splitlines())} lines in all")
    return compiled.stdout


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    parser.add_argument("--raylib-prefix", default="/opt/homebrew/opt/raylib")
    args = parser.parse_args()
    darwin = platform.system() == "Darwin"

    with tempfile.TemporaryDirectory(prefix="afterhours-rendering-") as tmp:
        top = Path(tmp)
        work = top / "none"
        work.mkdir()
        built = build(work, args, NONE_MAIN, """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTERHOURS_ENABLE_PROFILING 1
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 38
""")
        check(built.returncode == 0,
              "none: the glue builds core and ui, and the game links",
              built.stdout + built.stderr)
        if built.returncode:
            return 1
        lines = [line for line in built.stdout.splitlines()
                 if "/obj/src/lib/" in line and " -c " in line]
        check(all("-O2 -gline-tables-only" in line for line in lines) and
              len(lines) == 8,
              "none: eight library objects at -O2 -gline-tables-only",
              built.stdout)
        again = run(["make", "-j2"], cwd=work)
        check(again.returncode == 0 and " -c " not in again.stdout,
              "none: a second make compiles nothing",
              again.stdout + again.stderr)
        steps = header_only(work, args)
        check(all(step.returncode == 0 for step in steps),
              "none: the same source builds header-only",
              "".join(step.stderr for step in steps))
        agree(work, "none: commands, detail and both renderers agree")

        undefined, defined = symbols(work / "game.o")
        bodies = ("position_text_ex", "BatchedRenderer6render",
                  "add_gradient_rectangle", "gradient_background_hint",
                  "draw_text_in_rect", "collect_focus_paint")
        check(has(undefined, "position_text_ex") and
              has(undefined, "add_gradient_rectangle") and
              not any(has(defined, b) for b in bodies),
              "none: the game object references the bodies, defines none",
              "\n".join(sorted(n for n in defined if "render" in n.lower())))
        _, plain_defined = symbols(work / "plain.o")
        check(has(plain_defined, "position_text_ex"),
              "none: header-only still carries them")

        probe = work / "config_probe.cpp"
        probe.write_text(CONFIG_PROBE)
        deps = run([args.cxx, "-std=c++20", "-M", "-DAH_COMPILED=1",
                    "-I", str(ROOT), "-isystem", str(work / "include"),
                    "-isystem", str(ROOT / "vendor"),
                    "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                    "-I", str(work),
                    '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
                    str(probe)])
        gone = {"render_primitives.h", "render_primitives_impl.h",
                "rendering.h", "text_effects.h", "text_stroke.h",
                "render_counters.h", "arena.h"}
        names = {Path(word).name
                 for word in deps.stdout.replace("\\", " ").split()}
        check(deps.returncode == 0 and "render_types.h" in names and
              not names & gone,
              "component configuration reaches the types and no renderer",
              deps.stdout + deps.stderr)

        raylib = Path(args.raylib_prefix)
        if (raylib / "lib/libraylib.a").exists():
            work = top / "raylib"
            work.mkdir()
            if darwin:
                link = (f"{raylib}/lib/libraylib.a -framework OpenGL "
                        "-framework CoreFoundation -framework Cocoa "
                        "-framework IOKit -framework CoreGraphics "
                        "-framework CoreVideo -framework QuartzCore "
                        "-framework CoreAudio -lobjc")
            else:
                link = f"-L{raylib}/lib -lraylib -lGL -lX11 -lEGL -lm -lpthread -ldl"
            built = build(work, args, RAYLIB_MAIN, """
#define AFTER_HOURS_USE_RAYLIB
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 38
""", extra_include=f"-I{raylib}/include", link=link)
            check(built.returncode == 0,
                  "raylib: the glue builds core and ui, and the game links",
                  built.stdout + built.stderr)
            if built.returncode == 0:
                steps = header_only(work, args, str(raylib / "include"),
                                    link.split())
                check(all(step.returncode == 0 for step in steps),
                      "raylib: the same source builds header-only",
                      "".join(step.stderr for step in steps))
                agree(work, "raylib: both renderers and the buffer paint "
                            "the same pixels")
        else:
            print("  note no raylib under", raylib, "so no raylib game")

        if darwin:
            work = top / "sokol"
            work.mkdir()
            frameworks = ("-framework Metal -framework MetalKit "
                          "-framework Cocoa -framework QuartzCore "
                          "-framework AudioToolbox -framework Foundation")
            built = build(work, args, SOKOL_MAIN, """
#define AFTER_HOURS_USE_SOKOL
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 38
""", link=frameworks, sokol=True)
            check(built.returncode == 0,
                  "sokol: the ui units build and link beside SOKOL_IMPL",
                  built.stdout + built.stderr)
            if built.returncode == 0:
                steps = header_only(work, args, link=frameworks.split(),
                                    sokol=True)
                check(all(step.returncode == 0 for step in steps),
                      "sokol: the same source builds header-only",
                      "".join(step.stderr for step in steps))
                agree(work, "sokol: collected commands agree")
        else:
            print("  note sokol here is Metal, so no sokol game off Apple")

    if failures:
        print(f"compiled rendering: {len(failures)} failure(s)")
        return 1
    print("compiled rendering: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
