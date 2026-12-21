#include "ui_test_harness.h"
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
TEST(gradient_lerp_endpoints_and_midpoint) {
  const Color a{0, 10, 20, 0}, b{100, 210, 255, 200};
  Color t0 = gradient_lerp(a, b, 0.f), t1 = gradient_lerp(a, b, 1.f);
  CHECK(t0.r == 0 && t0.g == 10 && t0.b == 20 && t0.a == 0);
  CHECK(t1.r == 100 && t1.g == 210 && t1.b == 255 && t1.a == 200);
  Color mid = gradient_lerp(a, b, 0.5f);
  CHECK(mid.r == 50 && mid.g == 110 && mid.a == 100);
  Color clamped = gradient_lerp(a, b, 2.f);
  CHECK(clamped.r == 100 && clamped.a == 200);
}
TEST(gradient_buffer_command_carries_stops) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buf(arena);
  buf.add_gradient_rectangle(RectangleType{1, 2, 30, 40}, Color{255, 0, 0, 255},
                             Color{0, 0, 255, 255}, false, 3, 7);
  CHECK(buf.size() == 1);
  const auto &c = buf.commands()[0];
  CHECK(c.type == RenderPrimitiveType::GradientRectangle);
  CHECK(c.data.gradient.from.r == 255 && c.data.gradient.to.b == 255);
  CHECK(!c.data.gradient.horizontal);
  CHECK(c.data.gradient.rect.width == 30.f);
}
TEST(line_point_geometry) {
  const RectangleType r{10, 20, 100, 50};
  auto p0 = line_point(r, Vector2Type{0.f, 0.f});
  auto p1 = line_point(r, Vector2Type{1.f, 1.f});
  auto mid = line_point(r, Vector2Type{0.5f, 0.5f});
  CHECK_APPROX(p0.x, 10.f); CHECK_APPROX(p0.y, 20.f);
  CHECK_APPROX(p1.x, 110.f); CHECK_APPROX(p1.y, 70.f);
  CHECK_APPROX(mid.x, 60.f); CHECK_APPROX(mid.y, 45.f);
}
TEST(config_and_imm_line_attach_components) {
  ComponentConfig cfg =
      ComponentConfig{}.with_gradient(Color{1, 2, 3, 255}, Color{4, 5, 6, 255});
  CHECK(cfg.gradient.has_value() && cfg.gradient->horizontal);
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(100), pixels(50)})
                     .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255},
                                    false)
                     .with_debug_name("grad_box"));
  CHECK(box.ent().has<HasGradient>());
  if (box.ent().has<HasGradient>()) {
    const auto &g = box.ent().get<HasGradient>();
    CHECK(g.from.r == 255 && g.to.b == 255 && !g.horizontal);
  }
  auto ln = line(h.context(), mk(h.root(), 1), Vector2Type{0.f, 0.f},
                 Vector2Type{1.f, 1.f}, Color{0, 255, 0, 255}, 2.f,
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(80), pixels(40)})
                     .with_debug_name("diag"));
  CHECK(ln.ent().has<HasLine>());
  if (ln.ent().has<HasLine>()) {
    const auto &lines = ln.ent().get<HasLine>().lines;
    CHECK(lines.size() == 1);
    if (!lines.empty()) {
      CHECK(lines[0].color.g == 255 && lines[0].thickness == 2.f);
      CHECK_APPROX(lines[0].to.x, 1.f); CHECK_APPROX(lines[0].to.y, 1.f);
    }
  }
}

