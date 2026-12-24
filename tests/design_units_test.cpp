// Letterboxed design units: one scale, everywhere a Size can turn up.
//
// The claim worth testing is not "850 * 0.8 is 680". It is that layout, grid
// snapping, hit testing and on_draw all answer from that one number, because
// a partial version is two unit systems and the screens that asked for this
// would keep their hand-written pixels(v * s) preamble. So this builds the
// same screen at four aspect ratios with snapping on, clicks it where the
// arithmetic says the button is rather than where rect() says, and reads the
// rect both renderers hand a painter.
//
// AH_DESIGN_UNITS_SHOT=/path.png also writes that screen at two aspect
// ratios, rendered for real into their own targets.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/measure_config.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

void check_near(float got, float want, const char *what) {
  ui_test::check(near(got, want), what, __FILE__, __LINE__);
  if (!near(got, want))
    std::fprintf(stderr, "        %s: got %.3f vs %.3f\n", what, got, want);
}

// The harness lays out at 800x600 and registers that resolution. A design
// screen has to be told the real one in all three places a real app would:
// the singleton layout and measure_config read, the context rendering reads,
// and the root itself.
void put_on_screen(ImmTestHarness &h, int w, int height, float ui_scale = 1.f) {
  if (auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>())
    res->current_resolution = window_manager::Resolution{w, height};
  h.context().screen_width = static_cast<float>(w);
  h.context().screen_height = static_cast<float>(height);
  h.context().theme.ui_scale = ui_scale;
  h.context().scaling_mode.reset();
  auto &root = h.root().get<UIComponent>();
  root.set_desired_width(pixels(static_cast<float>(w)));
  root.set_desired_height(pixels(static_cast<float>(height)));
  h.begin_frame();
}

void lay_out(ImmTestHarness &h, int w, int height, float ui_scale = 1.f) {
  // Snapping on: apps ship with it on, and it is half of what this is about.
  h.layout_only(true, {w, height}, ui_scale);
}

const Color kStage{24, 28, 38, 255};
const Color kPanel{38, 46, 64, 255};
const Color kCard{52, 64, 88, 255};
const Color kAccent{94, 234, 212, 255};
const Color kInk{235, 240, 250, 255};
const Color kMuted{150, 162, 184, 255};

// One screen, written once in design units. 850 is deliberate: it is the
// number the census found snapping to 852.
struct Screen {
  EntityID stage = -1;
  EntityID panel = -1;
  EntityID button = -1;
  EntityID title = -1;
  DesignStageGeometry geometry;
};

