
#include "ui_test_harness.h"

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
template <typename F> void measure_fill(ComponentConfig cfg, F &&fn) {
  ImmTestHarness h;
  h.begin_frame();
  auto d = div(h.context(), mk(h.root(), 0), cfg);
  h.render();
  const RectangleType r = d.ent().get<UIComponent>().rect();
  const auto fills = h.drawn("rectangle_rounded");
  fn(r, fills);
}

TEST(fill_is_widget_rect_by_default) {
  measure_fill(ComponentConfig{}
                   .with_size({pixels(200), pixels(28)})
                   .with_padding(Padding::all(pixels(10)))
                   .with_custom_background(Color{40, 40, 40, 255}),
               [](const RectangleType &r, const auto &fills) {
                 CHECK(fills.size() == 1);
                 if (fills.empty())
                   return;
                 CHECK_APPROX(fills[0].rect.x, r.x);
                 CHECK_APPROX(fills[0].rect.y, r.y);
                 CHECK_APPROX(fills[0].rect.width, r.width);
                 CHECK_APPROX(fills[0].rect.height, r.height);
               });
}

TEST(inset_shrinks_fill_only) {
  measure_fill(ComponentConfig{}
                   .with_size({pixels(200), pixels(28)})
                   .with_background_inset(3.f, 4.f)
                   .with_custom_background(Color{40, 40, 40, 255}),
               [](const RectangleType &r, const auto &fills) {
                 CHECK(fills.size() == 1);
                 if (fills.empty())
                   return;
                 CHECK_APPROX(fills[0].rect.x, r.x + 3.f);
                 CHECK_APPROX(fills[0].rect.y, r.y + 4.f);
                 CHECK_APPROX(fills[0].rect.width, r.width - 6.f);
                 CHECK_APPROX(fills[0].rect.height, r.height - 8.f);
               });
}

TEST(hover_fill_uses_same_inset_rect) {
  measure_fill(ComponentConfig{}
                   .with_size({pixels(200), pixels(28)})
                   .with_background_inset(2.f, 2.f)
                   .with_custom_background(Color{40, 40, 40, 255})
                   .with_custom_hover_bg(Color{90, 90, 90, 255}),
               [](const RectangleType &r, const auto &fills) {
                 CHECK(fills.size() == 1);
                 if (fills.empty())
                   return;
                 CHECK_APPROX(fills[0].rect.x, r.x + 2.f);
                 CHECK_APPROX(fills[0].rect.y, r.y + 2.f);
                 CHECK_APPROX(fills[0].rect.width, r.width - 4.f);
                 CHECK_APPROX(fills[0].rect.height, r.height - 4.f);
               });
}

TEST(inset_composes_with_padding) {
  measure_fill(ComponentConfig{}
                   .with_size({pixels(200), pixels(28)})
                   .with_padding(Padding{.top = pixels(6),
                                        .left = pixels(14),
                                        .bottom = pixels(2),
                                        .right = pixels(4)})
                   .with_background_inset(5.f, 1.f)
                   .with_custom_background(Color{40, 40, 40, 255}),
               [](const RectangleType &r, const auto &fills) {
                 CHECK(fills.size() == 1);
                 if (fills.empty())
                   return;
                 CHECK_APPROX(fills[0].rect.x, r.x + 5.f);
                 CHECK_APPROX(fills[0].rect.y, r.y + 1.f);
                 CHECK_APPROX(fills[0].rect.width, r.width - 10.f);
                 CHECK_APPROX(fills[0].rect.height, r.height - 2.f);
               });
}

TEST(oversized_inset_collapses) {
  measure_fill(ComponentConfig{}
                   .with_size({pixels(200), pixels(28)})
                   .with_background_inset(150.f, 20.f)
                   .with_custom_background(Color{40, 40, 40, 255}),
               [](const RectangleType &, const auto &fills) {
                 CHECK(fills.size() == 1);
                 if (fills.empty())
                   return;
                 CHECK_APPROX(fills[0].rect.width, 0.f);
                 CHECK_APPROX(fills[0].rect.height, 0.f);
               });
}

struct Painted {
  RectangleType box;
  std::vector<DrawCall> calls;
};