static bool same_color(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

TEST(gradient_background_hint_is_worst_case_stop) {
  // Both stops dark: light text wins, hint is the darker stop.
  CHECK(same_color(gradient_background_hint(Color{20, 20, 20, 255},
                                            Color{60, 60, 60, 255}),
                   Color{20, 20, 20, 255}));
  // Both stops light: dark text wins, hint is the lighter stop.
  CHECK(same_color(gradient_background_hint(Color{200, 200, 200, 255},
                                            Color{240, 240, 240, 255}),
                   Color{240, 240, 240, 255}));
  // 30 -> 210 grey: the midpoint (120) crosses the auto-contrast luminance
  // threshold and would pick dark text, whose worst case against the 30
  // stop (~1.26:1) is worse than light text's worst case against 210
  // (~1.39:1). Worst-case seeding keeps light text: hint is the 30 stop.
  CHECK(same_color(gradient_background_hint(Color{30, 30, 30, 255},
                                            Color{210, 210, 210, 255}),
                   Color{30, 30, 30, 255}));
  // Stop order does not matter.
  CHECK(same_color(gradient_background_hint(Color{210, 210, 210, 255},
                                            Color{30, 30, 30, 255}),
                   Color{30, 30, 30, 255}));
  // 110 -> 125 grey: the midpoint would pick light text, but dark text's
  // worst case (~4.1:1 against 110) beats light text's (~3.8:1 against
  // 125), so the hint is the lighter stop.
  CHECK(same_color(gradient_background_hint(Color{110, 110, 110, 255},
                                            Color{125, 125, 125, 255}),
                   Color{125, 125, 125, 255}));
}

TEST(background_hint_seeds_from_gradient_not_custom_background) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(100), pixels(50)})
                     .with_label("hello")
                     .with_custom_background(Color{240, 240, 240, 255})
                     .with_gradient(Color{20, 20, 20, 255},
                                    Color{60, 60, 60, 255}));
  CHECK(box.ent().has<HasLabel>());
  if (box.ent().has<HasLabel>()) {
    auto &hint = box.ent().get<HasLabel>().background_hint;
    CHECK(hint.has_value());
    if (hint.has_value())
      CHECK(same_color(hint.value(), Color{20, 20, 20, 255}));
  }
}

TEST(restyle_gradient_attaches_and_refreshes_hint) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_label("hello")
                     .with_custom_background(Color{20, 20, 20, 255}));
  box.restyle(h.context(),
              ComponentConfig{}.with_gradient(Color{200, 200, 200, 255},
                                              Color{240, 240, 240, 255}));
  CHECK(box.ent().has<HasGradient>());
  if (box.ent().has<HasLabel>()) {
    auto &hint = box.ent().get<HasLabel>().background_hint;
    CHECK(hint.has_value());
    if (hint.has_value())
      CHECK(same_color(hint.value(), Color{240, 240, 240, 255}));
  }
}

TEST(apply_overrides_forwards_gradient_and_line) {
  ComponentConfig base = ComponentConfig{}.with_gradient(
      Color{1, 2, 3, 255}, Color{4, 5, 6, 255});
  ComponentConfig overrides =
      ComponentConfig{}
          .with_gradient(Color{10, 20, 30, 255}, Color{40, 50, 60, 255}, false)
          .with_line(Vector2Type{0.f, 0.f}, Vector2Type{1.f, 1.f},
                     Color{7, 8, 9, 255}, 3.f);
  ComponentConfig merged = base.apply_overrides(overrides);
  CHECK(merged.gradient.has_value() && merged.gradient->from.r == 10 &&
        !merged.gradient->horizontal);
  CHECK(merged.lines.size() == 1 && merged.lines[0].thickness == 3.f);
  // An override that names neither keeps the base gradient.
  ComponentConfig kept = base.apply_overrides(ComponentConfig{});
  CHECK(kept.gradient.has_value() && kept.gradient->from.r == 1);
  CHECK(kept.lines.empty());
}

