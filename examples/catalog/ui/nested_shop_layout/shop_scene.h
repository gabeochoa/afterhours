#pragma once

// The shop tree behind both this example and nested_shop_layout_test. The
// test includes this header rather than rebuilding a lookalike, so the rects
// it pins are the ones a reader sees on screen.
//
// Include the UI umbrella (or the test harness) before this file.

#include <array>
#include <string>

namespace nested_shop_layout {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// Padding resolves each side against its own axis, so the horizontal sides
// want w1280 and the vertical sides h720. Padding::all(h720(24)) would make
// the left inset 24/720 of the screen *width*.
inline Padding scaled_padding(float x, float y) {
  return Padding{.top = h720(y),
                 .left = w1280(x),
                 .bottom = h720(y),
                 .right = w1280(x)};
}

inline void build_shop(auto &ctx, Entity &root) {
  div(ctx, mk(root, 0),
      ComponentConfig{}
          .with_size(ComponentSize{percent(1.f), percent(1.f)})
          .with_background(Theme::Usage::Background)
          .with_corner_radius(0.f)
          .with_debug_name("shop_backdrop"));

  // The one absolute element in the tree. Its size is definite on both axes
  // (a fraction of the root), which is what lets percent and expand children
  // inside it mean anything. Children of an absolute parent need no special
  // configuration: the solver lays the subtree out as ordinary flow.
  //
  // The offset is layout position, measured from the root's content box, so
  // every descendant follows it. Don't reach for margins here; a margin
  // shifts an absolute rect without shrinking a pixel size, but a percent
  // size does subtract its own margins, and the panel would quietly stop
  // being 64% of the screen.
  auto panel = div(
      ctx, mk(root, 1),
      ComponentConfig{}
          .with_size(ComponentSize{percent(0.64f), percent(0.82f)})
          .with_absolute_position(w1280(230.f), h720(64.f))
          .with_flex_direction(FlexDirection::Column)
          .with_no_wrap()
          .with_padding(scaled_padding(24.f, 24.f))
          .with_gap(h720(12.f))
          .with_background(Theme::Usage::Surface)
          .with_border(ctx.theme.subtle_border(), 1.f)
          .with_corner_radius(16.f)
          .with_debug_name("shop_panel"));

  // percent() width: a fraction of the panel's content area, which is the
  // panel minus its padding. The title stops at 70% to leave the corner for
  // the coin badge below.
  div(ctx, mk(panel.ent(), 0),
      ComponentConfig{}
          .with_label("Ross's art shop")
          .with_size(ComponentSize{percent(0.70f), h720(42.f)})
          .with_font_size(h720(32.f))
          .with_debug_name("shop_title"));

  div(ctx, mk(panel.ent(), 1),
      ComponentConfig{}
          .with_label("Fresh supplies for the next painting")
          .with_size(ComponentSize{percent(1.f), h720(24.f)})
          .with_font_size(h720(18.f))
          .with_text_color(Theme::Usage::FontMuted)
          .with_debug_name("shop_subtitle"));

  // Absolute again, this time anchored to the trailing edge of the panel's
  // content box. It takes no part in the column: absolute children don't
  // contribute to flow stacking or to a children()-sized parent.
  div(ctx, mk(panel.ent(), 2),
      ComponentConfig{}
          .with_label("240 coins")
          .with_size(ComponentSize{w1280(132.f), h720(36.f)})
          .with_absolute_position(AbsoluteAnchor::TrailingTop, pixels(0.f),
                                  pixels(0.f))
          .with_font_size(h720(18.f))
          .with_alignment(TextAlignment::Center)
          .with_custom_background(ctx.theme.warning)
          .with_custom_text_color(ctx.theme.darkfont)
          .with_corner_radius(18.f)
          .with_debug_name("shop_coins"));

  // expand() height. The panel knows its own height, the title, subtitle and
  // footer know theirs, and this column takes everything the gaps leave
  // behind. children() here would shrink-wrap the buttons and let the footer
  // float up into the middle of the panel.
  auto items = div(
      ctx, mk(panel.ent(), 3),
      ComponentConfig{}
          .with_size(ComponentSize{percent(1.f), expand()})
          .with_flex_direction(FlexDirection::Column)
          .with_no_wrap()
          .with_padding(scaled_padding(16.f, 14.f))
          .with_gap(h720(10.f))
          .with_custom_background(ctx.theme.raised_surface())
          .with_corner_radius(12.f)
          .with_debug_name("shop_items"));

  const std::array<const char *, 5> stock = {
      "Canvas roll  ·  40 coins", "Fan brush  ·  25 coins",
      "Titanium white  ·  18 coins", "Prussian blue  ·  18 coins",
      "Wooden easel  ·  120 coins"};
  for (int i = 0; i < static_cast<int>(stock.size()); ++i) {
    // percent(1) makes each button exactly the column's content width at any
    // resolution. mk() takes the loop index, because one call site in a loop
    // would otherwise hand back the same entity five times.
    button(ctx, mk(items.ent(), i),
           ComponentConfig{}
               .with_label(stock[static_cast<size_t>(i)])
               .with_size(ComponentSize{percent(1.f), h720(62.f)})
               .with_font_size(h720(20.f))
               .with_background(i == 1 ? Theme::Usage::Primary
                                       : Theme::Usage::Secondary)
               .with_corner_radius(10.f)
               .with_debug_name("shop_item_" + std::to_string(i)));
  }

  // children() height: the row is as tall as its tallest flow child, so
  // changing the checkout button's height moves the items column rather than
  // clipping anything. Inside the row the pattern repeats at a smaller scale,
  // with the summary expanding into whatever the button doesn't take.
  auto footer = div(
      ctx, mk(panel.ent(), 4),
      ComponentConfig{}
          .with_size(ComponentSize{percent(1.f), children()})
          .with_flex_direction(FlexDirection::Row)
          .with_no_wrap()
          .with_gap(w1280(16.f))
          .with_debug_name("shop_footer"));

  div(ctx, mk(footer.ent(), 0),
      ComponentConfig{}
          .with_label("Selected: fan brush")
          .with_size(ComponentSize{expand(), h720(50.f)})
          .with_font_size(h720(19.f))
          .with_text_color(Theme::Usage::FontMuted)
          .with_debug_name("shop_summary"));

  button(ctx, mk(footer.ent(), 1),
         ComponentConfig{}
             .with_label("Check out")
             .with_size(ComponentSize{w1280(170.f), h720(50.f)})
             .with_font_size(h720(20.f))
             .with_background(Theme::Usage::Success)
             .with_corner_radius(10.f)
             .with_debug_name("shop_checkout"));
}

} // namespace nested_shop_layout