static Painted paint(ComponentConfig cfg, bool batched = false,
                     bool hot = false, float ui_scale = 1.f) {
  ImmTestHarness h;
  h.context().theme.ui_scale = ui_scale;
  h.layout_scale = ui_scale;
  h.begin_frame();
  auto d = div(h.context(), mk(h.root(), 0), cfg);
  if (hot)
    h.context().set_hot(d.ent().id);
  if (batched)
    h.render_batched();
  else
    h.render();
  return {d.ent().get<UIComponent>().rect(), draw_calls()};
}

static std::vector<DrawCall> calls_for(const Painted &p,
                                       const std::string &op) {
  std::vector<DrawCall> out;
  for (const auto &call : p.calls)
    if (call.op == op)
      out.push_back(call);
  return out;
}

static std::vector<DrawCall> calls_in(const Painted &p, Color color) {
  std::vector<DrawCall> out;
  for (const auto &call : p.calls)
    if (call.color.r == color.r && call.color.g == color.g &&
        call.color.b == color.b)
      out.push_back(call);
  return out;
}

static void check_rect(const RectangleType &got, const RectangleType &want) {
  CHECK_APPROX(got.x, want.x);
  CHECK_APPROX(got.y, want.y);
  CHECK_APPROX(got.width, want.width);
  CHECK_APPROX(got.height, want.height);
}

static ComponentConfig row() {
  return ComponentConfig{}
      .with_size({pixels(278), pixels(32)})
      .with_absolute_position(20, 30)
      .with_skip_grid_snap(true)
      .with_custom_background(Color{40, 90, 160, 255});
}

static Padding chip_inset() {
  return Padding{.top = pixels(3),
                 .left = pixels(4),
                 .bottom = pixels(7),
                 .right = pixels(28)};
}

// Hanabi's row is the case: 32px of pitch, a chip that is neither the
// full height nor as close to the trailing edge as to the leading one.
// Neither renderer gets a symmetric stand-in.
TEST(four_sides_are_independent_in_both_renderers) {
  for (bool batched : {false, true}) {
    const Painted p =
        paint(row().with_background_inset(chip_inset()), batched);
    const auto fills = calls_for(p, "rectangle_rounded");
    CHECK(fills.size() == 1);
    if (fills.empty())
      continue;
    check_rect(fills[0].rect, {p.box.x + 4.f, p.box.y + 3.f,
                               p.box.width - 32.f, p.box.height - 10.f});
    CHECK_APPROX(p.box.width, 278.f);
    CHECK_APPROX(p.box.height, 32.f);
  }
}

TEST(unset_sides_are_zero) {
  const Painted p =
      paint(row().with_background_inset(Padding::Right(pixels(28))));
  const auto fills = calls_for(p, "rectangle_rounded");
  CHECK(fills.size() == 1);
  if (!fills.empty())
    check_rect(fills[0].rect,
               {p.box.x, p.box.y, p.box.width - 28.f, p.box.height});
}

// A Size has to mean what Sizes mean elsewhere, not have its raw value
// read off it: percent is the box being inset, and screen_pct reads the
// axis it insets, so the same share of an 800x600 screen is 40px across
// and 30px down.
TEST(percent_and_screen_sides_resolve_against_their_axis) {
  const Painted p = paint(
      ComponentConfig{}
          .with_size({pixels(200), pixels(100)})
          .with_absolute_position(20, 30)
          .with_skip_grid_snap(true)
          .with_background_inset(Padding{.top = screen_pct(0.05f),
                                         .left = screen_pct(0.05f),
                                         .bottom = percent(0.1f),
                                         .right = percent(0.1f)})
          .with_custom_background(Color{40, 90, 160, 255}));
  const auto fills = calls_for(p, "rectangle_rounded");
  CHECK(fills.size() == 1);
  if (!fills.empty())
    check_rect(fills[0].rect,
               {p.box.x + 40.f, p.box.y + 30.f, 140.f, 60.f});

  // Nothing a fill can measure, so zero rather than the raw value.
  const Painted unsupported = paint(
      row().with_background_inset(Padding{.left = children(40),
                                          .right = pixels(28)}));
  const auto kept = calls_for(unsupported, "rectangle_rounded");
  CHECK(kept.size() == 1);
  if (!kept.empty())
    check_rect(kept[0].rect, {unsupported.box.x, unsupported.box.y,
                              unsupported.box.width - 28.f,
                              unsupported.box.height});
}