static void check_gradient_render(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(100), pixels(60)})
                     .with_absolute_position(20, 20)
                     // Precedence: the gradient must win over this flat fill
                     // in both renderers, whichever order they were set in.
                     .with_custom_background(Color{0, 255, 0, 255})
                     .with_gradient(Color{255, 0, 0, 255},
                                    Color{0, 0, 255, 255}));
  if (batched)
    h.render_batched();
  else
    h.render();
  auto grads = h.drawn("gradient_h");
  CHECK(grads.size() == 1);
  if (!grads.empty()) {
    CHECK(same_color(grads[0].color, Color{255, 0, 0, 255}));
    CHECK(grads[0].text.rfind("to=0,0,255,255;", 0) == 0);
    // The default theme rounds every widget, so an ordinary gradient
    // carries corners without anyone asking it to.
    CHECK(grads[0].text.find("corners=15") != std::string::npos);
    CHECK(grads[0].text.find("roundness=0.266667") != std::string::npos);
    CHECK_APPROX(grads[0].rect.width, 100.f);
    CHECK_APPROX(grads[0].rect.height, 60.f);
  }
  for (const auto &c : draw_calls())
    CHECK(!same_color(c.color, Color{0, 255, 0, 255}));
  (void)box;
}
TEST(render_imm_draws_gradient_over_custom_background) {
  check_gradient_render(false);
}
TEST(render_batched_draws_gradient_over_custom_background) {
  check_gradient_render(true);
}

static void check_line_render(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto ln = line(h.context(), mk(h.root(), 0), Vector2Type{0.f, 0.f},
                 Vector2Type{1.f, 1.f}, Color{255, 220, 60, 255}, 3.f,
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(100), pixels(60)})
                     .with_absolute_position(20, 20));
  if (batched)
    h.render_batched();
  else
    h.render();
  auto lines = h.drawn("line");
  CHECK(lines.size() == 1);
  if (!lines.empty()) {
    // DrawCall rect for a line is start + delta, so a diagonal has both.
    CHECK_APPROX(lines[0].rect.x, 20.f);
    CHECK_APPROX(lines[0].rect.y, 20.f);
    CHECK_APPROX(lines[0].rect.width, 100.f);
    CHECK_APPROX(lines[0].rect.height, 60.f);
    CHECK(same_color(lines[0].color, Color{255, 220, 60, 255}));
  }
  (void)ln;
}
TEST(render_imm_draws_diagonal_line) { check_line_render(false); }
TEST(render_batched_draws_diagonal_line) { check_line_render(true); }

TEST(imm_line_default_size_does_not_collapse_diagonal) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(120), pixels(80)})
                       .with_absolute_position(20, 20));
  auto diag = line(h.context(), mk(panel.ent(), 0), Vector2Type{0.f, 0.f},
                   Vector2Type{1.f, 1.f}, Color{255, 220, 60, 255}, 3.f);
  h.layout_only();
  const auto rect = diag.ent().get<UIComponent>().rect();
  // The old percent(1) x thickness default measured 3px tall here.
  CHECK(rect.width > 50.f);
  CHECK(rect.height > 30.f);
}

TEST(imm_line_default_size_keeps_axis_lines_thin) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(120), pixels(80)})
                       .with_absolute_position(20, 20));
  auto horiz = line(h.context(), mk(panel.ent(), 0), Vector2Type{0.f, 0.5f},
                    Vector2Type{1.f, 0.5f}, Color{255, 255, 255, 255}, 3.f);
  auto vert = line(h.context(), mk(panel.ent(), 1), Vector2Type{0.5f, 0.f},
                   Vector2Type{0.5f, 1.f}, Color{255, 255, 255, 255}, 3.f);
  h.layout_only();
  const auto hr = horiz.ent().get<UIComponent>().rect();
  const auto vr = vert.ent().get<UIComponent>().rect();
  CHECK_APPROX(hr.height, 3.f);
  CHECK(hr.width > 50.f);
  CHECK_APPROX(vr.width, 3.f);
  CHECK(vr.height > 30.f);
}

