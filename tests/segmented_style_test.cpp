// Hanabi gap #664: segmented_control only made equal segments in one row, so
// "Space, Folder, Status, Origin, Node, None" ellipsized the long labels to
// pay for the short ones and a narrow pane clipped the control. Hanabi
// measures each label, packs lines that fit and draws a track per line, for
// every segmented row in Settings.
//
// The harness measures chars * font_size * 0.5, so a 20px font is 10px a
// character and the packing below is arithmetic a reader can check.
#include "ui_test_harness.h"

#include <array>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct Fixture {
  ImmTestHarness h;
  std::array<std::string_view, 6> labels{"Space", "Folder", "Status",
                                         "Origin", "Node",  "None"};
  size_t selected = 0;
  Entity *control = nullptr;

  static SegmentedStyle hugged() {
    return SegmentedStyle{.sizing = SegmentedSizing::Hug,
                          .segment_padding = 10.f,
                          .wrap = true,
                          .line_gap = pixels(4.f)};
  }
  ElementResult build(ComponentConfig config, bool in_parent = false) {
    h.begin_frame();
    Entity *into = &h.root();
    if (in_parent)
      into = &div(h.context(), mk(h.root(), 7),
                  ComponentConfig{}.with_size({pixels(240), pixels(300)}))
                  .ent();
    auto result = segmented_control(
        h.context(), mk(*into, 0), labels, selected,
        config.with_font_size(pixels(20.f))
            .with_debug_name("segmented_control"));
    h.layout_only();
    control = &result.ent();
    return result;
  }
  ComponentConfig pinned(float width = 240.f) {
    return ComponentConfig{}
        .with_size({pixels(width), pixels(40)})
        .with_segmented_style(hugged());
  }
  Entity *named(const std::string &name) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e.get();
    return nullptr;
  }
  Entity *segment(size_t i) {
    return named(fmt::format("segmented_control_segment_{}", i));
  }
  RectangleType rect(Entity *e) { return e->get<UIComponent>().rect(); }
};
} // namespace

TEST(hugged_segments_are_their_labels) {
  Fixture f;
  f.build(ComponentConfig{}
              .with_size({children(), pixels(40)})
              .with_segmented_style(SegmentedStyle{
                  .sizing = SegmentedSizing::Hug, .segment_padding = 10.f}));
  // 10px a character and 10 each side.
  CHECK_APPROX(f.rect(f.segment(0)).width, 70.f);
  CHECK_APPROX(f.rect(f.segment(1)).width, 80.f);
  CHECK_APPROX(f.rect(f.segment(4)).width, 60.f);
  CHECK_APPROX(f.rect(f.control).width, 70.f + 80 * 3 + 60 * 2 + 6.f);
}

TEST(a_narrow_pane_wraps_with_a_track_per_line) {
  Fixture f;
  f.selected = 4;
  f.build(f.pinned());
  Entity *line0 = f.named("segmented_control_line_0");
  Entity *line1 = f.named("segmented_control_line_1");
  CHECK(line0 && line1 && !f.named("segmented_control_line_2"));
  if (!line0 || !line1) return;
  // 234px of capacity: Space+Folder+Status is 230, the rest is 200.
  CHECK_APPROX(f.rect(line0).width, 236.f);
  CHECK_APPROX(f.rect(line1).width, 206.f);
  CHECK_APPROX(f.rect(f.segment(2)).y, f.rect(f.segment(0)).y);
  CHECK(f.rect(f.segment(3)).y > f.rect(f.segment(0)).y + 30.f);
  for (size_t i = 0; i < 6; ++i) {
    const RectangleType line = f.rect(i < 3 ? line0 : line1);
    const RectangleType seg = f.rect(f.segment(i));
    CHECK(seg.x >= line.x - 0.5f && seg.y >= line.y - 0.5f);
    CHECK(seg.x + seg.width <= line.x + line.width + 0.5f);
    CHECK(seg.y + seg.height <= line.y + line.height + 0.5f);
  }
  CHECK_APPROX(f.rect(f.control).height, 84.f); // two 40px tracks and a gap
  // The selection is on the second line and still the accessible value.
  CHECK(f.control->get<HasAccessibility>().value == "Node");
}

TEST(colours_and_a_styled_equal_control) {
  Fixture f;
  f.selected = 1;
  f.build(ComponentConfig{}
              .with_size({pixels(600), pixels(40)})
              .with_segmented_style(SegmentedStyle{
                  .track = Color{10, 20, 30, 255},
                  .selection = Color{200, 210, 220, 255},
                  .selected_text = Color{1, 2, 3, 255},
                  .unselected_text = Color{90, 90, 90, 255}}));
  // Equal and filling the root, as an unstyled control does.
  CHECK_APPROX(f.rect(f.segment(0)).width, f.rect(f.segment(4)).width);
  CHECK(f.rect(f.segment(5)).x + f.rect(f.segment(5)).width >
        f.rect(f.control).x + f.rect(f.control).width - 8.f);
  CHECK(f.control->get<HasColor>().color().r == 10);
  CHECK(f.segment(1)->get<HasColor>().color().r == 200);
  CHECK(f.segment(1)->get<HasLabel>().explicit_text_color->r == 1);
  CHECK(f.segment(0)->get<HasLabel>().explicit_text_color->r == 90);
  CHECK(f.segment(0)->get<HasColor>().color().a == 0);
}

