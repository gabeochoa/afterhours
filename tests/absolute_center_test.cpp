// Exact rects for center/edge anchors. AH_SHOT_PATH also renders a PNG.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

const char *shot_path = nullptr;

struct PseudoGuard {
  explicit PseudoGuard(PseudoLocale mode) {
    UIStylingDefaults::get().set_pseudo_locale(mode);
  }
  ~PseudoGuard() {
    UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::None);
  }
};

// 400x300 with 20px padding: a 360x260 content box at (20, 20).
Entity &padded_parent(ImmTestHarness &h) {
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(400), pixels(300)})
                        .with_padding(Padding::all(pixels(20)))
                        .with_debug_name("parent"));
  return parent.ent();
}

void check_rect(ImmTestHarness &h, const char *name, float x, float y,
                float width, float height) {
  UIComponent *cmp = h.find(name);
  CHECK(cmp != nullptr);
  if (!cmp)
    return;
  const RectangleType r = cmp->rect();
  CHECK_APPROX(r.x, x);
  CHECK_APPROX(r.y, y);
  CHECK_APPROX(r.width, width);
  CHECK_APPROX(r.height, height);
}

struct AnchorCase {
  AbsoluteAnchor anchor;
  const char *name;
  float ox, oy, x, y;
};

void check_anchors(std::initializer_list<AnchorCase> cases) {
  ImmTestHarness h;
  h.begin_frame();
  Entity &parent = padded_parent(h);
  int i = 0;
  for (const auto &c : cases)
    div(h.context(), mk(parent, i++),
        ComponentConfig{}
            .with_size({pixels(80), pixels(40)})
            .with_absolute_position(c.anchor, c.ox, c.oy)
            .with_debug_name(c.name));
  h.layout_only();
  for (const auto &c : cases)
    check_rect(h, c.name, c.x, c.y, 80.f, 40.f);
}

} // namespace

TEST(center_fixed_panel_in_the_content_box) {
  ImmTestHarness h;
  h.begin_frame();
  Entity &parent = padded_parent(h);
  div(h.context(), mk(parent, 0),
      ComponentConfig{}
          .with_size({pixels(80), pixels(40)})
          .with_absolute_center()
          .with_debug_name("fixed"));
  h.layout_only();
  check_rect(h, "fixed", 160.f, 130.f, 80.f, 40.f);
}

TEST(center_offset_shifts_right_and_down) {
  ImmTestHarness h;
  h.begin_frame();
  Entity &parent = padded_parent(h);
  div(h.context(), mk(parent, 0),
      ComponentConfig{}
          .with_size({pixels(80), pixels(40)})
          .with_absolute_center(15.f, -10.f)
          .with_debug_name("shifted"));
  div(h.context(), mk(parent, 1),
      ComponentConfig{}
          .with_size({pixels(80), pixels(40)})
          .with_absolute_center(percent(0.10f), percent(0.10f))
          .with_debug_name("shifted_by_percent"));
  h.layout_only();
  check_rect(h, "shifted", 175.f, 120.f, 80.f, 40.f);
  check_rect(h, "shifted_by_percent", 196.f, 156.f, 80.f, 40.f);
}

TEST(center_percent_sized_panel) {
  ImmTestHarness h;
  h.begin_frame();
  Entity &parent = padded_parent(h);
  div(h.context(), mk(parent, 0),
      ComponentConfig{}
          .with_size({percent(0.5f), percent(0.25f)})
          .with_absolute_center()
          .with_debug_name("percent_panel"));
  h.layout_only();
  check_rect(h, "percent_panel", 110.f, 117.5f, 180.f, 65.f);
}

TEST(center_children_sized_panel) {
  ImmTestHarness h;
  h.begin_frame();
  Entity &parent = padded_parent(h);
  auto panel = div(h.context(), mk(parent, 0),
                   ComponentConfig{}
                       .with_size({children(), children()})
                       .with_absolute_center()
                       .with_flex_direction(FlexDirection::Column)
                       .with_no_wrap()
                       .with_padding(Padding::all(pixels(10)))
                       .with_gap(pixels(10))
                       .with_debug_name("shrink_wrapped"));
  div(h.context(), mk(panel.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(120), pixels(30)})
          .with_debug_name("panel_title"));
  div(h.context(), mk(panel.ent(), 1),
      ComponentConfig{}.with_size({pixels(80), pixels(20)}));
  h.layout_only();
  check_rect(h, "shrink_wrapped", 130.f, 110.f, 140.f, 80.f);
  check_rect(h, "panel_title", 140.f, 120.f, 120.f, 30.f);
}