TEST(gradient_stops_normalize_like_css) {
  const Color red{255, 0, 0, 255}, green{0, 255, 0, 255},
      blue{0, 0, 255, 255};
  // Out of order and out of range: sorted, clamped, ends inline.
  ComponentConfig cfg = ComponentConfig{}.with_gradient_stops(
      {{1.5f, blue}, {0.5f, green}, {-1.f, red}});
  CHECK(cfg.gradient.has_value());
  if (cfg.gradient) {
    CHECK(same_color(cfg.gradient->from, red));
    CHECK(same_color(cfg.gradient->to, blue));
    CHECK(cfg.gradient->inner_stops.size() == 1);
    if (!cfg.gradient->inner_stops.empty()) {
      CHECK(std::fabs(cfg.gradient->inner_stops[0].position - 0.5f) < 0.001f);
      CHECK(same_color(cfg.gradient->inner_stops[0].color, green));
    }
  }
  // Stops that don't reach the edges keep their colour out to them.
  ComponentConfig inset =
      ComponentConfig{}.with_gradient_stops({{0.25f, red}, {0.75f, blue}});
  CHECK(inset.gradient && inset.gradient->inner_stops.size() == 2);
  if (inset.gradient && inset.gradient->inner_stops.size() == 2) {
    CHECK(same_color(inset.gradient->from, red));
    CHECK(std::fabs(inset.gradient->inner_stops[0].position - 0.25f) < 0.001f);
    CHECK(std::fabs(inset.gradient->inner_stops[1].position - 0.75f) < 0.001f);
    CHECK(same_color(inset.gradient->to, blue));
  }
  // A shared position is a hard edge, and the order at it survives.
  ComponentConfig hard = ComponentConfig{}.with_gradient_stops(
      {{0.f, red}, {0.5f, red}, {0.5f, blue}, {1.f, blue}}, false);
  CHECK(hard.gradient && !hard.gradient->horizontal &&
        hard.gradient->inner_stops.size() == 2);
  if (hard.gradient && hard.gradient->inner_stops.size() == 2) {
    CHECK(same_color(hard.gradient->inner_stops[0].color, red));
    CHECK(same_color(hard.gradient->inner_stops[1].color, blue));
  }
  // One stop is flat; none clears whatever came before.
  ComponentConfig one = ComponentConfig{}.with_gradient_stops({{0.5f, red}});
  CHECK(one.gradient && same_color(one.gradient->from, red) &&
        same_color(one.gradient->to, red));
  ComponentConfig cleared = ComponentConfig{}
                                .with_gradient(red, blue)
                                .with_gradient_stops(
                                    std::initializer_list<GradientStop>{});
  CHECK(!cleared.gradient.has_value());
  // A list the caller built at runtime works the same as a braced one.
  const std::vector<GradientStop> dynamic{{0.f, red}, {0.25f, green},
                                          {1.f, blue}};
  ComponentConfig runtime = ComponentConfig{}.with_gradient_stops(dynamic);
  CHECK(runtime.gradient && runtime.gradient->inner_stops.size() == 1);
}

TEST(gradient_background_hint_considers_interior_stops) {
  // Judged by its dark ends alone this wants light text; the pale middle
  // is where the text may actually sit, and it flips the hint.
  ComponentConfig cfg = ComponentConfig{}.with_gradient_stops(
      {{0.f, Color{60, 60, 60, 255}},
       {0.5f, Color{240, 240, 240, 255}},
       {1.f, Color{60, 60, 60, 255}}});
  CHECK(cfg.gradient.has_value());
  if (cfg.gradient)
    CHECK(same_color(gradient_background_hint(*cfg.gradient),
                     Color{240, 240, 240, 255}));
}