Screen build_screen(ImmTestHarness &h,
                    std::optional<RenderPrimitive::DrawContext> *painted =
                        nullptr) {
  Screen out;
  auto stage = design_stage(
      h.context(), mk(h.root(), 0), StageScaling::Letterboxed,
      ComponentConfig{}.with_custom_background(kStage).with_corner_radius(0)
          .with_debug_name("stage"));
  out.stage = stage.ent().id;
  out.geometry = stage.geometry;

  auto panel = div(h.context(), mk(stage.ent(), 0),
                   ComponentConfig{}
                       .with_design_size(850, 520)
                       .with_absolute_position(design_px(68), design_px(96))
                       .with_padding(Padding::all(design_px(24)))
                       .with_border(kAccent, design_px(2))
                       .with_custom_background(kPanel)
                       .with_corner_radius(12.f * stage.scale())
                       .with_debug_name("panel"));
  out.panel = panel.ent().id;

  auto title = label(h.context(), mk(stage.ent(), 1), "Deploy settings",
                     ComponentConfig{}
                         .with_design_size(600, 44)
                         .with_absolute_position(design_px(68), design_px(36))
                         .with_font_size(design_px(32))
                         .with_custom_text_color(kInk)
                         .with_debug_name("title"));
  out.title = title.ent().id;

  const char *names[] = {"Region", "Instances", "Rollout"};
  const char *values[] = {"us-west", "12", "25% of fleet"};
  for (int i = 0; i < 3; i++) {
    const float y = 150.f + 150.f * static_cast<float>(i);
    div(h.context(), mk(stage.ent(), 10 + i),
        ComponentConfig{}
            .with_design_size(784, 92)
            .with_absolute_position(design_px(101), design_px(y))
            .with_custom_background(kCard)
            .with_corner_radius(10.f * stage.scale()));
    label(h.context(), mk(stage.ent(), 20 + i), names[i],
          ComponentConfig{}
              .with_design_size(300, 32)
              .with_absolute_position(design_px(133), design_px(y + 16))
              .with_font_size(design_px(20))
              .with_custom_text_color(kMuted));
    label(h.context(), mk(stage.ent(), 30 + i), values[i],
          ComponentConfig{}
              .with_design_size(400, 36)
              .with_absolute_position(design_px(133), design_px(y + 46))
              .with_font_size(design_px(26))
              .with_custom_text_color(kInk));
  }

  div(h.context(), mk(stage.ent(), 4),
      ComponentConfig{}
          .with_design_size(262, 520)
          .with_absolute_position(design_px(950), design_px(96))
          .with_custom_background(kPanel)
          .with_corner_radius(12.f * stage.scale()));
  label(h.context(), mk(stage.ent(), 5), "This deploy",
        ComponentConfig{}
            .with_design_size(200, 32)
            .with_absolute_position(design_px(982), design_px(128))
            .with_font_size(design_px(20))
            .with_custom_text_color(kMuted));
  label(h.context(), mk(stage.ent(), 6), "3 hosts",
        ComponentConfig{}
            .with_design_size(200, 44)
            .with_absolute_position(design_px(982), design_px(172))
            .with_font_size(design_px(34))
            .with_custom_text_color(kInk));
  label(h.context(), mk(stage.ent(), 7), "about 4 minutes",
        ComponentConfig{}
            .with_design_size(220, 32)
            .with_absolute_position(design_px(982), design_px(232))
            .with_font_size(design_px(18))
            .with_custom_text_color(kMuted));
  div(h.context(), mk(stage.ent(), 8),
      ComponentConfig{}
          .with_design_size(198, 8)
          .with_absolute_position(design_px(982), design_px(540))
          .with_custom_background(kAccent)
          .with_corner_radius(4.f * stage.scale()));

  auto config = ComponentConfig{}
                    .with_design_size(220, 56)
                    .with_absolute_position(design_px(698), design_px(640))
                    .with_font_size(design_px(20))
                    .with_label("Deploy")
                    .with_custom_background(kAccent)
                    .with_custom_text_color(Color{10, 24, 28, 255})
                    .with_corner_radius(10.f * stage.scale())
                    .with_debug_name("deploy");
  if (painted)
    config.with_on_draw_fg(
        [painted](const RenderPrimitive::DrawContext &d) { *painted = d; });
  auto btn = button(h.context(), mk(stage.ent(), 2), config);
  out.button = btn.ent().id;
  label(h.context(), mk(stage.ent(), 3), "850 wide in design space",
        ComponentConfig{}
            .with_design_size(500, 32)
            .with_absolute_position(design_px(68), design_px(652))
            .with_font_size(design_px(18))
            .with_custom_text_color(kMuted));
  return out;
}

RectangleType rect_of(EntityID id) {
  return UICollectionHolder::getEntityForIDEnforce(id)
      .get<UIComponent>()
      .rect();
}

void render(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{8, 10, 14, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
}

// A press, through the same two systems a real app runs.
bool press_fires(ImmTestHarness &h, EntityID id, float x, float y) {
  auto &ctx = h.context();
  ctx.mouse.pos = input::MousePosition{x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    clicks.for_each_with(*e, e->get<UIComponent>(),
                         e->get<HasClickListener>(), 0.f);
  }
  return UICollectionHolder::getEntityForIDEnforce(id)
      .get<HasClickListener>()
      .down;
}

} // namespace