// Wrapping sets the final height after the first absolute resolve.
TEST(center_wrapped_children_sized_panel) {
  ImmTestHarness h;
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(400), pixels(300)})
                        .with_debug_name("parent"));
  auto panel = div(h.context(), mk(parent.ent(), 0),
                   ComponentConfig{}
                       .with_size({pixels(180), children()})
                       .with_absolute_center()
                       .with_flex_direction(FlexDirection::Row)
                       .with_wrap()
                       .with_gap(pixels(10))
                       .with_debug_name("wrapped"));
  for (int i = 0; i < 3; ++i)
    div(h.context(), mk(panel.ent(), i),
        ComponentConfig{}.with_size({pixels(80), pixels(30)}));
  h.layout_only();
  check_rect(h, "wrapped", 110.f, 120.f, 180.f, 60.f);
}

TEST(edge_anchors_inset_from_their_edge) {
  check_anchors({
      {AbsoluteAnchor::CenterTop, "center_top", 0.f, 12.f, 160.f, 32.f},
      {AbsoluteAnchor::CenterBottom, "center_bottom", 0.f, 12.f, 160.f,
       228.f},
      {AbsoluteAnchor::LeadingCenter, "leading_center", 12.f, 0.f, 32.f,
       130.f},
      {AbsoluteAnchor::TrailingCenter, "trailing_center", 12.f, 0.f, 288.f,
       130.f},
  });
}

TEST(corners_are_unchanged) {
  check_anchors({
      {AbsoluteAnchor::LeadingTop, "leading_top", 12.f, 12.f, 32.f, 32.f},
      {AbsoluteAnchor::TrailingTop, "trailing_top", 12.f, 12.f, 288.f, 32.f},
      {AbsoluteAnchor::LeadingBottom, "leading_bottom", 12.f, 12.f, 32.f,
       228.f},
      {AbsoluteAnchor::TrailingBottom, "trailing_bottom", 12.f, 12.f, 288.f,
       228.f},
  });
}

TEST(centered_panel_follows_a_resize) {
  ImmTestHarness h;
  const auto build = [&](float width, float height) {
    h.begin_frame();
    auto parent = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size({pixels(width), pixels(height)})
                          .with_debug_name("parent"));
    auto panel = div(h.context(), mk(parent.ent(), 0),
                     ComponentConfig{}
                         .with_size({children(), children()})
                         .with_absolute_center()
                         .with_flex_direction(FlexDirection::Column)
                         .with_padding(Padding::all(pixels(10)))
                         .with_debug_name("panel"));
    div(h.context(), mk(panel.ent(), 0),
        ComponentConfig{}.with_size({pixels(120), pixels(60)}));
    h.layout_only();
  };
  build(400.f, 300.f);
  check_rect(h, "panel", 130.f, 110.f, 140.f, 80.f);
  build(600.f, 400.f);
  check_rect(h, "panel", 230.f, 160.f, 140.f, 80.f);
}

TEST(rtl_mirrors_leading_edges_and_leaves_the_center_alone) {
  const auto rects = [](PseudoLocale mode) {
    PseudoGuard guard(mode);
    ImmTestHarness h;
    h.begin_frame();
    auto parent = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size({pixels(400), pixels(300)})
                          .with_debug_name("parent"));
    div(h.context(), mk(parent.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(80), pixels(40)})
            .with_absolute_center(15.f, 0.f)
            .with_debug_name("center"));
    div(h.context(), mk(parent.ent(), 1),
        ComponentConfig{}
            .with_size({pixels(80), pixels(40)})
            .with_absolute_position(AbsoluteAnchor::LeadingCenter, 12.f, 0.f)
            .with_debug_name("leading"));
    div(h.context(), mk(parent.ent(), 2),
        ComponentConfig{}
            .with_size({pixels(80), pixels(40)})
            .with_absolute_position(AbsoluteAnchor::TrailingCenter, 12.f, 0.f)
            .with_debug_name("trailing"));
    h.layout_only();
    return std::array{h.find("center")->rect().x, h.find("leading")->rect().x,
                      h.find("trailing")->rect().x};
  };
  const auto ltr = rects(PseudoLocale::None);
  const auto rtl = rects(PseudoLocale::RtlWords);
  CHECK_APPROX(ltr[0], 175.f);
  CHECK_APPROX(rtl[0], 175.f);
  CHECK_APPROX(ltr[1], 12.f);
  CHECK_APPROX(rtl[1], 308.f);
  CHECK_APPROX(ltr[2], 308.f);
  CHECK_APPROX(rtl[2], 308.f);
}