TEST(gradient_buffer_copies_corners_and_interior_stops) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buf(arena);
  std::vector<GradientStop> inner{{0.5f, Color{0, 255, 0, 255}}};
  buf.add_gradient_rectangle(RectangleType{1, 2, 30, 40}, Color{255, 0, 0, 255},
                             Color{0, 0, 255, 255}, true, 3, 7, 0.f, 0.f, 0.f,
                             0.5f, 5, std::bitset<4>(12), inner);
  // The command owns its stops: the caller's vector may go away or change.
  inner[0].color = Color{9, 9, 9, 255};
  inner.clear();
  CHECK(buf.size() == 1);
  const auto &g = buf.commands()[0].data.gradient;
  CHECK(std::fabs(g.roundness - 0.5f) < 0.001f);
  CHECK(g.segments == 5 && g.corners == std::bitset<4>(12));
  CHECK(g.inner_stop_count == 1 && g.inner_stops != nullptr);
  if (g.inner_stops) {
    CHECK(std::fabs(g.inner_stops[0].position - 0.5f) < 0.001f);
    CHECK(g.inner_stops[0].color.g == 255);
  }
}

TEST(with_line_adds_a_line_every_call) {
  ComponentConfig cfg =
      ComponentConfig{}
          .with_line(Vector2Type{0.f, 0.f}, Vector2Type{1.f, 1.f},
                     Color{255, 0, 0, 255}, 3.f)
          .with_line(Vector2Type{0.f, 1.f}, Vector2Type{1.f, 0.f},
                     Color{0, 255, 255, 255}, 2.f)
          .with_lines({LineStroke{Vector2Type{0.f, 0.5f},
                                  Vector2Type{1.f, 0.5f},
                                  Color{255, 255, 255, 255}, 1.f}});
  CHECK(cfg.lines.size() == 3);
  if (cfg.lines.size() == 3) {
    CHECK(cfg.lines[0].color.r == 255 && cfg.lines[0].thickness == 3.f);
    CHECK(cfg.lines[1].color.g == 255 && cfg.lines[2].thickness == 1.f);
  }
  // Across layers lines replace, so styling defaults can't add strokes to
  // a widget whose caller already said what they are.
  ComponentConfig merged = cfg.apply_overrides(ComponentConfig{}.with_line(
      Vector2Type{0.f, 0.f}, Vector2Type{1.f, 0.f}, Color{1, 2, 3, 255}));
  CHECK(merged.lines.size() == 1);
  CHECK(cfg.apply_overrides(ComponentConfig{}).lines.size() == 3);
  // Stops ride through overrides too.
  ComponentConfig stops = ComponentConfig{}.apply_overrides(
      ComponentConfig{}.with_gradient_stops(
          {{0.f, Color{255, 0, 0, 255}},
           {0.5f, Color{0, 255, 0, 255}},
           {1.f, Color{0, 0, 255, 255}}}));
  CHECK(stops.gradient && stops.gradient->inner_stops.size() == 1);
  const std::vector<LineStroke> dynamic{LineStroke{}, LineStroke{}};
  CHECK(ComponentConfig{}.with_lines(dynamic).lines.size() == 2);
}

TEST(restyle_replaces_lines_and_stops) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}.with_line(Vector2Type{0.f, 0.f},
                                             Vector2Type{1.f, 1.f},
                                             Color{255, 255, 255, 255}));
  box.restyle(h.context(),
              ComponentConfig{}
                  .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                        {0.5f, Color{0, 255, 0, 255}},
                                        {1.f, Color{0, 0, 255, 255}}})
                  .with_line(Vector2Type{0.f, 0.5f}, Vector2Type{1.f, 0.5f},
                             Color{255, 0, 0, 255})
                  .with_line(Vector2Type{0.5f, 0.f}, Vector2Type{0.5f, 1.f},
                             Color{0, 0, 255, 255}));
  CHECK(box.ent().get<HasLine>().lines.size() == 2);
  CHECK(box.ent().get<HasGradient>().inner_stops.size() == 1);
  // A restyle runs every frame; appending here would grow without bound.
  box.restyle(h.context(), ComponentConfig{}.with_line(
                               Vector2Type{0.f, 0.f}, Vector2Type{1.f, 0.f},
                               Color{255, 255, 255, 255}));
  CHECK(box.ent().get<HasLine>().lines.size() == 1);
}