TEST(one_scale_for_both_axes_and_the_old_helpers_keep_theirs) {
  check_near(design_scale(1280, 720), 1.f, "exact stage scale");
  check_near(design_scale(1024, 768), 0.8f, "4:3 scale");
  check_near(design_scale(1920, 1080), 1.5f, "16:9 scale");
  check_near(design_scale(720, 1280), 0.5625f, "tall scale");
  check_near(design_scale(0, 0), 1.f, "degenerate screen does not collapse");

  // Same answer on either axis, which is the entire difference from w1280.
  const float as_width = resolve_to_pixels(design_px(850), 1024, 768, 1024);
  const float as_height = resolve_to_pixels(design_px(850), 768, 768, 1024);
  check_near(as_width, 680.f, "850 design units at 4:3");
  check_near(as_height, as_width, "the axis does not change the answer");

  // w1280/h720 are untouched, including the shape-changing part.
  check_near(resolve_to_pixels(w1280(850), 1024, 768, 1024), 680.f,
             "w1280 still follows width");
  check_near(resolve_to_pixels(h720(100), 768, 768, 1024), 100.f * 768 / 720,
             "h720 still follows height");
  check_near(resolve_to_pixels(screen_pct(0.5f), 1024, 768, 1024), 512.f,
             "screen_pct unchanged");
  CHECK(w1280(850).dim == Dim::ScreenPercent);
  CHECK(h720(100).dim == Dim::ScreenPercent);

  // Adaptive says the window does not size elements, so a design unit is a
  // logical pixel there. Native pixels answer to nobody.
  check_near(resolve_to_pixels(design_px(100), 768, ScalingMode::Adaptive,
                               2.f, 768, 1024),
             200.f, "design in Adaptive is a logical pixel");
  check_near(resolve_to_pixels(native_px(100), 768, ScalingMode::Adaptive,
                               2.f, 768, 1024),
             100.f, "native in Adaptive");
  check_near(resolve_to_pixels(native_px(100), 768,
                               ScalingMode::Proportional, 2.f, 768, 1024),
             100.f, "native in Proportional");
  check_near(resolve_to_pixels(pixels(100), 768, ScalingMode::Adaptive, 2.f,
                               768, 1024),
             200.f, "pixels in Adaptive still zooms");
  // A widget handing the result back as pixels() must not zoom it twice.
  check_near(resolve_to_logical_pixels(design_px(100), 768,
                                       ScalingMode::Adaptive, 768, 1024),
             100.f, "logical design in Adaptive");
  check_near(resolve_to_logical_pixels(design_px(100), 768,
                                       ScalingMode::Proportional, 768, 1024),
             80.f, "logical design letterboxes");

  CHECK(half_size(design_px(850)).dim == Dim::Design);
  check_near(half_size(design_px(850)).value, 425.f, "half a design size");
  CHECK(with_value(design_px(850), 44).dim == Dim::Design);
  CHECK(resolves_without_tree(Dim::Design));
  CHECK(!resolves_without_tree(Dim::Percent));
  CHECK(is_exact_size(Dim::NativePixels));
  CHECK(!is_exact_size(Dim::ScreenPercent));

  const auto tall = design_stage_geometry(720, 1280);
  check_near(tall.width, 720.f, "tall stage width");
  check_near(tall.height, 405.f, "tall stage height");
  check_near(tall.y, 437.5f, "tall stage centred");
  const auto adaptive =
      design_stage_geometry(1024, 768, StageScaling::Adaptive, 2.f);
  CHECK(adaptive.width == 1024 && adaptive.height == 768);
  CHECK(adaptive.px(10).dim == Dim::Pixels);
  CHECK(design_stage_geometry(1024, 768, StageScaling::NativePixels)
            .px(10)
            .dim == Dim::NativePixels);
}

TEST(the_same_screen_keeps_its_shape_at_four_aspect_ratios) {
  struct Case {
    int w, height;
    const char *name;
  };
  for (const Case c : {Case{1280, 720, "exact"}, Case{1024, 768, "4:3"},
                       Case{1920, 1080, "16:9"}, Case{720, 1280, "tall"}}) {
    ImmTestHarness h;
    put_on_screen(h, c.w, c.height);
    const Screen screen = build_screen(h);
    lay_out(h, c.w, c.height);
    const float s = design_scale(static_cast<float>(c.w),
                                 static_cast<float>(c.height));
    const auto stage = design_stage_geometry(static_cast<float>(c.w),
                                             static_cast<float>(c.height));

    const auto stage_rect = rect_of(screen.stage);
    check_near(stage_rect.x, stage.x, "stage x");
    check_near(stage_rect.y, stage.y, "stage y");
    check_near(stage_rect.width, 1280 * s, "stage width");
    check_near(stage_rect.height, 720 * s, "stage height");
    // It fits, with bars on at most one axis.
    CHECK(stage_rect.x >= 0 && stage_rect.y >= 0);
    CHECK(stage_rect.x + stage_rect.width <= c.w + 0.01f);
    CHECK(stage_rect.y + stage_rect.height <= c.height + 0.01f);

    const auto panel = rect_of(screen.panel);
    check_near(panel.x, stage.x + 68 * s, "panel x");
    check_near(panel.y, stage.y + 96 * s, "panel y");
    // Not 852, at any size, with grid snapping on.
    check_near(panel.width, 850 * s, "850 stays 850");
    check_near(panel.height, 520 * s, "panel height");
    check_near(UICollectionHolder::getEntityForIDEnforce(screen.panel)
                   .get<UIComponent>()
                   .computed_padd[Axis::left],
               24 * s, "design padding");

    const auto btn = rect_of(screen.button);
    check_near(btn.x, stage.x + 698 * s, "button x");
    check_near(btn.y, stage.y + 640 * s, "button y");
    check_near(btn.width, 220 * s, "button width");
    check_near(btn.height, 56 * s, "button height");
    // Everything the screen drew is inside the stage. w1280/h720 could not
    // promise that at 4:3, which is why this exists.
    CHECK(btn.x + btn.width <= stage.x + stage.width + 0.01f);
    CHECK(panel.y + panel.height <= stage.y + stage.height + 0.01f);
    std::printf("    %s %dx%d scale %.4f panel %.1fx%.1f at %.1f,%.1f\n",
                c.name, c.w, c.height, s, panel.width, panel.height, panel.x,
                panel.y);
  }
}