TEST(hit_testing_agrees_with_the_centered_rect) {
  ImmTestHarness h;
  h.begin_frame();
  Entity &parent = padded_parent(h);
  auto target = button(h.context(), mk(parent, 0),
                       ComponentConfig{}
                           .with_label("Centered")
                           .with_size({pixels(120), pixels(44)})
                           .with_absolute_center()
                           .with_debug_name("target"));
  h.layout_only();
  const UIComponent &cmp = target.ent().get<UIComponent>();
  const RectangleType r = cmp.rect();
  const RectangleType hit = ui::detail::hit_rect(target.ent(), cmp);
  CHECK_APPROX(hit.x, r.x);
  CHECK_APPROX(hit.y, r.y);
  CHECK_APPROX(hit.width, r.width);
  CHECK_APPROX(hit.height, r.height);
  CHECK(ui::detail::point_in_hit_rect(
      target.ent(), cmp, {r.x + r.width * 0.5f, r.y + r.height * 0.5f}));
  CHECK(ui::detail::point_in_hit_rect(target.ent(), cmp,
                                      {r.x + 2.f, r.y + 2.f}));
  CHECK(!ui::detail::point_in_hit_rect(target.ent(), cmp, {24.f, 24.f}));
  const RectangleType ring = cmp.focus_rect(4.f);
  CHECK_APPROX(ring.x + ring.width * 0.5f, r.x + r.width * 0.5f);
  CHECK_APPROX(ring.y + ring.height * 0.5f, r.y + r.height * 0.5f);
}

