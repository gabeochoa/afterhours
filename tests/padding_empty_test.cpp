#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
constexpr bool close(float a, float b) { return std::abs(a - b) < .01f; }
constexpr bool resolves_to_zero(const Size &s) {
  return s.dim == Dim::None || close(resolve_to_pixels(s, 720.f), 0.f);
}
} // namespace

TEST(explicit_empty_padding_beats_registered_default) {
  auto &defaults = UIStylingDefaults::get();
  const auto saved = defaults.component_configs;
  defaults.set_component_config(ComponentType::Button,
                                ComponentConfig{}.with_padding(
                                    Padding::all(pixels(24.f))));
  const auto merged = defaults.merge_with_defaults(
      ComponentType::Button, ComponentConfig{}.with_padding(Padding{}));
  defaults.component_configs = saved;
  CHECK(resolves_to_zero(merged.padding.top));
  CHECK(resolves_to_zero(merged.padding.left));
  CHECK(resolves_to_zero(merged.padding.bottom));
  CHECK(resolves_to_zero(merged.padding.right));
}

TEST(explicit_zero_padding_beats_registered_default) {
  auto &defaults = UIStylingDefaults::get();
  const auto saved = defaults.component_configs;
  defaults.set_component_config(ComponentType::Button,
                                ComponentConfig{}.with_padding(
                                    Padding::all(pixels(24.f))));
  const auto merged = defaults.merge_with_defaults(
      ComponentType::Button,
      ComponentConfig{}.with_padding(Padding::all(pixels(0.f))));
  defaults.component_configs = saved;
  CHECK(resolves_to_zero(merged.padding.top));
  CHECK(resolves_to_zero(merged.padding.left));
}

TEST(explicit_padding_value_replaces_registered_default) {
  auto &defaults = UIStylingDefaults::get();
  const auto saved = defaults.component_configs;
  defaults.set_component_config(ComponentType::Button,
                                ComponentConfig{}.with_padding(
                                    Padding::all(pixels(24.f))));
  const auto merged = defaults.merge_with_defaults(
      ComponentType::Button,
      ComponentConfig{}.with_padding(Padding::all(pixels(8.f))));
  defaults.component_configs = saved;
  CHECK(close(resolve_to_pixels(merged.padding.top, 720.f), 8.f));
  CHECK(close(resolve_to_pixels(merged.padding.left, 720.f), 8.f));
}

TEST(unset_padding_keeps_registered_default) {
  auto &defaults = UIStylingDefaults::get();
  const auto saved = defaults.component_configs;
  defaults.set_component_config(ComponentType::Button,
                                ComponentConfig{}.with_padding(
                                    Padding::all(pixels(24.f))));
  const auto merged =
      defaults.merge_with_defaults(ComponentType::Button, ComponentConfig{});
  defaults.component_configs = saved;
  CHECK(close(resolve_to_pixels(merged.padding.top, 720.f), 24.f));
  CHECK(close(resolve_to_pixels(merged.padding.left, 720.f), 24.f));
}

TEST(explicit_empty_padding_overrides_base_via_apply_overrides) {
  const ComponentConfig base =
      ComponentConfig{}.with_padding(Padding::all(pixels(24.f)));
  const ComponentConfig merged =
      base.apply_overrides(ComponentConfig{}.with_padding(Padding{}));
  CHECK(resolves_to_zero(merged.padding.top));
  CHECK(merged.padding.top.dim == Dim::None);
}

TEST(unset_override_keeps_base_padding) {
  const ComponentConfig base =
      ComponentConfig{}.with_padding(Padding::all(pixels(24.f)));
  const ComponentConfig merged = base.apply_overrides(ComponentConfig{});
  CHECK(close(resolve_to_pixels(merged.padding.top, 720.f), 24.f));
}

TEST(unset_button_gets_no_padding) {
  // Both scaling modes, because the old default was a different animal in
  // each: 16 logical pixels in Adaptive, a fraction of the screen height in
  // Proportional, so the same button changed size when the window did.
  for (const auto mode : {ScalingMode::Proportional, ScalingMode::Adaptive}) {
    auto &defaults = UIStylingDefaults::get();
    const auto saved = defaults.scaling_mode;
    defaults.scaling_mode = mode;
    ImmTestHarness h;
    h.begin_frame();
    ComponentConfig config;
    afterhours::ui::imm::detail::overwrite_defaults(h.context(), config, ComponentType::Button);
    defaults.scaling_mode = saved;
    CHECK(config.padding.top.dim == Dim::None);
    CHECK(config.padding.left.dim == Dim::None);
    CHECK(!config.padding_is_default);
    CHECK(!config.padding_explicitly_set);
  }
}

TEST(registered_button_padding_still_applies) {
  // The design-system spelling: an app that wants every button padded says
  // it once, and that still reaches a button that said nothing.
  auto &defaults = UIStylingDefaults::get();
  const auto saved = defaults.component_configs;
  defaults.set_component_config(ComponentType::Button,
                                ComponentConfig{}.with_padding(
                                    Padding::all(pixels(24.f))));
  ImmTestHarness h;
  h.begin_frame();
  ComponentConfig config;
  afterhours::ui::imm::detail::overwrite_defaults(h.context(), config, ComponentType::Button);
  defaults.component_configs = saved;
  CHECK(close(resolve_to_pixels(config.padding.top, 720.f), 24.f));
}