TEST(flow_children_gaps_and_constraints_use_the_same_scale) {
  for (const auto [w, height] :
       {std::pair{1280, 720}, std::pair{1024, 768}, std::pair{720, 1280}}) {
    ImmTestHarness h;
    put_on_screen(h, w, height);
    const float s = design_scale(static_cast<float>(w),
                                 static_cast<float>(height));
    auto stage = design_stage(h.context(), mk(h.root(), 0));
    auto row = div(h.context(), mk(stage.ent(), 0),
                   ComponentConfig{}
                       .with_design_size(1100, 80)
                       .with_absolute_position(design_px(40), design_px(40))
                       .with_flex_direction(FlexDirection::Row)
                       .with_gap(design_px(10))
                       .with_debug_name("row"));
    auto first = div(h.context(), mk(row.ent(), 0),
                     ComponentConfig{}.with_design_size(850, 40));
    auto second = div(h.context(), mk(row.ent(), 1),
                      ComponentConfig{}.with_design_size(100, 40)
                          .with_margin(Margin{.left = design_px(20)}));
    auto capped = div(h.context(), mk(stage.ent(), 1),
                      ComponentConfig{}
                          .with_design_size(1000, 40)
                          .with_max_width(design_px(850))
                          .with_absolute_position(design_px(40), design_px(200)));
    auto floored = div(h.context(), mk(stage.ent(), 2),
                       ComponentConfig{}
                           .with_design_size(100, 40)
                           .with_min_width(design_px(333))
                           .with_absolute_position(design_px(40),
                                                   design_px(280)));
    // A share of something still snaps to the screen grid. Design units did
    // not turn snapping off for everybody else.
    auto share = div(h.context(), mk(stage.ent(), 3),
                     ComponentConfig{}
                         .with_size(ComponentSize{percent(0.5f), design_px(40)})
                         .with_absolute_position(design_px(0), design_px(360)));
    lay_out(h, w, height);

    const auto a = first.cmp().rect();
    const auto b = second.cmp().rect();
    check_near(a.width, 850 * s, "flow child width");
    // 40 + 850 + 10 of gap + 20 of margin, unsnapped at every size.
    check_near(b.x, stage.geometry.x + 920 * s,
               "the child after an 850-wide one lands where it should");
    check_near(capped.cmp().rect().width, 850 * s, "design max width");
    check_near(floored.cmp().rect().width, 333 * s, "design min width");
    CHECK(share.cmp().rect().width > 0.f);
  }

  // At 720p the grid is 4px, and 850 in a share-based unit is what used to
  // come back 852. Pinning both sides keeps this test honest about which one
  // changed.
  ImmTestHarness h;
  put_on_screen(h, 1280, 720);
  auto legacy = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{w1280(850), h720(40)})
                        .with_absolute_position(pixels(0), pixels(0)));
  lay_out(h, 1280, 720);
  check_near(legacy.cmp().rect().width, 852.f,
             "w1280 still snaps 850 to 852");
}

