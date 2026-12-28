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
  // Counts above this draw as "<max_count>+". The accessible name always
  // carries the real count: a cap is a width decision, not information.
  int max_count = 99;
  bool show_zero = false;
  // A count-less mark for "something is new here". The count argument still
  // decides visibility, so dot badges hide at zero the same way.
  bool dot = false;
  // Anchored badges straddle a corner of their parent and paint above it.
  // Unanchored ones are ordinary flow children, for a count at the end of a
  // row.
  bool anchored = true;
  AbsoluteAnchor corner = AbsoluteAnchor::TrailingTop;
  // How far the badge hangs past the corner it straddles, in pixels.
  // Negative tucks it inside the parent instead.
  float overlap = 6.f;
};

// What a badge with this count says, before any styling. Free so a consumer
// can measure or assert on the same string the widget draws.
inline std::string badge_text(int count, int max_count = 99) {
  const int cap = std::max(1, max_count);
  if (count > cap)
    return fmt::format("{}+", cap);
  return fmt::format("{}", std::max(0, count));
}

/// A notification badge: a pill with a capped count, straddling a corner of
/// whatever contains it.
///
/// ```cpp
/// auto bell = button(ctx, mk(bar), bell_config);
/// badge(ctx, mk(bell.ent()), unread);
/// badge(ctx, mk(row.ent()), 140, {}, {.max_count = 9}); // "9+"
/// ```
///
/// Zero (and anything under it) hides the badge rather than drawing a "0",
/// unless `show_zero` says otherwise; the entity still exists, so identity
/// does not change as counts come and go, and the result reads false while
/// hidden. A badge takes no pointer input and no tab stop -- it sits on top
/// of a control, and the control is what the person is aiming at. Everything
/// visual is the caller's to override through `config`; the defaults are the
/// theme's Error colour, an 18px pill that grows with the count, and a 10px
/// dot.
inline ElementResult badge(HasUIContext auto &ctx, EntityParent ep_pair,
                           int count, ComponentConfig config = ComponentConfig(),
                           BadgeOptions options = BadgeOptions{}) {
  static constexpr float BADGE_HEIGHT = 18.f;
  static constexpr float DOT_SIZE = 10.f;
  static constexpr float BADGE_PAD_X = 6.f;

  const bool visible = count > 0 || (count == 0 && options.show_zero);

  if (!options.dot)
    config.with_label(badge_text(count, options.max_count));
  // A count is user data, not copy: pseudo-localization must not double it.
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
  // Leaf text spacing is text_inset, not padding, and autolayout charges it
  // when sizing the pill to its count.
  if (!options.dot && !config.text_inset.has_value())
    config.with_text_inset(BADGE_PAD_X, 0.f);
  if (config.font_size_is_default)
    config.with_font_size(pixels(11.f));
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_background(Theme::Usage::Error);
  if (!config.has_any_rounded_corners())
    config.with_rounded_corners(std::bitset<4>(0b1111));
  // A pill is half the height, in pixels: a roundness fraction would change
  // the corner as the count widened the badge.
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
    // Above the parent, then anchored: with_overlay sets the relative layer,
    // and the anchor's offsets are insets from the named corner, so hanging
    // past it is a negative inset on both axes.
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
