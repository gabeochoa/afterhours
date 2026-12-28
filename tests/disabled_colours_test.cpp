// Hanabi gap #663: disabled was a meaning and a paint, coupled. A button
// that took the reference's 35% fill and 55% label lost another half in the
// library, so the app stopped telling the library it was disabled and
// refused the press itself -- focusable, hoverable and announced as live.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
int painted(const std::vector<DrawCall> &calls, Color color,
            const std::string &op = "") {
  int n = 0;
  for (const auto &c : calls)
    if (same(c.color, color) && (op.empty() || c.op == op))
      ++n;
  return n;
}
const Color kFill{70, 140, 255, 255};
const Color kDisabledFill{70, 140, 255, 89};   // the filed 35%
const Color kDisabledInk{255, 255, 255, 140}; // and 55%

void token_button(bool batched, bool disabled) {
  ImmTestHarness h;
  h.begin_frame();
  auto b = button(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(180), pixels(40)})
                      .with_absolute_position(20, 20)
                      .with_skip_grid_snap(true)
                      .with_label("Send")
                      .with_custom_background(kFill)
                      .with_custom_text_color(Color{255, 255, 255, 255})
                      .with_disabled(disabled)
                      .with_disabled_background(kDisabledFill)
                      .with_disabled_text_color(kDisabledInk));
  CHECK(b.ent().has<IsDisabled>() == disabled);
  const auto &calls = batched ? h.render_batched() : h.render();
  if (disabled) {
    // Exactly as filed: no variant, no darkening on top.
    CHECK(painted(calls, kDisabledFill) >= 1);
    CHECK(painted(calls, kDisabledInk, "text") >= 1);
    CHECK(painted(calls, kFill) == 0);
  } else {
    CHECK(painted(calls, kFill) >= 1);
    CHECK(painted(calls, kDisabledFill) == 0);
    CHECK(painted(calls, kDisabledInk) == 0);
  }
}
} // namespace

TEST(token_disabled_immediate) { token_button(false, true); }
TEST(token_disabled_batched) { token_button(true, true); }
TEST(the_same_config_enabled) { token_button(true, false); }

TEST(the_theme_look_is_still_the_default_and_applied_once) {
  ImmTestHarness h;
  h.begin_frame();
  const Theme theme = h.context().theme;
  auto custom = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(180), pixels(40)})
                        .with_label("Custom")
                        .with_custom_background(kFill)
                        .with_custom_text_color(Color{200, 200, 200, 255})
                        .with_disabled(true));
  auto usage = div(h.context(), mk(h.root(), 1),
                   ComponentConfig{}
                       .with_size({pixels(180), pixels(40)})
                       .with_label("Usage")
                       .with_background(Theme::Usage::Primary)
                       .with_text_color(Theme::Usage::Font)
                       .with_disabled(true));
  CHECK(same(custom.ent().get<HasColor>().color(),
             theme.disabled_variant(kFill)));
  CHECK(same(afterhours::ui::detail::resolve_label_color(custom.ent().get<HasLabel>(), theme),
             colors::darken(Color{200, 200, 200, 255}, 0.5f)));
  // A usage-coloured label used to arrive already through disabled_variant
  // and then be darkened: twice, where a custom one was dimmed once.
  CHECK(same(usage.ent().get<HasLabel>().explicit_text_color.value(),
             theme.font));
  CHECK(same(afterhours::ui::detail::resolve_label_color(usage.ent().get<HasLabel>(), theme),
             theme.disabled_text_variant(theme.font)));
  // And the number is the theme's now.
  Theme gentle = theme;
  gentle.disabled_text_darken = 0.8f;
  CHECK(same(afterhours::ui::detail::resolve_label_color(custom.ent().get<HasLabel>(), gentle),
             colors::darken(Color{200, 200, 200, 255}, 0.8f)));
}

TEST(spans_and_gradients_stop_looking_live) {
  ImmTestHarness h;
  h.begin_frame();
  auto styled = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(220), pixels(40)})
          .with_styled_label({TextSpan{"Delete ", Color{240, 80, 80, 255}},
                              TextSpan{"thread", Color{240, 240, 240, 255}}})
          .with_disabled(true));
  const auto &spans = styled.ent().get<HasLabel>().spans;
  CHECK(spans.size() == 2);
  if (spans.size() == 2) {
    CHECK(spans[0].color.r == 120);
    CHECK(spans[1].color.r == 120);
  }
  auto token = div(
      h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(220), pixels(40)})
          .with_styled_label({TextSpan{"Delete", Color{240, 80, 80, 255}}})
          .with_disabled(true)
          .with_disabled_text_color(kDisabledInk));
  CHECK(same(token.ent().get<HasLabel>().spans[0].color, kDisabledInk));

  // A gradient ignored disabled outright; a stated background replaces it.
  ImmTestHarness g;
  g.begin_frame();
  div(g.context(), mk(g.root(), 0),
      ComponentConfig{}
          .with_size({pixels(180), pixels(40)})
          .with_absolute_position(10, 10)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255})
          .with_disabled(true));
  auto flat = div(g.context(), mk(g.root(), 1),
                  ComponentConfig{}
                      .with_size({pixels(180), pixels(40)})
                      .with_absolute_position(10, 80)
                      .with_gradient(Color{255, 0, 0, 255},
                                     Color{0, 0, 255, 255})
                      .with_disabled(true)
                      .with_disabled_background(kDisabledFill));
  CHECK(!flat.ent().has<HasGradient>());
  const Theme theme = g.context().theme;
  const auto &calls = g.render_batched();
  CHECK(painted(calls, Color{255, 0, 0, 255}) == 0);
  CHECK(painted(calls, theme.disabled_variant(Color{255, 0, 0, 255})) >= 1);
  CHECK(painted(calls, kDisabledFill) >= 1);
}

TEST(overrides_and_composites_carry_the_ink) {
  ComponentConfig merged = ComponentConfig{}.apply_overrides(
      ComponentConfig{}
          .with_disabled_background(kDisabledFill)
          .with_disabled_text_color(kDisabledInk));
  CHECK(merged.disabled_background &&
        same(*merged.disabled_background, kDisabledFill));
  CHECK(merged.disabled_text_color &&
        same(*merged.disabled_text_color, kDisabledInk));
  ComponentConfig child = ComponentConfig::inherit_from(
      ComponentConfig{}
          .with_disabled_background(kDisabledFill)
          .with_disabled_text_color(kDisabledInk),
      "child");
  CHECK(child.disabled_text_color.has_value());
  CHECK(!child.disabled_background.has_value());
  // resolve_background_color agrees with the live path.
  Theme theme;
  CHECK(same(ComponentConfig{}
                 .with_custom_background(kFill)
                 .with_disabled(true)
                 .with_disabled_background(kDisabledFill)
                 .resolve_background_color(theme),
             kDisabledFill));
}

int main() { return ui_test::run_registered_tests("disabled colours"); }