static bool text_has(const DrawCall &call, const char *needle) {
  return call.text.find(needle) != std::string::npos;
}

// Corners, segments, the background inset, and every stop reach the draw,
// in both renderers. The pixel suite proves the shape; this proves neither
// renderer dropped a field on the way there.
static void check_rounded_gradient_render(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 20)
          .with_background_inset(10.f, 5.f)
          .with_rounded_corners(RoundedCorners().top_round())
          .with_corner_radius(20.f)
          .with_segments(5)
          .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                {0.5f, Color{0, 255, 0, 255}},
                                {1.f, Color{0, 0, 255, 255}}}));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 120)
          .disable_rounded_corners()
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255},
                         false));
  if (batched)
    h.render_batched();
  else
    h.render();
  auto horiz = h.drawn("gradient_h");
  CHECK(horiz.size() == 1);
  if (!horiz.empty()) {
    CHECK_APPROX(horiz[0].rect.x, 30.f);
    CHECK_APPROX(horiz[0].rect.y, 25.f);
    CHECK_APPROX(horiz[0].rect.width, 80.f);
    CHECK_APPROX(horiz[0].rect.height, 50.f);
    CHECK(text_has(horiz[0], "corners=12")); // top-left and top-right
    // 20px on the 50px-tall inset fill, not on the 60px box around it.
    CHECK(text_has(horiz[0], "roundness=0.800000"));
    CHECK(text_has(horiz[0], "segments=5"));
    CHECK(text_has(horiz[0], "0.500000:0,255,0,255"));
  }
  auto vert = h.drawn("gradient_v");
  CHECK(vert.size() == 1);
  if (!vert.empty())
    CHECK(text_has(vert[0], "corners=0"));
}
TEST(render_imm_rounded_gradient_fields) { check_rounded_gradient_render(false); }
TEST(render_batched_rounded_gradient_fields) {
  check_rounded_gradient_render(true);
}

// Hover, in its four forms, through one scene per form because only one
// widget can be hot. Expected colours are written out rather than computed
// with hover_variant, so the test can't agree with its own implementation.
static std::vector<DrawCall> render_hover_gradient(bool batched,
                                                   ComponentConfig extra,
                                                   bool follows_input = false) {
  ImmTestHarness h;
  if (follows_input)
    h.context().theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  h.begin_frame();
  ComponentConfig cfg = ComponentConfig{}
                            .with_size(ComponentSize{pixels(100), pixels(60)})
                            .with_absolute_position(20, 20)
                            .with_gradient_stops(
                                {{0.f, Color{40, 40, 40, 255}},
                                 {0.5f, Color{80, 20, 20, 255}},
                                 {1.f, Color{240, 240, 240, 255}}});
  cfg = cfg.apply_overrides(extra);
  auto box = div(h.context(), mk(h.root(), 0), cfg);
  h.context().set_hot(box.ent().id);
  if (batched)
    h.render_batched();
  else
    h.render();
  return h.drawn("gradient_h");
}
static void check_gradient_hover(bool batched) {
  // Automatic: the dark end lightens, the pale end darkens, the middle
  // stop moves with them, and it stays a gradient.
  auto automatic = render_hover_gradient(batched, ComponentConfig{});
  CHECK(automatic.size() == 1);
  if (!automatic.empty()) {
    CHECK(same_color(automatic[0].color, Color{72, 72, 72, 255}));
    CHECK(text_has(automatic[0], "to=204,204,204,255"));
    CHECK(text_has(automatic[0], "0.500000:106,55,55,255"));
  }
  // An explicit hover colour is a background override: it replaces the
  // stops outright, the way it replaces a flat fill.
  auto explicit_hover = render_hover_gradient(
      batched, ComponentConfig{}.with_custom_hover_bg(Color{0, 200, 0, 255}));
  CHECK(explicit_hover.size() == 1);
  if (!explicit_hover.empty()) {
    CHECK(same_color(explicit_hover[0].color, Color{0, 200, 0, 255}));
    CHECK(text_has(explicit_hover[0], "to=0,200,0,255"));
    CHECK(!text_has(explicit_hover[0], "stops="));
  }
  // Opting out, and the highlighting mode where the ring is the only
  // highlight, both leave the stops alone.
  for (auto untouched :
       {render_hover_gradient(batched,
                              ComponentConfig{}.with_skip_hover_override()),
        render_hover_gradient(batched, ComponentConfig{}, true)}) {
    CHECK(untouched.size() == 1);
    if (!untouched.empty()) {
      CHECK(same_color(untouched[0].color, Color{40, 40, 40, 255}));
      CHECK(text_has(untouched[0], "to=240,240,240,255"));
      CHECK(text_has(untouched[0], "0.500000:80,20,20,255"));
    }
  }
}
TEST(render_imm_gradient_hover) { check_gradient_hover(false); }
TEST(render_batched_gradient_hover) { check_gradient_hover(true); }