TEST(percent_width_packs_from_the_second_frame) {
  Fixture f;
  ComponentConfig config = ComponentConfig{}
                               .with_size({percent(1.f), pixels(40)})
                               .with_segmented_style(Fixture::hugged());
  f.build(config, true);
  // Nothing to pack against yet: one line, and layout resolves the width.
  CHECK(f.named("segmented_control_line_0"));
  CHECK(!f.named("segmented_control_line_1"));
  const EntityID before = f.segment(5)->id;
  f.build(config, true);
  CHECK(f.named("segmented_control_line_1") != nullptr);
  CHECK_APPROX(f.rect(f.named("segmented_control_line_0")).width, 236.f);
  // A segment that moved to another line is the same entity.
  CHECK(f.segment(5)->id == before);
}

TEST(an_oversize_label_ellipsizes_on_its_own_line) {
  ImmTestHarness h;
  std::array<std::string_view, 3> labels{"A",
                                         "AnExtremelyLongSegmentLabelHere",
                                         "B"};
  size_t selected = 0;
  h.begin_frame();
  segmented_control(h.context(), mk(h.root(), 0), labels, selected,
                    ComponentConfig{}
                        .with_size({pixels(160), pixels(40)})
                        .with_font_size(pixels(20.f))
                        .with_segmented_style(Fixture::hugged()));
  h.layout_only();
  UIComponent *big = h.find("segmented_control_segment_1");
  CHECK(big != nullptr);
  if (big)
    CHECK(big->rect().width <= 160.f);
  CHECK(h.find("segmented_control_line_2") != nullptr);
}

TEST(arrows_walk_the_lines_and_skip_disabled_segments) {
  Fixture f;
  f.selected = 2;
  ComponentConfig config = f.pinned();
  config.segmented_style->disabled_segments = {3};
  f.build(config);
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      f.h.context_entity());
  f.h.context().set_focus(f.control->id, FocusSource::Explicit);
  HandleTrayNavigation<ui_test::TestInputAction> nav;
  nav.once(0.f);
  // Stops are inside lines, and the axis is still left/right.
  f.h.context().last_action = ui_test::TestInputAction::WidgetRight;
  nav.for_each_with(*f.control, f.control->get<UIComponent>(),
                    f.control->get<HasTray>(), 0.016f);
  CHECK(f.control->get<HasTray>().navigable_children.size() == 5);
  CHECK(f.build(config));
  CHECK(f.selected == 4); // across the line boundary, past disabled Origin
  // The ring counts navigable children: Node is the fourth of five.
  CHECK(f.control->get<HasTray>().selection_index == 3);
  f.h.context().last_action = ui_test::TestInputAction::WidgetRight;
  nav.for_each_with(*f.control, f.control->get<UIComponent>(),
                    f.control->get<HasTray>(), 0.016f);
  ComputeVisualFocusId<ui_test::TestInputAction> derive;
  derive.for_each_with(f.h.context_entity(), f.h.context(), 0.f);
  CHECK(f.h.context().visual_focus_id == f.segment(5)->id);
  CHECK(f.build(config));
  CHECK(f.selected == 5);
  // Up and down do nothing to a control that reads left to right.
  f.control->get<HasTray>().navigation_delta = 0;
  f.h.context().last_action = ui_test::TestInputAction::WidgetDown;
  nav.for_each_with(*f.control, f.control->get<UIComponent>(),
                    f.control->get<HasTray>(), 0.016f);
  CHECK(f.control->get<HasTray>().navigation_delta == 0);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(disabled_segments_are_not_stops_and_do_not_click) {
  Fixture f;
  f.selected = 3; // disabled below, and left alone on build
  ComponentConfig config = f.pinned();
  config.segmented_style->disabled_segments = {3};
  f.build(config);
  CHECK(f.selected == 3);
  CHECK(f.segment(3)->has<IsDisabled>());
  // A click set directly, the way a test or a script would.
  f.segment(3)->get<HasClickListener>().down = true;
  f.selected = 0;
  f.build(config);
  CHECK(f.selected == 0);
  f.segment(3)->get<HasClickListener>().down = false;
  // Key repeat accumulates: three steps from Space, skipping Origin.
  f.control->get<HasTray>().navigation_delta = 3;
  f.build(config);
  CHECK(f.selected == 4);
  f.control->get<HasTray>().navigation_delta = -2;
  f.build(config);
  CHECK(f.selected == 1);

  Fixture all;
  ComponentConfig none = all.pinned();
  none.segmented_style->disabled_segments = {0, 1, 2, 3, 4, 5};
  all.build(none);
  CHECK(all.control->has<SkipWhenTabbing>());
  all.control->get<HasTray>().navigation_delta = 1;
  all.build(none);
  CHECK(all.selected == 0);
}

TEST(adaptive_zoom_scales_once) {
  Fixture f;
  f.h.context().theme.ui_scale = 2.f;
  f.h.begin_frame();
  auto result = segmented_control(
      f.h.context(), mk(f.h.root(), 0), f.labels, f.selected,
      ComponentConfig{}
          .with_size({pixels(240), pixels(40)})
          .with_font_size(pixels(20.f))
          .with_scaling_mode(ScalingMode::Adaptive)
          .with_segmented_style(Fixture::hugged()));
  f.control = &result.ent();
  f.h.layout_only(false, {800, 600}, 2.f);
  // Twice the 70px segment, not four times it, and the same packing.
  CHECK_APPROX(f.rect(f.segment(0)).width, 140.f);
  CHECK(f.named("segmented_control_line_1") != nullptr);
  CHECK(!f.named("segmented_control_line_2"));
}

int main() { return ui_test::run_registered_tests("segmented style"); }