// pixels() on an Adaptive widget is logical, as it is for that widget's
// padding and border. The old float spelling goes through the same
// Padding, so it zooms with the box instead of staying device pixels
// while the chip around it grows.
TEST(adaptive_pixels_zoom_with_the_widget) {
  const auto adaptive = [] {
    return ComponentConfig{}
        .with_size({pixels(200), pixels(40)})
        .with_scaling_mode(ScalingMode::Adaptive)
        .with_skip_grid_snap(true)
        .with_custom_background(Color{40, 90, 160, 255});
  };
  const Painted p = paint(adaptive().with_background_inset(chip_inset()),
                          false, false, 2.f);
  CHECK_APPROX(p.box.width, 400.f);
  CHECK_APPROX(p.box.height, 80.f);
  const auto fills = calls_for(p, "rectangle_rounded");
  CHECK(fills.size() == 1);
  if (!fills.empty())
    check_rect(fills[0].rect, {p.box.x + 8.f, p.box.y + 6.f,
                               p.box.width - 64.f, p.box.height - 20.f});

  const Painted symmetric = paint(adaptive().with_background_inset(3.f, 4.f),
                                  true, false, 2.f);
  const auto old = calls_for(symmetric, "rectangle_rounded");
  CHECK(old.size() == 1);
  if (!old.empty())
    check_rect(old[0].rect, {symmetric.box.x + 6.f, symmetric.box.y + 8.f,
                             symmetric.box.width - 12.f,
                             symmetric.box.height - 16.f});
}

TEST(oversized_sides_collapse_and_negative_sides_grow) {
  const Painted p = paint(row().with_background_inset(
      Padding{.top = pixels(20),
              .left = pixels(200),
              .bottom = pixels(20),
              .right = pixels(100)}));
  const auto fills = calls_for(p, "rectangle_rounded");
  CHECK(fills.size() == 1);
  if (!fills.empty())
    check_rect(fills[0].rect, {p.box.x + 200.f, p.box.y + 20.f, 0.f, 0.f});

  const Painted grown = paint(row().with_background_inset(
      Padding{.top = pixels(-2), .left = pixels(-5), .right = pixels(28)}));
  const auto wider = calls_for(grown, "rectangle_rounded");
  CHECK(wider.size() == 1);
  if (!wider.empty())
    check_rect(wider[0].rect, {grown.box.x - 5.f, grown.box.y - 2.f,
                               grown.box.width - 23.f, grown.box.height + 2.f});
}

// Hover is the fill with another colour, and a selected row is a custom
// fill, so both have to land on the chip. The hot widget here is really
// hot; the earlier hover case only configured a colour nobody painted.
TEST(hover_paints_the_asymmetric_chip_in_both_renderers) {
  for (bool batched : {false, true}) {
    const Painted p = paint(row()
                                .with_background_inset(chip_inset())
                                .with_custom_hover_bg(Color{200, 120, 40, 255}),
                            batched, true);
    const auto fills = calls_in(p, Color{200, 120, 40, 255});
    CHECK(fills.size() == 1);
    if (!fills.empty())
      check_rect(fills[0].rect, {p.box.x + 4.f, p.box.y + 3.f,
                                 p.box.width - 32.f, p.box.height - 10.f});
  }
}

// The radius belongs to the shape the designer drew. Converted against
// the 60px box and drawn on the 40px chip, a 10px radius came out at
// 6.7px, which is the second half of hanabi's corner measurement.
TEST(gradient_and_pixel_radius_belong_to_the_chip) {
  for (bool batched : {false, true}) {
    const Painted p = paint(
        ComponentConfig{}
            .with_size({pixels(100), pixels(60)})
            .with_absolute_position(20, 20)
            .with_skip_grid_snap(true)
            .with_background_inset(Padding{.top = pixels(5),
                                           .left = pixels(10),
                                           .bottom = pixels(15),
                                           .right = pixels(30)})
            .with_corner_radius(10.f)
            .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                  {0.5f, Color{0, 255, 0, 255}},
                                  {1.f, Color{0, 0, 255, 255}}}),
        batched);
    const auto fills = calls_for(p, "gradient_h");
    CHECK(fills.size() == 1);
    if (fills.empty())
      continue;
    check_rect(fills[0].rect, {p.box.x + 10.f, p.box.y + 5.f, 60.f, 40.f});
    CHECK(fills[0].text.find("roundness=0.500000") != std::string::npos);
  }
}

