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
    const auto &l = ln.ent().get<HasLine>();
    CHECK(l.color.g == 255 && l.thickness == 2.f);
    CHECK_APPROX(l.to.x, 1.f); CHECK_APPROX(l.to.y, 1.f);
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
  CHECK(merged.line_stroke.has_value() && merged.line_stroke->thickness == 3.f);
  // An override that names neither keeps the base gradient.
  ComponentConfig kept = base.apply_overrides(ComponentConfig{});
  CHECK(kept.gradient.has_value() && kept.gradient->from.r == 1);
  CHECK(!kept.line_stroke.has_value());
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
    CHECK(grads[0].text == "to=0,0,255,255");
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

int main() { return ui_test::run_registered_tests("gradient_line"); }