TEST(transparent_gradient_replaces_fill_without_painting) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(100), pixels(60)})
            .with_absolute_position(20, 20)
            .with_custom_background(Color{0, 255, 0, 255})
            .with_gradient(Color{255, 0, 0, 0}, Color{0, 0, 255, 0}));
    if (batched)
      h.render_batched();
    else
      h.render();
    CHECK(h.drawn("gradient_h").empty());
    for (const auto &c : draw_calls())
      CHECK(!same_color(c.color, Color{0, 255, 0, 255}));
  }
}

// One widget, both diagonals of a cross, painted in the order they were
// given and dimmed together by the widget's opacity.
static void check_cross_render(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 20)
          .with_opacity(0.5f)
          .with_line(Vector2Type{0.f, 0.f}, Vector2Type{1.f, 1.f},
                     Color{255, 220, 60, 255}, 3.f)
          .with_line(Vector2Type{0.f, 1.f}, Vector2Type{1.f, 0.f},
                     Color{60, 220, 255, 255}, 2.f)
          // Neither of these paints: one is transparent, one has no width.
          .with_line(Vector2Type{0.f, 0.5f}, Vector2Type{1.f, 0.5f},
                     Color{255, 0, 0, 0}, 3.f)
          .with_line(Vector2Type{0.5f, 0.f}, Vector2Type{0.5f, 1.f},
                     Color{255, 0, 0, 255}, 0.f));
  if (batched)
    h.render_batched();
  else
    h.render();
  auto lines = h.drawn("line");
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    CHECK_APPROX(lines[0].rect.x, 20.f);
    CHECK_APPROX(lines[0].rect.y, 20.f);
    CHECK_APPROX(lines[0].rect.width, 100.f);
    CHECK_APPROX(lines[0].rect.height, 60.f);
    CHECK(lines[0].color.r == 255 && lines[0].color.a == 127);
    CHECK_APPROX(lines[1].rect.x, 20.f);
    CHECK_APPROX(lines[1].rect.y, 80.f);
    CHECK_APPROX(lines[1].rect.width, 100.f);
    CHECK_APPROX(lines[1].rect.height, -60.f);
    CHECK(lines[1].color.b == 255 && lines[1].color.a == 127);
  }
}
TEST(render_imm_draws_a_cross_on_one_widget) { check_cross_render(false); }
TEST(render_batched_draws_a_cross_on_one_widget) { check_cross_render(true); }

