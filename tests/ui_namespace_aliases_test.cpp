// ui_namespace_aliases_test.cpp
// ui::ComponentConfig should work.
//
// Layout and theme types live in afterhours::ui while ComponentConfig and
// the widget option enums live in afterhours::ui::imm, so writing the
// obvious spelling for one half of a call and the other half in the same
// expression didn't compile. Mailboy filed it after hitting exactly that.
//
// Two halves here, and the compile is most of the test: the ui:: spellings
// on their own, and then the same names unqualified with both namespaces
// open, which is how most of this repo's own tests write UI. An alias that
// made the second half ambiguous would be worse than no alias.

#ifndef AFTER_HOURS_USE_NONE
#define AFTER_HOURS_USE_NONE 1
#endif
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>
#include <afterhours/ah.h>

#include <cstdio>
#include <type_traits>

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

namespace ui = afterhours::ui;

// Aliases, not copies: one type with two spellings, so a config built
// through ui:: is the config an imm:: widget takes.
static_assert(std::is_same_v<ui::ComponentConfig, ui::imm::ComponentConfig>);
static_assert(std::is_same_v<ui::SliderHandleValueLabelPosition,
                             ui::imm::SliderHandleValueLabelPosition>);
static_assert(std::is_same_v<ui::ButtonVariant, ui::imm::ButtonVariant>);
static_assert(std::is_same_v<ui::AlertLevel, ui::imm::AlertLevel>);

int main() {
  printf("=== ui namespace aliases ===\n\n");

  // The call mailboy couldn't write, in ui:: spellings only. The argument
  // types matter as much as the config: aliasing ComponentConfig alone
  // would have left with_slider_style and with_rounded_corners asking for
  // imm:: types.
  ui::ComponentConfig config =
      ui::ComponentConfig{}
          .with_size({ui::pixels(200), ui::pixels(40)})
          .with_padding(ui::Padding::all(ui::pixels(8)))
          .with_flex_direction(ui::FlexDirection::Row)
          .with_align_items(ui::AlignItems::Center)
          .with_button_variant(ui::ButtonVariant::Outline)
          .with_icon_position(ui::IconPosition::Right)
          .with_slider_style(ui::SliderStyle{})
          .with_rounded_corners(ui::RoundedCorners{}.sharp(
              ui::CornerPosition::TOP_LEFT));
  CHECK(config.button_variant == ui::ButtonVariant::Outline);
  CHECK(config.icon_position == ui::IconPosition::Right);
  CHECK(config.flex_direction == ui::FlexDirection::Row);

  ui::ComponentConfigBuilder builder;
  ui::TextureConfig texture;
  ui::CornerState corner = ui::CornerState::ROUND;
  (void)builder;
  (void)texture;
  CHECK(corner == ui::CornerState::ROUND);

  // Every widget option enum that only lived in imm::.
  CHECK(ui::SliderHandleValueLabelPosition::OnHandle !=
        ui::SliderHandleValueLabelPosition::None);
  CHECK(ui::ComponentType::Slider != ui::ComponentType::Button);
  CHECK(ui::AlertLevel::Warning != ui::AlertLevel::Info);
  CHECK(ui::SeparatorOrientation::Vertical !=
        ui::SeparatorOrientation::Horizontal);
  CHECK(ui::ProgressBarLabelStyle::Fraction != ui::ProgressBarLabelStyle::None);
  CHECK(ui::DecorativeFrameStyle::Simple != ui::DecorativeFrameStyle::Inset);
  CHECK(ui::BorderWeight::Thin != ui::BorderWeight::None);
  CHECK(ui::MenuMark::Check != ui::MenuMark::None);
  CHECK(ui::SettingRowControlType::Toggle !=
        ui::SettingRowControlType::Display);

  // Both namespaces open, names unqualified. A using-declaration names the
  // same entity rather than introducing a second one, so this shouldn't be
  // ambiguous -- but that's the kind of thing worth compiling rather than
  // reasoning about, because 150-odd test files here do it.
  {
    using namespace afterhours::ui;
    using namespace afterhours::ui::imm;
    ComponentConfig both =
        ComponentConfig{}.with_button_variant(ButtonVariant::Ghost).with_size(
            {pixels(10), pixels(10)});
    CHECK(both.button_variant == ButtonVariant::Ghost);
    CHECK(SliderHandleValueLabelPosition::WithLabel !=
          SliderHandleValueLabelPosition::None);
    CHECK(AlertLevel::Error != AlertLevel::Success);
    RoundedCorners corners;
    SliderStyle style;
    (void)corners;
    (void)style;
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