namespace {
// One children()-sized button laid out at a resolution, in its own harness:
// a second layout of the same entities would keep the first one's computed
// size as a floor and prove nothing about resizing.
RectangleType children_button_rect(ComponentConfig config,
                                   window_manager::Resolution res) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    config.with_label("Save changes")
                        .with_font_size(pixels(20.f))
                        .with_size(ComponentSize{children(), children()})
                        .with_debug_name("children_button"));
  h.layout_only(false, res);
  return btn.cmp().rect();
}
} // namespace

TEST(children_button_is_the_size_of_its_words_at_any_window) {
  const auto small = children_button_rect(ComponentConfig{}, {800, 600});
  const auto large = children_button_rect(ComponentConfig{}, {1920, 1080});
  printf("  children() button: %.1fx%.1f at 800x600, %.1fx%.1f at 1920x1080\n",
         small.width, small.height, large.width, large.height);
  CHECK(close(small.width, large.width));
  CHECK(close(small.height, large.height));

  // And the opt-in is the old pixels, screen fraction and all, so a caller
  // who wants them back writes one call rather than measuring anything.
  const auto padded = children_button_rect(
      ComponentConfig{}.with_padding(Spacing::sm), {800, 600});
  const float pad = 16.f / 720.f * 600.f;
  printf("  with_padding(Spacing::sm): %.1fx%.1f (pad %.2f a side)\n",
         padded.width, padded.height, pad);
  CHECK(std::abs(padded.width - (small.width + 2.f * pad)) < 1.f);
  CHECK(std::abs(padded.height - (small.height + 2.f * pad)) < 1.f);
}

TEST(fixed_button_child_sits_at_the_corner_it_was_put_in) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(160), pixels(44)})
                        .with_debug_name("fixed_button"));
  auto child = div(h.context(), mk(btn.ent(), 0),
                   ComponentConfig{}.with_size({pixels(20), pixels(20)}));
  h.layout_only();
  CHECK(close(btn.cmp().computed_padd[Axis::X], 0.f));
  CHECK(close(child.cmp().rect().x - btn.cmp().rect().x, 0.f));
  CHECK(close(child.cmp().rect().y - btn.cmp().rect().y, 0.f));
  CHECK(close(btn.cmp().rect().width, 160.f));
}

TEST(dropdown_is_the_width_it_states) {
  // The fallout in one number: the trigger is children(200), and the unasked
  // padding was added on top of the 200, so a default dropdown came out
  // 228 wide in a 640-tall window and wider still in a taller one.
  ImmTestHarness h;
  h.begin_frame();
  std::vector<std::string> options = {"Medium", "Large"};
  size_t index = 0;
  auto drop = dropdown(h.context(), mk(h.root(), 0), options, index,
                       ComponentConfig{}.with_debug_name("drop"));
  h.layout_only();
  printf("  default dropdown: %.1f wide\n", drop.cmp().rect().width);
  CHECK(std::abs(drop.cmp().rect().width - 200.f) < 1.f);
}

TEST(explicit_empty_padding_button_stays_zero) {
  ImmTestHarness h;
  h.begin_frame();
  ComponentConfig config = ComponentConfig{}.with_padding(Padding{});
  afterhours::ui::imm::detail::overwrite_defaults(h.context(), config, ComponentType::Button);
  CHECK(resolves_to_zero(config.padding.top));
  CHECK(resolves_to_zero(config.padding.left));
  CHECK(resolves_to_zero(config.padding.bottom));
  CHECK(resolves_to_zero(config.padding.right));
  CHECK(config.padding_explicitly_set);
  CHECK(!config.padding_is_default);
}

TEST(explicit_zero_padding_button_stays_zero) {
  ImmTestHarness h;
  h.begin_frame();
  ComponentConfig config =
      ComponentConfig{}.with_padding(Padding::all(pixels(0.f)));
  afterhours::ui::imm::detail::overwrite_defaults(h.context(), config, ComponentType::Button);
  CHECK(close(resolve_to_pixels(config.padding.top, 720.f), 0.f));
  CHECK(!config.padding_is_default);
}

TEST(explicit_empty_padding_on_div_computes_zero) {
  ImmTestHarness h;
  h.begin_frame();
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size({pixels(200), pixels(160)})
                     .with_padding(Padding{}));
  auto child = div(h.context(), mk(box.ent(), 0),
                   ComponentConfig{}.with_size({pixels(20), pixels(20)}));
  h.layout_only();
  for (const Axis edge : {Axis::left, Axis::right, Axis::top, Axis::bottom})
    CHECK(close(box.cmp().computed_padd[edge], 0.f));
  CHECK(close(child.cmp().rect().x - box.cmp().rect().x, 0.f));
  CHECK(close(child.cmp().rect().y - box.cmp().rect().y, 0.f));
}

TEST(unset_padding_on_div_computes_zero) {
  ImmTestHarness h;
  h.begin_frame();
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}.with_size({pixels(200), pixels(160)}));
  auto child = div(h.context(), mk(box.ent(), 0),
                   ComponentConfig{}.with_size({pixels(20), pixels(20)}));
  h.layout_only();
  for (const Axis edge : {Axis::left, Axis::right, Axis::top, Axis::bottom})
    CHECK(close(box.cmp().computed_padd[edge], 0.f));
  CHECK(close(child.cmp().rect().x - box.cmp().rect().x, 0.f));
}

int main() { return ui_test::run_registered_tests("padding empty"); }
