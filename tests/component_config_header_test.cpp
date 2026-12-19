// Component config and styling defaults name layout types, components, and
// inline text objects. Neither names the layout solver, so this TU uses
// both without autolayout.h anywhere in its closure.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/plugins/ui/component_config.h>

#include <cstdio>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

int main() {
  ComponentConfig config;
  config.with_size(ComponentSize{pixels(240), pixels(48)})
      .with_margin(Spacing::md)
      .with_padding(Spacing::sm)
      .with_debug_name("config_only")
      .with_rich_label("Click the [icon:coin]");

  CHECK(config.debug_name == "config_only");
  CHECK(config.rich_label);
  CHECK(config.label == "Click the [icon:coin]");
  CHECK(!config.size.is_default);

  // The new inline-object code rides in component_config.h, so prove the
  // cut kept it rather than only the older layout types.
  register_inline_object("icon:coin", InlineObjectEntry{1.f, "coin", {}, {}});
  const auto spans = parse_inline_text(config.label, {});
  CHECK(spans.size() == 2);
  CHECK(spans[1].object && spans[1].object->key == "icon:coin");
  CHECK(inline_alt_text(spans) == "Click the coin");

  UIStylingDefaults &defaults = UIStylingDefaults::get();
  defaults.set_scaling_mode(ScalingMode::Adaptive);
  CHECK(DefaultSpacing::is_adaptive());
  CHECK(spacing_to_size(Spacing::md).value == 24.f);
  defaults.set_scaling_mode(ScalingMode::Proportional);
  CHECK(!DefaultSpacing::is_adaptive());

  // Names autolayout.h used to re-export still arrive with the config.
  text_selection::Selection selection;
  CHECK(!selection.has_selection());
  CHECK(UIComponent::DEFAULT_FONT != nullptr);
  (void)UICollectionHolder::get();

  std::printf("component_config_header_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
