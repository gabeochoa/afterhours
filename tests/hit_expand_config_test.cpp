// HasHitExpand existed, hit_rect and point_in_hit_rect both honoured it, and
// no config could ask for it. That matters because design controls are
// presets that return a ComponentConfig -- that is the whole point of them,
// and how hover, press and disabled states stay in one place. A small action
// button draws 20pt tall and needs a 24pt target, and the preset could not
// say so, so every caller had to build the button, keep the result, add the
// component, and remember again at the next call site. A caller who forgets
// gets a button that looks right and is hard to hit, which no capture shows.
//
// So these read the hit box, not the pixels.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
// The preset from the gap: 20pt drawn, 24pt of target.
ComponentConfig small_action() {
  return ComponentConfig{}
      .with_size({pixels(48), pixels(20)})
      .with_absolute_position(100, 100)
      .with_skip_grid_snap(true)
      .with_hit_expand(0.f, 2.f);
}

bool hits(Entity &e, float x, float y) {
  return ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                   input::MousePosition{x, y});
}
} // namespace

TEST(a_preset_gives_a_20pt_button_a_24pt_target) {
  ImmTestHarness h;
  auto box = button(h.context(), mk(h.root(), 0), small_action());
  h.layout_only();

  CHECK(box.ent().has<HasHitExpand>());
  CHECK_APPROX(box.ent().get<UIComponent>().rect().height, 20.f);
  const RectangleType hit =
      ui::detail::hit_rect(box.ent(), box.ent().get<UIComponent>());
  CHECK_APPROX(hit.y, 98.f);
  CHECK_APPROX(hit.height, 24.f);
  CHECK_APPROX(hit.x, 100.f);
  CHECK_APPROX(hit.width, 48.f);

  CHECK(hits(box.ent(), 124, 99));  // above the drawn button, inside target
  CHECK(hits(box.ent(), 124, 121)); // and below it
  CHECK(!hits(box.ent(), 124, 97));
  CHECK(!hits(box.ent(), 124, 123));
  CHECK(!hits(box.ent(), 99, 110)); // no horizontal padding was asked for
}

TEST(no_expansion_asked_for_is_no_component) {
  ImmTestHarness h;
  auto box = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(48), pixels(20)})
                        .with_absolute_position(100, 100)
                        .with_skip_grid_snap(true));
  h.layout_only();
  CHECK(!box.ent().has<HasHitExpand>());
  CHECK(!hits(box.ent(), 124, 99));
}

// Entities are reused every frame. One that stops asking has to stop being
// bigger, or last frame's target outlives the preset that wanted it.
TEST(a_reused_entity_loses_the_expansion_it_stops_asking_for) {
  ImmTestHarness h;
  // One call site, because that is what mk keys reuse on.
  const auto build = [&](bool expand) {
    ComponentConfig config = ComponentConfig{}
                                 .with_size({pixels(48), pixels(20)})
                                 .with_absolute_position(100, 100)
                                 .with_skip_grid_snap(true);
    if (expand)
      config.with_hit_expand(0.f, 2.f);
    return button(h.context(), mk(h.root(), 0), config);
  };
  auto first = build(true);
  h.layout_only();
  CHECK(first.ent().has<HasHitExpand>());

  h.begin_frame();
  auto again = build(false);
  h.layout_only();
  CHECK(again.ent().id == first.ent().id);
  CHECK(!again.ent().has<HasHitExpand>());
  CHECK(!hits(again.ent(), 124, 99));
}

TEST(overrides_and_inheritance_carry_it_and_zero_wins_back) {
  const ComponentConfig preset = small_action();

  ComponentConfig merged;
  merged.apply_overrides_from(preset);
  CHECK(merged.hit_expand.has_value());
  CHECK_APPROX(merged.hit_expand->y, 2.f);

  // An override that says nothing about the target does not clear it.
  ComponentConfig kept = preset;
  kept.apply_overrides_from(ComponentConfig{}.with_label("Save"));
  CHECK(kept.hit_expand.has_value() && kept.hit_expand->y == 2.f);

  // One that says zero does, which is why unset and zero are different.
  ComponentConfig flattened = preset;
  flattened.apply_overrides_from(ComponentConfig{}.with_hit_expand(0.f, 0.f));
  CHECK(flattened.hit_expand.has_value());
  CHECK_APPROX(flattened.hit_expand->x, 0.f);
  CHECK_APPROX(flattened.hit_expand->y, 0.f);

  const ComponentConfig child = ComponentConfig::inherit_from(preset, "row");
  CHECK(child.hit_expand.has_value());
  CHECK_APPROX(child.hit_expand->y, 2.f);
  CHECK(!ComponentConfig::inherit_from(ComponentConfig{}).hit_expand);
}

// divider was the library's only caller, adding the component by hand after
// building its div. It still derives a target from the theme, and a caller
// who said what the target is now outranks that.
TEST(divider_keeps_a_callers_expansion) {
  ImmTestHarness h;
  const ComponentConfig bar =
      ComponentConfig{}.with_size({pixels(4), pixels(100)});
  auto asked = divider(h.context(), mk(h.root(), 0), Axis::X,
                       ComponentConfig{bar}.with_hit_expand(9.f, 1.f));
  auto derived = divider(h.context(), mk(h.root(), 1), Axis::X, bar);
  h.layout_only();
  CHECK(asked.ent().has<HasHitExpand>());
  CHECK_APPROX(asked.ent().get<HasHitExpand>().pad_x, 9.f);
  CHECK_APPROX(asked.ent().get<HasHitExpand>().pad_y, 1.f);
  CHECK(derived.ent().has<HasHitExpand>());
  CHECK(derived.ent().get<HasHitExpand>().pad_x > 0.f);
}

int main() { return ui_test::run_registered_tests("hit expand config"); }
