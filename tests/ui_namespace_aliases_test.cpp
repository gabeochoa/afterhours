// Compile is most of the test: ui:: spellings, then both namespaces open.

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

static_assert(std::is_same_v<ui::ComponentConfig, ui::imm::ComponentConfig>);
static_assert(std::is_same_v<ui::SliderHandleValueLabelPosition,
                             ui::imm::SliderHandleValueLabelPosition>);
static_assert(std::is_same_v<ui::ButtonVariant, ui::imm::ButtonVariant>);
static_assert(std::is_same_v<ui::AlertLevel, ui::imm::AlertLevel>);

int main() {
  printf("=== ui namespace aliases ===\n\n");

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

  // Same entity, so unqualified names must not be ambiguous.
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