TEST(a_click_lands_where_the_design_says_and_nowhere_else) {
  for (const auto [w, height] :
       {std::pair{1024, 768}, std::pair{720, 1280}, std::pair{1920, 1080}}) {
    ImmTestHarness h;
    put_on_screen(h, w, height);
    const Screen screen = build_screen(h);
    lay_out(h, w, height);
    const float s = design_scale(static_cast<float>(w),
                                 static_cast<float>(height));
    const auto stage = design_stage_geometry(static_cast<float>(w),
                                             static_cast<float>(height));
    // Derived from the design numbers, not from rect(): asking rect() where
    // to click would pass even if layout and hit testing disagreed with the
    // screen in exactly the same way.
    const float cx = stage.x + (698 + 110) * s;
    const float cy = stage.y + (640 + 28) * s;
    CHECK(press_fires(h, screen.button, cx, cy));
    // A design unit inside each edge, and a few outside.
    CHECK(press_fires(h, screen.button, stage.x + 699 * s, cy));
    CHECK(!press_fires(h, screen.button, stage.x + 690 * s, cy));
    CHECK(!press_fires(h, screen.button, cx, stage.y + 630 * s));
    // The bars are not part of the screen.
    if (stage.y > 4.f)
      CHECK(!press_fires(h, screen.button, cx, stage.y / 2.f));
    if (stage.x > 4.f)
      CHECK(!press_fires(h, screen.button, stage.x / 2.f, cy));
  }
}

TEST(both_renderers_hand_on_draw_the_box_that_was_laid_out) {
  std::optional<RenderPrimitive::DrawContext> seen[2];
  for (int i = 0; i < 2; i++) {
    ImmTestHarness h;
    put_on_screen(h, 1024, 768);
    const Screen screen = build_screen(h, &seen[i]);
    lay_out(h, 1024, 768);
    const auto laid_out = rect_of(screen.button);
    render(h, i == 1);
    CHECK(seen[i].has_value());
    if (!seen[i])
      continue;
    // Size exactly; the origin is rounded to a screen pixel, which is what
    // every widget in this library gets and not a design-unit conversion.
    check_near(seen[i]->rect.width, laid_out.width, "on_draw width");
    check_near(seen[i]->rect.height, laid_out.height, "on_draw height");
    CHECK(std::fabs(seen[i]->rect.x - laid_out.x) <= 0.5f);
    CHECK(std::fabs(seen[i]->rect.y - laid_out.y) <= 0.5f);
    check_near(seen[i]->design_scale, 0.8f, "on_draw design scale");
    check_near(seen[i]->scale, 1.f, "Proportional scale stays 1");
    // A painter's 12-unit inset lands inside the box it was given.
    CHECK(seen[i]->rect.x + 12 * seen[i]->design_scale <
          seen[i]->rect.x + seen[i]->rect.width);
  }
  if (seen[0] && seen[1]) {
    check_near(seen[1]->rect.x, seen[0]->rect.x, "renderers agree on x");
    check_near(seen[1]->rect.width, seen[0]->rect.width,
               "renderers agree on width");
    check_near(seen[1]->design_scale, seen[0]->design_scale,
               "renderers agree on design scale");
  }
}

TEST(text_borders_and_measurement_follow_the_stage) {
  ImmTestHarness h;
  put_on_screen(h, 640, 720); // scale 0.5, bars top and bottom
  auto stage = design_stage(h.context(), mk(h.root(), 0));
  check_near(stage.scale(), 0.5f, "half-size stage");
  auto text = label(h.context(), mk(stage.ent(), 0), "Hello",
                    ComponentConfig{}
                        .with_size(ComponentSize{Size{.dim = Dim::Text},
                                                 Size{.dim = Dim::Text}})
                        .with_font_size(design_px(20))
                        // A Text box is a share of its measurement, so it
                        // still snaps up to the grid; this case is about the
                        // font, so it says so.
                        .with_skip_grid_snap(true)
                        .with_absolute_position(design_px(40), design_px(40))
                        .with_debug_name("text"));
  auto boxed = div(h.context(), mk(stage.ent(), 1),
                   ComponentConfig{}
                       .with_design_size(400, 200)
                       .with_absolute_position(design_px(40), design_px(200))
                       .with_custom_background(Color{20, 24, 32, 255})
                       .with_border(Color{255, 0, 0, 255}, design_px(10))
                       .with_corner_radius(0)
                       .with_debug_name("boxed"));
  lay_out(h, 640, 720);
  // The harness measures a glyph at half the font size, so five characters
  // of design 20 on a half-size stage are 25 screen pixels.
  check_near(text.cmp().rect().width, 25.f, "text sized by a design font");
  check_near(text.cmp().rect().height, 10.f, "design font height");

  // measure_config has to answer what layout answered, margin included.
  const auto measured = measure_config(
      ComponentConfig{}.with_design_size(850, 100)
          .with_margin(Margin{.top = design_px(10), .left = design_px(20)}),
      640, 720);
  check_near(measured.size.x, 425.f, "measured design width");
  check_near(measured.size.y, 50.f, "measured design height");
  check_near(measured.margin.x, 10.f, "measured design margin");

  render(h, false);
  const auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  const auto rect = boxed.cmp().rect();
  const auto px = [&](int x, int y) {
    const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
    return std::array<int, 3>{capture->pixels[o], capture->pixels[o + 1],
                              capture->pixels[o + 2]};
  };
  const int mid = static_cast<int>(rect.y + rect.height / 2);
  // A 10-unit border is 5 screen pixels here: red at 2 in, panel at 12 in.
  const auto edge = px(static_cast<int>(rect.x) + 2, mid);
  const auto inside = px(static_cast<int>(rect.x) + 12, mid);
  CHECK(edge[0] > 180 && edge[1] < 80);
  CHECK(inside[0] < 80);
}