namespace {

void build_shot(ImmTestHarness &h) {
  auto &ctx = h.context();
  div(ctx, mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(1280), pixels(720)})
          .with_background(Theme::Usage::Background)
          .with_corner_radius(0.f));
  div(ctx, mk(h.root(), 1),
      ComponentConfig{}
          .with_label("Centered without half-size math")
          .with_size({pixels(700), pixels(40)})
          .with_absolute_position(60.f, 36.f)
          .with_font_size(pixels(30.f)));
  div(ctx, mk(h.root(), 2),
      ComponentConfig{}
          .with_label("Each crosshair runs through its container's middle")
          .with_size({pixels(700), pixels(26)})
          .with_absolute_position(60.f, 80.f)
          .with_font_size(pixels(18.f))
          .with_text_color(Theme::Usage::FontMuted));

  const float xs[] = {60.f, 680.f};
  const char *headings[] = {"Fixed size  ·  340 x 200",
                            "Sized by its children"};
  Entity *containers[2];
  for (int i = 0; i < 2; ++i) {
    div(ctx, mk(h.root(), 10 + i),
        ComponentConfig{}
            .with_label(headings[i])
            .with_size({pixels(540), pixels(28)})
            .with_absolute_position(xs[i], 132.f)
            .with_font_size(pixels(19.f))
            .with_text_color(Theme::Usage::FontMuted));
    auto box = div(ctx, mk(h.root(), 20 + i),
                   ComponentConfig{}
                       .with_size({pixels(540), pixels(480)})
                       .with_absolute_position(xs[i], 168.f)
                       .with_background(Theme::Usage::Surface)
                       .with_border(ctx.theme.subtle_border(), 1.f)
                       .with_corner_radius(14.f)
                       .with_debug_name(i == 0 ? "shot_left" : "shot_right"));
    containers[i] = &box.ent();
    const Color line = colors::opacity_pct(ctx.theme.accent, 0.45f);
    div(ctx, mk(box.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(1), percent(1.f)})
            .with_absolute_center()
            .with_custom_background(line)
            .with_corner_radius(0.f));
    div(ctx, mk(box.ent(), 1),
        ComponentConfig{}
            .with_size({percent(1.f), pixels(1)})
            .with_absolute_center()
            .with_custom_background(line)
            .with_corner_radius(0.f));
  }

  auto fixed = div(ctx, mk(*containers[0], 2),
                   ComponentConfig{}
                       .with_size({pixels(340), pixels(200)})
                       .with_absolute_center()
                       .with_flex_direction(FlexDirection::Column)
                       .with_no_wrap()
                       .with_padding(Padding::all(pixels(22)))
                       .with_gap(pixels(10))
                       .with_custom_background(ctx.theme.raised_surface())
                       .with_border(ctx.theme.accent, 1.f)
                       .with_corner_radius(12.f)
                       .with_debug_name("shot_fixed"));
  div(ctx, mk(fixed.ent(), 0),
      ComponentConfig{}
          .with_label("Save this painting?")
          .with_size({percent(1.f), pixels(34)})
          .with_font_size(pixels(23.f)));
  div(ctx, mk(fixed.ent(), 1),
      ComponentConfig{}
          .with_label("The happy little trees aren't finished yet.")
          .with_size({percent(1.f), expand()})
          .with_font_size(pixels(17.f))
          .with_text_color(Theme::Usage::FontMuted));
  auto row = div(ctx, mk(fixed.ent(), 2),
                 ComponentConfig{}
                     .with_size({percent(1.f), children()})
                     .with_flex_direction(FlexDirection::Row)
                     .with_gap(pixels(12)));
  button(ctx, mk(row.ent(), 0),
         ComponentConfig{}
             .with_label("Keep painting")
             .with_size({expand(), pixels(46)})
             .with_font_size(pixels(18.f))
             .with_background(Theme::Usage::Secondary)
             .with_corner_radius(9.f));
  button(ctx, mk(row.ent(), 1),
         ComponentConfig{}
             .with_label("Save")
             .with_size({pixels(110), pixels(46)})
             .with_font_size(pixels(18.f))
             .with_background(Theme::Usage::Primary)
             .with_corner_radius(9.f));

  auto card = div(ctx, mk(*containers[1], 2),
                  ComponentConfig{}
                      .with_size({children(), children()})
                      .with_absolute_center()
                      .with_flex_direction(FlexDirection::Column)
                      .with_no_wrap()
                      .with_padding(Padding::all(pixels(22)))
                      .with_gap(pixels(10))
                      .with_custom_background(ctx.theme.raised_surface())
                      .with_border(ctx.theme.accent, 1.f)
                      .with_corner_radius(12.f)
                      .with_debug_name("shot_children"));
  div(ctx, mk(card.ent(), 0),
      ComponentConfig{}
          .with_label("Export a print")
          .with_size({pixels(320), pixels(34)})
          .with_font_size(pixels(23.f)));
  div(ctx, mk(card.ent(), 1),
      ComponentConfig{}
          .with_label("Nothing here declares the card's size.")
          .with_size({pixels(320), pixels(24)})
          .with_font_size(pixels(17.f))
          .with_text_color(Theme::Usage::FontMuted));
  const char *sizes[] = {"Small  ·  8 x 10", "Medium  ·  16 x 20",
                         "Large  ·  24 x 36", "Gallery  ·  36 x 48"};
  for (int i = 0; i < 4; ++i)
    button(ctx, mk(card.ent(), 10 + i),
           ComponentConfig{}
               .with_label(sizes[i])
               .with_size({pixels(320), pixels(46)})
               .with_font_size(pixels(18.f))
               .with_background(i == 1 ? Theme::Usage::Primary
                                       : Theme::Usage::Secondary)
               .with_corner_radius(9.f));
}

} // namespace

TEST(render_centered_panels_when_a_screenshot_is_requested) {
  if (!shot_path)
    return;
  ImmTestHarness h;
  h.context().screen_width = 1280.f;
  h.context().screen_height = 720.f;
  auto &root = h.root().get<UIComponent>();
  root.set_desired_width(pixels(1280));
  root.set_desired_height(pixels(720));
  if (auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>())
    res->current_resolution = {1280, 720};
  h.begin_frame();
  build_shot(h);
  h.layout_only(false, {1280, 720});

  // Assert equal space on both sides before capturing.
  for (const auto &[box_name, panel_name] :
       {std::pair{"shot_left", "shot_fixed"},
        std::pair{"shot_right", "shot_children"}}) {
    const RectangleType box = h.find(box_name)->rect();
    const RectangleType panel = h.find(panel_name)->rect();
    CHECK_APPROX(panel.x - box.x, box.x + box.width - panel.x - panel.width);
    CHECK_APPROX(panel.y - box.y, box.y + box.height - panel.y - panel.height);
  }

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(h.context().theme.background);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories(
      std::filesystem::path(shot_path).parent_path());
  std::ofstream file(shot_path, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(shot_path) > 1000);
}

int main() {
  shot_path = std::getenv("AH_SHOT_PATH");
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 1280;
  config.height = 720;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("absolute center");
  graphics::shutdown();
  return result;
}