// Everything that is not the fill stays where layout put it. That is the
// whole reason the inset exists: dropping the chip a pixel must not move
// the label, the pitch or the border with it.
TEST(border_shadow_glow_and_label_keep_the_widget_rect) {
  const Color border{210, 30, 90, 255};
  const Color shadow{20, 200, 90, 120};
  const Color glow{90, 40, 220, 160};
  const auto decorated = [&] {
    return row()
        .with_label("Inbox")
        .with_font(UIComponent::DEFAULT_FONT, pixels(14))
        .disable_rounded_corners()
        .with_border_top(border, pixels(2))
        .with_border_left(border, pixels(3))
        .with_hard_shadow(4.f, 6.f, shadow)
        .with_glow(glow, 9.f);
  };
  for (bool batched : {false, true}) {
    const Painted plain = paint(decorated(), batched);
    const Painted p =
        paint(decorated().with_background_inset(chip_inset()), batched);
    CHECK_APPROX(p.box.x, plain.box.x);
    CHECK_APPROX(p.box.width, plain.box.width);

    const auto shadows = calls_in(p, shadow);
    CHECK(shadows.size() == 1);
    if (!shadows.empty())
      check_rect(shadows[0].rect, {p.box.x + 4.f, p.box.y + 6.f, p.box.width,
                                   p.box.height});

    bool outer_glow = false;
    for (const auto &call : calls_in(p, glow))
      outer_glow = outer_glow ||
                   (std::fabs(call.rect.x - (p.box.x - 9.f)) < 1.5f &&
                    std::fabs(call.rect.width - (p.box.width + 18.f)) < 1.5f);
    CHECK(outer_glow);

    // Top side across the full box, left side down it.
    const auto sides = calls_in(p, border);
    bool top = false, left = false;
    for (const auto &call : sides) {
      top = top || (std::fabs(call.rect.x - p.box.x) < 1.5f &&
                    std::fabs(call.rect.y - p.box.y) < 1.5f &&
                    std::fabs(call.rect.width - p.box.width) < 1.5f);
      left = left || (std::fabs(call.rect.x - p.box.x) < 1.5f &&
                      call.rect.height > p.box.height - 4.f);
    }
    CHECK(top);
    CHECK(left);

    const auto before = calls_for(plain, "text");
    const auto after = calls_for(p, "text");
    CHECK(!before.empty() && before.size() == after.size());
    if (!before.empty() && before.size() == after.size()) {
      CHECK_APPROX(after[0].rect.x, before[0].rect.x);
      CHECK_APPROX(after[0].rect.y, before[0].rect.y);
    }
  }
}

// In the RTL pseudo-locale the trailing edge is the left one, so the
// roomy side has to travel with padding and margin rather than stay
// pinned to the right.
TEST(rtl_mirrors_the_horizontal_sides) {
  struct Guard {
    Guard() { UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::RtlWords); }
    ~Guard() { UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::None); }
  } guard;
  const Painted p = paint(ComponentConfig{}
                              .with_size({pixels(278), pixels(32)})
                              .with_skip_grid_snap(true)
                              .with_background_inset(chip_inset())
                              .with_custom_background(Color{40, 90, 160, 255}));
  const auto fills = calls_for(p, "rectangle_rounded");
  CHECK(fills.size() == 1);
  if (!fills.empty())
    check_rect(fills[0].rect, {p.box.x + 28.f, p.box.y + 3.f,
                               p.box.width - 32.f, p.box.height - 10.f});
}

TEST(overrides_carry_the_four_sides) {
  ComponentConfig base = row().with_background_inset(2.f, 2.f);
  const ComponentConfig merged =
      base.apply_overrides(ComponentConfig{}.with_background_inset(chip_inset()));
  CHECK(merged.bg_inset.has_value());
  if (merged.bg_inset) {
    CHECK_APPROX(merged.bg_inset->left.value, 4.f);
    CHECK_APPROX(merged.bg_inset->right.value, 28.f);
    CHECK_APPROX(merged.bg_inset->top.value, 3.f);
    CHECK_APPROX(merged.bg_inset->bottom.value, 7.f);
  }
}

} // namespace

int main() { return ui_test::run_registered_tests("bg_inset"); }