TEST(the_opt_outs_are_arguments_not_another_helper) {
  {
    ImmTestHarness h;
    put_on_screen(h, 1024, 768, 2.f);
    auto stage = design_stage(h.context(), mk(h.root(), 0),
                              StageScaling::Adaptive);
    CHECK(h.context().scaling_mode == ScalingMode::Adaptive);
    auto logical = div(h.context(), mk(stage.ent(), 0),
                       ComponentConfig{}.with_size(stage.size(100, 50))
                           .with_absolute_position(stage.px(10), stage.px(10)));
    auto design = div(h.context(), mk(stage.ent(), 1),
                      ComponentConfig{}.with_design_size(100, 50)
                          .with_absolute_position(design_px(10),
                                                  design_px(100)));
    auto native = div(h.context(), mk(stage.ent(), 2),
                      ComponentConfig{}
                          .with_size(ComponentSize{native_px(100),
                                                   native_px(50)})
                          .with_absolute_position(native_px(10),
                                                  native_px(300)));
    lay_out(h, 1024, 768, 2.f);
    check_near(stage.cmp().rect().width, 1024.f, "Adaptive stage fills");
    check_near(stage.cmp().rect().height, 768.f, "Adaptive stage height");
    check_near(logical.cmp().rect().width, 200.f, "logical pixels zoom");
    check_near(design.cmp().rect().width, 200.f,
               "design units reflow with the screen");
    check_near(design.cmp().rect().y, 200.f, "design offset in Adaptive");
    check_near(native.cmp().rect().width, 100.f, "native ignores the zoom");
    check_near(native.cmp().rect().y, 300.f, "native offset");
    check_near(stage.scale(), 2.f, "Adaptive stage scale");
  }
  {
    ImmTestHarness h;
    put_on_screen(h, 1024, 768, 2.f);
    auto stage = design_stage(h.context(), mk(h.root(), 0),
                              StageScaling::NativePixels);
    auto box = div(h.context(), mk(stage.ent(), 0),
                   ComponentConfig{}.with_size(stage.size(850, 50))
                       .with_absolute_position(stage.px(10), stage.px(10)));
    lay_out(h, 1024, 768, 2.f);
    check_near(stage.cmp().rect().width, 1024.f, "native stage fills");
    check_near(box.cmp().rect().width, 850.f, "native box is 850 screen px");
    check_near(stage.scale(), 1.f, "native has no scale");
  }
  {
    // One component can still opt out on its own, inside a letterboxed
    // screen, without the stage changing.
    ImmTestHarness h;
    put_on_screen(h, 640, 720, 2.f);
    auto stage = design_stage(h.context(), mk(h.root(), 0));
    auto zoomed = div(h.context(), mk(stage.ent(), 0),
                      ComponentConfig{}.with_design_size(100, 50)
                          .with_scaling_mode(ScalingMode::Adaptive)
                          .with_absolute_position(design_px(0), design_px(0)));
    lay_out(h, 640, 720, 2.f);
    check_near(zoomed.cmp().rect().width, 200.f, "per-component Adaptive");
  }
}

