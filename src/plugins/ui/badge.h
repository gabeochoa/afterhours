#pragma once

#include <algorithm>
#include <bitset>
#include <string>

#include "component_config.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"

namespace afterhours {
namespace ui {
namespace imm {

struct BadgeOptions {
  int max_count = 99;
  bool show_zero = false;
  bool dot = false;
  bool anchored = true;
  AbsoluteAnchor corner = AbsoluteAnchor::TrailingTop;
  float overlap = 6.f;
};

inline std::string badge_text(int count, int max_count = 99) {
  const int cap = std::max(1, max_count);
  if (count > cap)
    return fmt::format("{}+", cap);
  return fmt::format("{}", std::max(0, count));
}

inline ElementResult badge(HasUIContext auto &ctx, EntityParent ep_pair,
                           int count, ComponentConfig config = ComponentConfig(),
                           BadgeOptions options = BadgeOptions{}) {
  static constexpr float BADGE_HEIGHT = 18.f;
  static constexpr float DOT_SIZE = 10.f;
  static constexpr float BADGE_PAD_X = 6.f;

  const bool visible = count > 0 || (count == 0 && options.show_zero);

  if (!options.dot)
    config.with_label(badge_text(count, options.max_count));
  config.with_pseudo_locale_exempt();
  if (config.label_alignment == TextAlignment::None)
    config.with_alignment(TextAlignment::Center);
  config.with_no_wrap().with_skip_tabbing(true).with_ignore_pointer_events();
  config.with_align_items(AlignItems::Center)
      .with_justify_content(JustifyContent::Center);

  if (config.size.is_default) {
    if (options.dot) {
      config.with_size(
          ComponentSize{pixels(DOT_SIZE), pixels(DOT_SIZE)});
    } else {
      config.with_size(ComponentSize{children(), pixels(BADGE_HEIGHT)});
      if (config.min_width.dim == Dim::None)
        config.with_min_width(pixels(BADGE_HEIGHT));
    }
  }
  if (!options.dot && !config.text_inset.has_value())
    config.with_text_inset(BADGE_PAD_X, 0.f);
  if (config.font_size_is_default)
    config.with_font_size(pixels(11.f));
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_background(Theme::Usage::Error);
  if (!config.has_any_rounded_corners())
    config.with_rounded_corners(std::bitset<4>(0b1111));
  if (!config.corner_radius.has_value() && !config.roundness.has_value())
    config.with_corner_radius((options.dot ? DOT_SIZE : BADGE_HEIGHT) /
                              2.f);
  if (config.debug_name.empty())
    config.with_debug_name("badge");
  if (config.accessible.empty())
    config.with_accessible(
        AccessibleRole::Text,
        options.dot ? std::string("New notifications")
                    : fmt::format("{} notifications", std::max(0, count)));

  if (options.anchored) {
    config.with_overlay(1);
    config.with_absolute_position(options.corner, pixels(-options.overlap),
                                  pixels(-options.overlap));
  }
  if (!visible)
    config.with_hidden(true);

  auto result = div(ctx, ep_pair, config);
  return ElementResult(visible, result.ent(), count);
}

} // namespace imm
} // namespace ui
} // namespace afterhours
