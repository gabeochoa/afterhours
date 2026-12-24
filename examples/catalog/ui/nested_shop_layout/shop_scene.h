#pragma once

// Shared by example and test; include the UI umbrella or harness first.
#include <array>
#include <string>

namespace nested_shop_layout {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// Each side resolves against its own axis, so x wants w1280 and y h720.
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

  // Definite on both axes, which is what makes percent and expand mean anything.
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

  // Absolute children don't contribute to flow or to a children() parent.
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

  // Expand takes what's left, so the footer stays on the panel's bottom.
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
    // mk() takes the index, or one call site would hand back one entity five times.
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

  // children() tall, so a taller checkout shortens the column instead.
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