TEST(composites_keep_the_unit_they_were_given) {
  ImmTestHarness h;
  put_on_screen(h, 640, 720);
  auto stage = design_stage(h.context(), mk(h.root(), 0));
  std::vector<std::string> labels{"One", "Two", "Three"};
  auto group = button_group(
      h.context(), mk(stage.ent(), 0), labels,
      ComponentConfig{}.with_design_size(900, 60)
          .with_absolute_position(design_px(40), design_px(40))
          .with_flex_direction(FlexDirection::Row));
  auto list = virtual_list(
      h.context(), mk(stage.ent(), 1), size_t{100}, 20.f,
      [](size_t i, Entity &row) {
        (void)i;
        (void)row;
      },
      ComponentConfig{}.with_design_size(400, 200)
          .with_gap(design_px(8))
          .with_absolute_position(design_px(40), design_px(200)));
  lay_out(h, 640, 720);
  const auto &children = group.cmp().children;
  CHECK(children.size() == 3);
  if (children.size() == 3) {
    // 900 design units shared three ways on a half-size stage.
    for (EntityID child : children)
      check_near(rect_of(child).width, 150.f, "button group share");
  }
  check_near(list.cmp().rect().width, 200.f, "virtual list width");
  check_near(list.cmp().rect().height, 100.f, "virtual list height");
}

TEST(a_stored_config_resizes_instead_of_carrying_a_scale) {
  // The point of a lazy unit over pixels(v * s): a config built once, or one
  // sitting in styling defaults, is right after a resize it never heard of.
  const ComponentConfig config = ComponentConfig{}.with_design_size(850, 100)
                                     .with_font_size(design_px(20))
                                     .with_padding(Padding::all(design_px(12)));
  for (const auto [w, height, want] :
       {std::tuple{1280, 720, 850.f}, {640, 720, 425.f}, {2560, 1440, 1700.f}}) {
    ImmTestHarness h;
    put_on_screen(h, w, height);
    auto box = div(h.context(), mk(h.root(), 0),
                   ComponentConfig(config).with_absolute_position(
                       design_px(0), design_px(0)));
    lay_out(h, w, height);
    check_near(box.cmp().rect().width, want, "stored config at a new size");
  }
}

namespace {

void write_shot(const char *path) {
  struct Shot {
    int w, height;
    const char *caption;
  };
  const Shot shots[] = {{1024, 768, "1024 x 768   bars top and bottom"},
                        {720, 1280, "720 x 1280   the same screen, taller"}};
  graphics::RenderTextureType targets[2];
  for (int i = 0; i < 2; i++) {
    ImmTestHarness h;
    put_on_screen(h, shots[i].w, shots[i].height);
    build_screen(h);
    lay_out(h, shots[i].w, shots[i].height);
    FontManager fonts;
    fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
    targets[i] = load_render_texture(shots[i].w, shots[i].height);
    begin_texture_mode(targets[i]);
    graphics::clear_background(Color{8, 10, 14, 255});
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
    end_texture_mode();
  }
  // Side by side at a common height, captions outside the screens.
  constexpr float kHeight = 860.f;
  const float widths[2] = {1024.f * kHeight / 768.f, 720.f * kHeight / 1280.f};
  graphics::begin_frame();
  graphics::clear_background(Color{8, 10, 14, 255});
  float x = 24.f;
  for (int i = 0; i < 2; i++) {
    draw_texture_pro(
        targets[i].texture,
        {0, 0, static_cast<float>(shots[i].w),
         -static_cast<float>(shots[i].height)},
        {x, 56.f, widths[i], kHeight}, {0, 0}, 0.f, Color{255, 255, 255, 255},
        -1);
    raylib::DrawText(shots[i].caption, static_cast<int>(x), 20, 20,
                     raylib::Color{190, 200, 218, 255});
    x += widths[i] + 28.f;
  }
  graphics::end_frame();
  const auto capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  if (!capture) {
    std::fprintf(stderr, "shot capture failed\n");
    return;
  }
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  if (!raylib::ExportImage(img, path))
    std::fprintf(stderr, "shot export failed: %s\n", path);
  img.data = nullptr;
  for (auto &target : targets)
    unload_render_texture(target);
}

} // namespace

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 1720;
  config.height = 950;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("design units");
  if (const char *shot = std::getenv("AH_DESIGN_UNITS_SHOT"))
    write_shot(shot);
  graphics::shutdown();
  return result;
}