TEST(batched_rotation_moves_every_line) {
  ImmTestHarness h;
  h.begin_frame();
  // A quarter turn about the centre (150, 110) sends the horizontal stroke
  // vertical and the left-edge stroke along the top. If only the first line
  // rotated, the second would still be standing at x=100.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(20)})
          .with_absolute_position(100, 100)
          .with_rotation(90.f)
          .with_line(Vector2Type{0.f, 0.5f}, Vector2Type{1.f, 0.5f},
                     Color{255, 220, 60, 255}, 3.f)
          .with_line(Vector2Type{0.f, 0.f}, Vector2Type{0.f, 1.f},
                     Color{60, 220, 255, 255}, 2.f));
  h.render_batched();
  auto lines = h.drawn("line");
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    CHECK_APPROX(lines[0].rect.x, 150.f);
    CHECK_APPROX(lines[0].rect.y, 60.f);
    CHECK_APPROX(lines[0].rect.width, 0.f);
    CHECK_APPROX(lines[0].rect.height, 100.f);
    CHECK_APPROX(lines[1].rect.x, 160.f);
    CHECK_APPROX(lines[1].rect.y, 60.f);
    CHECK_APPROX(lines[1].rect.width, -20.f);
    CHECK_APPROX(lines[1].rect.height, 0.f);
  }
}

TEST(imm_line_default_size_covers_a_cross) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(120), pixels(80)})
                       .with_absolute_position(20, 20));
  // The named line is horizontal, so on its own this would be 3px tall and
  // the vertical stroke on the config would collapse into it.
  auto cross = line(h.context(), mk(panel.ent(), 0), Vector2Type{0.f, 0.5f},
                    Vector2Type{1.f, 0.5f}, Color{255, 255, 255, 255}, 3.f,
                    ComponentConfig{}.with_line(
                        Vector2Type{0.5f, 0.f}, Vector2Type{0.5f, 1.f},
                        Color{255, 255, 255, 255}, 3.f));
  h.layout_only();
  const auto rect = cross.ent().get<UIComponent>().rect();
  CHECK(rect.width > 50.f);
  CHECK(rect.height > 30.f);
  CHECK(cross.ent().get<HasLine>().lines.size() == 2);
}

TEST(reused_widget_drops_last_frames_corners_and_hover) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    const auto build = [&](ComponentConfig cfg) {
      h.begin_frame();
      h.context().render_cmds.clear();
      return div(h.context(), mk(h.root(), 0), cfg);
    };
    const auto base = [] {
      return ComponentConfig{}
          .with_size(ComponentSize{pixels(100), pixels(60)})
          .with_absolute_position(20, 20)
          .with_gradient(Color{40, 40, 40, 255}, Color{240, 240, 240, 255});
    };
    auto first = build(base()
                           .with_corner_radius(24.f)
                           .with_background_inset(10.f, 5.f)
                           .with_custom_hover_bg(Color{0, 200, 0, 255}));
    CHECK(first.ent().has<HasRoundedCorners>());
    // The next frame's config says square and names no hover or inset.
    // Keeping any of the three would paint a widget nobody asked for.
    auto second = build(base().disable_rounded_corners());
    CHECK(second.ent().id == first.ent().id);
    CHECK(!second.ent().has<HasRoundedCorners>());
    CHECK(!second.ent().get<HasColor>().hover_color.has_value());
    CHECK(!second.ent().get<HasColor>().bg_inset.has_value());
    h.context().set_hot(second.ent().id);
    if (batched)
      h.render_batched();
    else
      h.render();
    auto grads = h.drawn("gradient_h");
    CHECK(grads.size() == 1);
    if (!grads.empty()) {
      CHECK(text_has(grads[0], "corners=0"));
      CHECK_APPROX(grads[0].rect.x, 20.f);
      CHECK_APPROX(grads[0].rect.width, 100.f);
      // The automatic tint, not last frame's green override.
      CHECK(same_color(grads[0].color, Color{72, 72, 72, 255}));
    }
  }
}

int main() { return ui_test::run_registered_tests("gradient_line"); }
