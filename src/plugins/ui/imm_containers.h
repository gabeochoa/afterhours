#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <chrono>
#include <fstream>
#include <map>
#include <string>
#include <utility>

#include "../../ecs.h"
#include "overlay.h"
#include "../input_system.h"
#include "component_init.h"
#include "components.h"
#include "element_result.h"
#include "measure_config.h"
#include "entity_management.h"
#include "fmt/format.h"
#include "rendering.h"
#include "text_measure.h"
#include "rounded_corners.h"

#include "../../polyline.h"
#include "widget_motion.h"
#include "imm_primitives.h"
#include "imm_layout.h"
#include "imm_controls.h"

namespace afterhours {

namespace ui {

namespace imm {

template <typename Container>
ElementResult dropdown(HasUIContext auto &ctx, EntityParent ep_pair,
                       const Container &options, size_t &option_index,
                       ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  const bool empty = options.empty();
  if (empty) {
    // A resolution list in headless mode, a device list before devices: the
    // row still exists, so it renders disabled with a placeholder instead
    // of leaving a blank gap whose size the rest of the screen absorbs.
    option_index = 0;
    config.with_disabled(true);
  } else {
    detail::clamp_selection_index(option_index, options.size(), "dropdown");
  }

  HasDropdownState &dropdownState = init_state<HasDropdownState>(
      entity,
      [&](auto &hdds) {
        hdds.last_option_clicked = option_index;
        hdds.changed_since = false;
      },
      options, nullptr,
      [&](size_t opt) {
        HasDropdownState &ds = entity.get<ui::HasDropdownState>();
        if (!ds.on) {
          ds.last_option_clicked = opt;
        }
      });

  dropdownState.options.clear();
  for (const auto &option : options)
    dropdownState.options.emplace_back(option);
  if (empty) {
    dropdownState.on = false;
    dropdownState.was_open_last_frame = false;
    dropdownState.changed_since = false;
  }

  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def =
            styling_defaults.find_component_config(ComponentType::Dropdown)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize(children(default_component_size.x),
                                  pixels(default_component_size.y));
    }
  }

  std::string label_str = config.label;
  config.label = "";
  config.flex_direction = FlexDirection::Row;

  init_component(ctx, ep_pair, config, ComponentType::Dropdown);

  auto button_corners =
      config.rounded_corners.value_or(ctx.theme.rounded_corners);

  auto config_size = config.size;
  if (config_size.x_axis.dim != Dim::Children)
    config_size.x_axis = percent(1.f);

  const bool animated = config.widget_motion;
  bool has_label_child = !label_str.empty();
  ComponentSize label_size = config_size;
  ComponentSize trigger_size = config_size;
  if (has_label_child) {
    if (config.dropdown_label_width.has_value()) {
      // The label takes the width the caller asked for and the trigger
      // takes the rest, instead of both being halved whatever they hold.
      label_size.x_axis = *config.dropdown_label_width;
      trigger_size.x_axis = expand();
    } else {
      label_size = trigger_size = config_size.scale_x(0.5f);
    }
    button_corners = RoundedCorners(button_corners).left_sharp();

    auto label = div(
        ctx, mk(entity),
        ComponentConfig::inherit_from(config, config.part_name("dropdown_label"))
            .with_size(label_size)
            .with_label(std::string(label_str))
            .with_color_usage(config.color_usage == Theme::Usage::Default
                ? Theme::Usage::None : config.color_usage)
            .with_rounded_corners(RoundedCorners(button_corners).right_sharp())
            .with_render_layer(config.render_layer + 0));
    label.ent().template addComponentIfMissing<InFocusCluster>();
  }

  // Index of the trigger button within the dropdown entity's children
  const size_t trigger_child_index = label_str.empty() ? 0 : 1;

  // The triangle is the default mark. An explicit ChevronStyle, or widget
  // motion turning one, replaces it; explicit text indicators replace
  // both when nothing animates.
  const bool drawn_indicator =
      !animated && !config.dropdown_chevron &&
      !config.dropdown_closed_indicator.has_value() &&
      !config.dropdown_open_indicator.has_value();
  // Filled in once the trigger exists. Choosing an option has to update
  // the value this frame, not wait for the next rebuild to admit it.
  EntityID dropdown_value_id = -1;

  const auto on_option_click = [&](Entity &, size_t opt) {
    dropdownState.on = false;
    dropdownState.last_option_clicked = opt;
    dropdownState.changed_since = true;

    EntityID id = entity.get<UIComponent>().children[trigger_child_index];
    Entity &trigger = UICollectionHolder::getEntityForIDEnforce(id);
    if (dropdown_value_id >= 0) {
      UICollectionHolder::getEntityForIDEnforce(dropdown_value_id)
          .get<ui::HasLabel>()
          .label = std::string(options[opt]);
    } else {
      trigger.get<ui::HasLabel>().label =
          config.dropdown_chevron
              ? std::string(options[opt])
              : fmt::format("{}{}", std::string(options[opt]),
                            config.dropdown_closed_indicator.value_or(
                                ComponentConfig::DEFAULT_DROPDOWN_CLOSED));
    }
    ctx.set_focus(trigger.id);
  };

  // Presence is two tracks, not one, because reduced motion treats the
  // halves differently: the tray still fades, while its slide and the
  // chevron's turn land where they are going.
  float presence_fade = dropdownState.on ? 1.f : 0.f;
  float presence_move = presence_fade;
  bool presence_active = false;
  const auto aim_presence = [&] {
    if (!animated)
      return;
    const float goal = dropdownState.on ? 1.f : 0.f;
    auto &fade = detail::widget_track<float>(entity, detail::WidgetTrack::DropdownFade);
    auto &move = detail::widget_track<float>(entity, detail::WidgetTrack::DropdownMove);
    presence_fade = detail::aim_widget_fade(fade, goal, motion::Spring::smooth());
    presence_move = detail::aim_widget_transform(move, goal, motion::Spring::drawer());
    presence_active = fade.active() || move.active();
  };
  aim_presence();

  auto current_option =
      empty ? (config.placeholder.empty() ? std::string("No options")
                                          : config.placeholder)
            : std::string(options[dropdownState.last_option_clicked]);
  auto drop_closed = config.dropdown_closed_indicator.value_or(
      ComponentConfig::DEFAULT_DROPDOWN_CLOSED);
  auto drop_open = config.dropdown_open_indicator.value_or(
      ComponentConfig::DEFAULT_DROPDOWN_OPEN);
  auto drop_arrow_icon = dropdownState.on ? drop_open : drop_closed;
  // The drawn path still hands the button the value for a moment, below,
  // because that is what resolves the text colour against the fill the
  // trigger actually got. A transparent child would judge contrast
  // against nothing.
  auto main_button_label =
      drawn_indicator || config.dropdown_chevron
          ? (current_option.empty() ? std::string(" ") : current_option)
          : fmt::format("{}{}", current_option, drop_arrow_icon);
  // TODO hot sibling summary: previously, when a label was present to the
  // left of the dropdown button, we passed that label entity id as a "hot
  // sibling" to the main button so hovering/focusing the button would
  // visually hot the label too. Implementation details we removed:
  // - ComponentConfig had a std::vector<EntityID> hot_siblings with builder
  //   helpers with_hot_siblings/add_hot_sibling.
  // - Applying config added a ui::BringsHotSiblings component to the target
  //   entity, storing those ids.
  // - In rendering, when an entity became hot, we iterated its parent's
  //   children and, for each sibling entity that had BringsHotSiblings
  //   including the current entity id, we treated that sibling as hot as
  //   well.
  // - In this dropdown, when a label existed, we collected the label child id
  //   and passed it via with_hot_siblings({label_id}) to the main button.
  // Re-adding this would require restoring: ComponentConfig hot_siblings api,
  // ui::BringsHotSiblings component, and the rendering propagation logic.
  auto trigger_config = ComponentConfig::inherit_from(config, config.debug_name_prefix.empty()
                                     ? "option 1"
                                     : config.part_name("dropdown_trigger"))
      .with_size(trigger_size)
      .with_label(animated ? std::string() : main_button_label)
      .with_rounded_corners(button_corners)
      .with_render_layer(config.render_layer);
  if (animated)
    trigger_config.with_flex_direction(FlexDirection::Row)
        .with_align_items(AlignItems::Center)
        .with_no_wrap()
        .with_padding(Padding{
            .left = pixels(12),
            .right = pixels(config.dropdown_chevron
                                ? std::max(0.f, config.dropdown_chevron->inset)
                                : 12.f)})
        .with_gap(pixels(8));
  if (config.color_usage == Theme::Usage::Default && !config.custom_color) {
    trigger_config.with_color_usage(Theme::Usage::Secondary);
    if (!trigger_config.has_border())
      trigger_config.with_border(ctx.theme.control_border(ctx.theme.secondary), 1.f);
  }

  // The indicator slot in font-size units, so it tracks the text at any
  // scale and neither scaling mode applies its factor twice. Height is the
  // reference even on the x axis: a font size is a height, whatever the
  // window's aspect ratio is doing.
  const auto indicator_em = [&](float factor) {
    Size size = config.font_size;
    if ((size.dim != Dim::Pixels && size.dim != Dim::ScreenPercent) ||
        !std::isfinite(size.value) || size.value <= 0.f)
      size = h720(20.f);
    size.value *= factor * ctx.theme.text_scale;
    if (size.adaptive_pixels.has_value())
      size.adaptive_pixels = *size.adaptive_pixels * factor * ctx.theme.text_scale;
    size.strictness = 1.f;
    size.screen_reference = ScreenReference::Height;
    return size;
  };
  if (drawn_indicator) {
    // Real children in a row are what make layout reserve the space: the
    // value gets what the triangle and the gap leave, so a long option
    // clips against its own box instead of running under the mark. The
    // button's default padding would squeeze both vertically, since a
    // label ignored it and children don't.
    trigger_config.with_flex_direction(FlexDirection::Row)
        .with_no_wrap()
        .with_align_items(AlignItems::Center)
        .with_justify_content(JustifyContent::SpaceBetween)
        .with_gap(indicator_em(0.4f))
        .with_padding(Padding{.left = indicator_em(0.6f),
                              .right = indicator_em(0.6f)});
    // children(200) was a floor when the trigger was a leaf label. With
    // children of its own the sum decides, so keep the floor explicitly or
    // every default dropdown shrinks to its current option.
    if (config_size.x_axis.dim == Dim::Children &&
        config_size.x_axis.value > 0.f)
      trigger_config.with_min_width(pixels(config_size.x_axis.value));
  }
  auto main_btn = button(ctx, mk(entity), trigger_config);
  if (main_btn && !empty) {
    dropdownState.on = !dropdownState.on;
    aim_presence();
  }

  // One chevron, two placements. Animated, it is a row child the presence
  // track turns; otherwise an explicit ChevronStyle anchors it to the
  // trailing edge. Either way the style names its size, thickness and
  // colour, and the text indicator stays the unstyled default.
  if (animated) {
    // Real children instead of a glyph glued to the label: the text can
    // ellipsize on its own, and the chevron is a line-drawn entity.
    auto text = div(ctx, mk(main_btn.ent(), 0),
                    ComponentConfig::inherit_from(config, config.part_name("dropdown_value"))
                        .with_size(ComponentSize{expand(), percent(1.f)})
                        .with_label(current_option)
                        .with_transparent_bg()
                        .without_border()
                        .disable_rounded_corners()
                        .with_ignore_pointer_events()
                        .with_skip_tabbing(true));
    dropdown_value_id = text.ent().id;
    const std::optional<ChevronStyle> &style = config.dropdown_chevron;
    const float chevron = style ? std::max(0.f, style->size)
                                : resolve_to_pixels(h720(16.f), ctx.screen_height);
    const float thickness = style ? std::max(0.f, style->thickness) : 2.f;
    const Color colour = style && style->color
                             ? *style->color
                             : config.custom_text_color.value_or(ctx.theme.font);
    div(ctx, mk(main_btn.ent(), 1),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(chevron), pixels(chevron)})
            .with_transparent_bg()
            .with_line({0.15f, 0.35f}, {0.5f, 0.7f}, colour, thickness)
            .with_line({0.5f, 0.7f}, {0.85f, 0.35f}, colour, thickness)
            .with_rotation(180.f * presence_move)
            .with_ignore_pointer_events()
            .with_skip_tabbing(true)
            .with_debug_name(config.part_name("dropdown_chevron")));
  } else if (config.dropdown_chevron) {
    const ChevronStyle chevron = *config.dropdown_chevron;
    const bool open = dropdownState.on;
    const Color color = chevron.color.value_or(
        config.custom_text_color.value_or(ctx.theme.font));
    const float size = std::max(0.f, chevron.size);
    // Full trigger height and anchored to the trailing edge, so the
    // chevron centres itself at draw time rather than the widget having to
    // know a height layout hasn't resolved yet. Pointer-transparent: the
    // trigger under it is the hit target.
    div(ctx, mk(main_btn.ent(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(size), percent(1.f)})
            .with_absolute_position(AbsoluteAnchor::TrailingTop,
                                    pixels(std::max(0.f, chevron.inset)),
                                    pixels(0))
            .with_transparent_bg()
            .with_ignore_pointer_events()
            .with_skip_tabbing(true)
            .with_debug_name(config.part_name("dropdown_chevron"))
            .with_on_draw_fg([open, color, chevron, size](RectangleType r) {
              const float h = std::min(size * 0.6f, r.height);
              polyline::draw_chevron_in_rect(
                  RectangleType{r.x, r.y + (r.height - h) / 2.f, r.width, h},
                  open ? polyline::ChevronDirection::Up
                       : polyline::ChevronDirection::Down,
                  std::max(0.f, chevron.thickness), color);
            }));
  }

  if (drawn_indicator) {
    auto &carrier = main_btn.ent().template get<ui::HasLabel>();
    const bool disabled = carrier.is_disabled;
    // The mark paints itself, so it needs the finished colour; the value
    // child is disabled too and the renderer will finish its own.
    const Color paint_color =
        ::afterhours::ui::detail::resolve_label_color(carrier, ctx.theme);
    carrier.is_disabled = false;
    const Color text_color = ::afterhours::ui::detail::resolve_label_color(carrier, ctx.theme);
    carrier.is_disabled = disabled;
    carrier.label.clear();
    carrier.spans.clear();

    const bool content_width = config_size.x_axis.dim == Dim::Children;
    const bool content_height = config_size.y_axis.dim == Dim::Children;
    auto value_config =
        ComponentConfig::inherit_from(config, config.part_name("dropdown_value"))
            .with_size(ComponentSize{expand(),
                                     content_height ? Size{Dim::Text}
                                                    : percent(1.f)})
            .with_label(current_option.empty() ? " " : current_option)
            // A control centres its label; a div would read left and move
            // every dropdown that never asked for an alignment.
            .with_alignment(config.label_alignment == TextAlignment::None
                                ? TextAlignment::Center
                                : config.label_alignment)
            .with_custom_text_color(text_color)
            .with_auto_text_color(false)
            .with_transparent_bg()
            .without_border()
            .disable_rounded_corners()
            .with_ignore_pointer_events()
            .with_skip_tabbing(true);
    if (content_width)
      value_config.with_min_width(Size{Dim::Text, 0.f, 1.f});
    auto value = div(ctx, mk(main_btn.ent(), 0), value_config);
    if (current_option.empty())
      value.ent().template get<ui::HasLabel>().label.clear();
    dropdown_value_id = value.ent().id;

    // Baked at build time, like the menu mark and the disclosure chevron:
    // a custom draw isn't handed the renderer's opacity. Rotation and
    // clipping still come from the child entity in both renderers.
    Color mark = paint_color;
    mark = colors::opacity_pct(
        mark, ::afterhours::ui::detail::compute_effective_opacity(main_btn.ent()));
    const EntityID holder_id = entity.id;
    const bool open_at_build = dropdownState.on;
    div(ctx, mk(main_btn.ent(), 1),
        ComponentConfig{}
            .with_size(ComponentSize{indicator_em(0.85f),
                                     content_height ? indicator_em(1.f)
                                                    : percent(1.f)})
            .with_transparent_bg()
            .with_ignore_pointer_events()
            .with_skip_tabbing(true)
            .with_render_layer(config.render_layer)
            .with_debug_name(config.part_name("dropdown_indicator"))
            .with_on_draw_fg([mark, holder_id, open_at_build](RectangleType r) {
              // Read the state when painting. A click, Escape or a choice
              // can all flip it after this child was built, and the mark
              // shouldn't spend a frame pointing the wrong way.
              bool open = open_at_build;
              if (auto holder = UICollectionHolder::getEntityForID(holder_id);
                  holder.valid() &&
                  holder.asE().template has<ui::HasDropdownState>())
                open = holder.asE().template get<ui::HasDropdownState>().on;
              const float w = std::min(r.width * 0.88f, r.height * 1.1f);
              const float h = std::min(w * 0.58f, r.height * 0.65f);
              if (w <= 0.f || h <= 0.f || mark.a == 0)
                return;
              const float cx = r.x + r.width * 0.5f;
              const float cy = r.y + r.height * 0.5f;
              const float base = open ? cy + h * 0.5f : cy - h * 0.5f;
              const float tip = open ? cy - h * 0.5f : cy + h * 0.5f;
              afterhours::draw_triangle({cx - w * 0.5f, base},
                                        {cx + w * 0.5f, base}, {cx, tip},
                                        mark);
            }));
  }

  // Mark the label + main dropdown button as a focus cluster, but do not
  // include dropdown items (they should be separately focusable when open).
  entity.template addComponentIfMissing<FocusClusterRoot>();
  // Mark the main dropdown button as part of the cluster
  main_btn.ent().template addComponentIfMissing<InFocusCluster>();

  // When open, show options in a tray for arrow-key navigation. An animated
  // tray also stays mounted through its exit, inert, so closing has
  // something to fade instead of vanishing on the click.
  const bool tray_exiting = animated && !dropdownState.on &&
                            (presence_active || presence_fade > 0.001f);
  if (dropdownState.on || tray_exiting) {
    // Flip above the trigger when the tray would run off the bottom. Options
    // are uniform, so the height is known before layout.
    const RectangleType anchor = entity.template get<UIComponent>().rect();
    const float row_height =
        main_btn.cmp().height() > 0.f
            ? main_btn.cmp().height()
            : resolves_without_tree(config.size.y_axis.dim)
                  ? resolve_to_pixels(
                        config.size.y_axis, ctx.screen_height,
                        main_btn.cmp().resolved_scaling_mode, ctx.theme.ui_scale,
                        ctx.screen_height, ctx.screen_width)
                  : default_component_size.y;
    const float available = std::max(anchor.y, ctx.screen_height - anchor.y - anchor.height);
    const size_t visible_rows =
        config.dropdown_max_visible_rows == 0
            ? options.size()
            : std::min(options.size(), config.dropdown_max_visible_rows);
    const float tray_h = std::min(static_cast<float>(visible_rows) * row_height,
                                  std::max(1.f, available));
    const auto placed = overlay::place(
        anchor, anchor.width, tray_h, ctx.screen_width, ctx.screen_height,
        overlay::Placement::Below);

    // The tray comes from the trigger's edge: below it starts a little
    // high, flipped above it starts a little low.
    const float slide =
        animated ? (1.f - presence_move) *
                       resolve_to_pixels(h720(8.f), ctx.screen_height) *
                       (placed.used == overlay::Placement::Above ? 1.f : -1.f)
                 : 0.f;
    auto tray_config =
        ComponentConfig::inherit_from(config, config.part_name("dropdown_options_tray"))
            .with_size(ComponentSize{percent(1.0f), pixels(tray_h)})
            .with_overflow(Overflow::Scroll, Axis::Y)
            .with_flex_direction(FlexDirection::Column)
            .with_no_wrap()
            .with_absolute_position()
            .with_translate(pixels(placed.x - anchor.x),
                            pixels(placed.y - anchor.y + slide))
            .with_opacity(animated ? presence_fade : 1.f)
            .with_render_layer(config.render_layer + overlay::OVERLAY_BASE);
    if (tray_exiting)
      tray_config.with_inert();
    auto options_tray = tray(ctx, mk(entity), tray_config);

    // Set tray selection to current option only when first opened
    if (dropdownState.on && !dropdownState.was_open_last_frame &&
        options_tray.ent().template has<HasTray>()) {
      options_tray.ent().template get<HasTray>().selection_index =
          static_cast<int>(dropdownState.last_option_clicked);
    }

    for (size_t i = 0; i < options.size(); ++i) {
      if (button(
              ctx, mk(options_tray.ent(), i),
              ComponentConfig::inherit_from(config,
                                            config.part_name(fmt::format("dropdown_opt_{}", i)))
                  .with_size(ComponentSize{percent(1.0f), pixels(row_height)})
                  .with_label(std::string(options[i])))) {
        // A stale click flag from the closing click is still set on the
        // exiting tray; only an open tray takes a selection.
        if (dropdownState.on)
          on_option_click(entity, i);
      }
    }

    // Move focus to tray when first opened
    if (dropdownState.on && !dropdownState.was_open_last_frame) {
      ctx.set_focus(options_tray.ent().id);
    }

    if (dropdownState.on)
      ctx.push_dismissal_layer(
        entity.id, options_tray.ent().id,
        std::remove_cvref_t<decltype(ctx)>::DismissalKind::Menu);
    const bool outside_press = dropdownState.was_open_last_frame &&
        ctx.dismissal_outside_press(
            entity.id, is_point_inside_entity_tree(entity.id, ctx.mouse.pos));
    if (dropdownState.on && (ctx.dismissal_escape(entity.id) || outside_press)) {
      dropdownState.on = false;
      EntityID trigger_id =
          entity.get<UIComponent>().children[trigger_child_index];
      ctx.set_focus(trigger_id);
    }

    // Close on focus loss: Tab or a click to another widget. Loss means
    // outside the dropdown, not merely off the tray -- under
    // FollowsMostRecentInput a mouse still moving over the trigger takes
    // focus back there the frame after opening, and the tray-only check
    // closed the list before an option could be reached. Focus dropped to
    // nowhere by end-of-frame cleanup is not a user leaving either; the
    // tray takes it back.
    if (dropdownState.was_open_last_frame && dropdownState.on &&
        ctx.is_dismissal_top(entity.id)) {
      if (ctx.focus_id == ctx.ROOT || ctx.focus_id == ctx.FAKE)
        ctx.set_focus(options_tray.ent().id);
      else if (!ctx.focus_in_subtree(entity.id))
        dropdownState.on = false;
    }
  }

  if (!dropdownState.on) ctx.remove_dismissal_layer(entity.id);
  dropdownState.was_open_last_frame = dropdownState.on;

  // Block clicks on elements behind the open dropdown
  entity.setTag(UITag::InputExclusivity, dropdownState.on);

  detail::apply_accessibility(entity, config, AccessibleRole::Dropdown,
                                label_str, current_option);
  option_index = dropdownState.last_option_clicked;
  return ElementResult{dropdownState.changed_since, entity,
                       dropdownState.last_option_clicked};
}


// TODO: Consider making navigation_bar a thin wrapper around
// stepper(num_visible=3)
template <typename Container>
ElementResult navigation_bar(HasUIContext auto &ctx, EntityParent ep_pair,
                             const Container &options, size_t &option_index,
                             ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (options.empty())
    return {false, entity};

  detail::clamp_selection_index(option_index, options.size(),
                                "navigation_bar");

  HasNavigationBarState &navState = init_state<HasNavigationBarState>(
      entity,
      [&](auto &hnbs) {
        // State keeps first-build options; sync count or growth 1->3 clamps 2 to 0.
        if (hnbs.options.size() != options.size())
          hnbs.options.assign(options.begin(), options.end());
        hnbs.set_current_index(option_index);
        hnbs.changed_since = false;
      },
      options, nullptr);

  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def = styling_defaults.find_component_config(
            ComponentType::NavigationBar)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize(pixels(default_component_size.x),
                                  pixels(default_component_size.y));
    }
  }
  // TODO - add default
  config.flex_direction = FlexDirection::Row;
  config.with_no_wrap(); // Prevent arrow buttons from wrapping to new line

  // Prevent the parent navigation bar from getting a background color
  config.with_color_usage(Theme::Usage::None);
  init_component(ctx, ep_pair, config, ComponentType::NavigationBar, false,
                 "navigation_bar");

  bool clicked = false;
  size_t new_index = navState.current_index();

  // Use slightly under 100% total to avoid floating point precision issues
  // in layout overflow detection (20% + 59% + 20% = 99%)
  constexpr float arrow_ratio = 0.20f;
  constexpr float label_ratio = 0.59f;

  auto arrow_size = ComponentSize{percent(arrow_ratio), config.size.y_axis};

  if (button(ctx, mk(entity),
             ComponentConfig::inherit_from(config, "left_arrow")
                 .with_size(arrow_size)
                 .with_label("<")
                 .with_font(UIComponent::SYMBOL_FONT, config.font_size)
                 .with_rounded_corners(RoundedCorners().left_round())
                 .with_margin(Margin{}))) {
    clicked = true;
    new_index = detail::prev_index(navState.current_index(), options.size());
  }

  if (config.widget_motion) {
    // The box stays where it is and only the text moves: sliding the whole
    // primary block would open a gap beside one arrow and cover the other.
    auto box = div(ctx, mk(entity),
                   ComponentConfig::inherit_from(config, "center_label_box")
                       .with_size(ComponentSize{percent(label_ratio),
                                                config.size.y_axis})
                       .with_color_usage(Theme::Usage::Primary)
                       .with_rounded_corners(RoundedCorners().all_sharp())
                       .with_skip_tabbing(true)
                       .with_margin(Margin{}));
    auto centre_pair = mk(box.ent());
    const auto [slide_x, slide_fade] = detail::index_slide_values(
        deref(centre_pair).first, navState.current_index(), options.size(),
        resolve_to_pixels(h720(24.0f), ctx.screen_height));
    div(ctx, centre_pair,
        ComponentConfig::inherit_from(config, "center_label")
            .with_size(ComponentSize{percent(1.f), percent(1.f)})
            .with_label(std::string(options[navState.current_index()]))
            .with_transparent_bg()
            .without_border()
            .disable_rounded_corners()
            .with_skip_tabbing(true)
            .with_translate(pixels(slide_x), pixels(0.f))
            .with_opacity(slide_fade)
            .with_margin(Margin{}));
  } else {
    div(ctx, mk(entity),
        ComponentConfig::inherit_from(config, "center_label")
            .with_size(ComponentSize{percent(label_ratio), config.size.y_axis})
            .with_label(std::string(options[navState.current_index()]))
            .with_color_usage(Theme::Usage::Primary)
            .with_rounded_corners(RoundedCorners().all_sharp())
            .with_skip_tabbing(true)
            .with_margin(Margin{}));
  }

  if (button(ctx, mk(entity),
             ComponentConfig::inherit_from(config, "right_arrow")
                 .with_size(arrow_size)
                 .with_label(">")
                 .with_font(UIComponent::SYMBOL_FONT, config.font_size)
                 .with_rounded_corners(RoundedCorners().right_round())
                 .with_margin(Margin{}))) {
    clicked = true;
    new_index = detail::next_index(navState.current_index(), options.size());
  }

  if (clicked) {
    navState.set_current_index(new_index);
    navState.changed_since = true;
    if (navState.on_option_changed) {
      navState.on_option_changed(new_index);
    }
  }

  option_index = navState.current_index();
  return ElementResult{navState.changed_since, entity,
                       navState.current_index()};
}


// The tab the selection came from, or nothing until it first changes. Pair
// it with index_delta_slide(previous, active, distance) to bring the new
// panel in from the side the user moved towards.
inline std::optional<size_t> tab_previous_index(const Entity &tabs) {
  return tabs.has<HasTabState>() ? tabs.get<HasTabState>().previous_index
                                 : std::nullopt;
}

/// Tab container - horizontal row of tabs for organizing content into panels
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param tab_labels Container of tab label strings
/// @param active_tab Reference to the currently active tab index
/// @param config Component configuration
/// @param active_config Overrides applied to the active tab only, after the
///        built-in active-tab styling (see ComponentConfig::apply_overrides).
///        Empty (the default) leaves the active tab unchanged; for example,
///        pass a config with with_border_top() and top-rounded corners to
///        replace the bottom underline with a top edge.
///
/// Features:
/// - Horizontal row of equally-sized tabs
/// - Active tab highlighting (different background)
/// - Click to switch tabs
/// - Keyboard navigation (arrows when focused)
///
/// Usage:
/// ```cpp
/// size_t current_tab = 0;
/// std::array<std::string_view, 3> tabs = {"Tab one", "Tab two", "Tab three"};
///
/// if (auto result = tab_container(ctx, mk(parent), tabs, current_tab); result)
/// {
///   // Tab changed - play sound, log, etc.
/// }
///
/// // Render content based on current_tab (updated by tab_container)
/// render_tab_content[current_tab](ctx, parent, theme);
/// ```
template <typename Container>
ElementResult tab_container(HasUIContext auto &ctx, EntityParent ep_pair,
                            const Container &tab_labels, size_t &active_tab,
                            ComponentConfig config = ComponentConfig(),
                            ComponentConfig active_config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (tab_labels.empty())
    return {false, entity};

  detail::clamp_selection_index(active_tab, tab_labels.size(),
                                "tab_container");

  // Apply styling defaults if available
  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def = styling_defaults.find_component_config(
            ComponentType::TabContainer)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize(percent(1.0f), pixels(48.f));
    }
  }

  config.flex_direction = FlexDirection::Row;
  config.with_color_usage(Theme::Usage::None);
  if (config.draggable_tabs) {
    // The strip is a drag group of its own, so a list item cannot be dropped
    // into it and become a tab. A caller who wants tabs to move between
    // strips names both strips and lists them in with_drag_accept_from.
    if (config.drag_group_id.empty())
      config.drag_group_id = fmt::format("tabs:{}", entity.id);
    if (!config.drag_accept_from)
      config.drag_accept_from = std::vector<std::string>{config.drag_group_id};
    config.with_draggable_children();
  }
  init_component(ctx, ep_pair, config, ComponentType::TabContainer, false,
                 "tab_container");

  bool changed = false;
  HasTabState &tab_state = entity.addComponentIfMissing<HasTabState>();
  if (!tab_state.primed) {
    tab_state.active_index = active_tab;
    tab_state.primed = true;
  } else if (tab_state.active_index >= tab_labels.size()) {
    // The tabs shrank past the selection. That is a new bar, not a move
    // from a tab that no longer exists.
    tab_state.active_index = active_tab;
    tab_state.previous_index.reset();
  }
  const bool animated = config.widget_motion;
  // Until a layout has given the tabs real rects there is nothing for the
  // indicator to sit under, so the active tab keeps its own underline for
  // that first frame instead of showing none.
  const bool indicator_primed =
      animated && entity.has<motion::HasTracks>() &&
      detail::widget_track<RectangleType>(entity, detail::WidgetTrack::TabIndicator)
          .started();
  std::vector<RectangleType> tab_rects;

  // A draggable tab keeps its entity across a reorder, so the flying preview
  // is that tab and not whichever one took its index. Duplicate labels get
  // an occurrence number, which is the best identity a label list can offer.
  std::map<std::string, int> tab_seen;
  size_t i = 0;
  for (const auto &label : tab_labels) {
    bool is_active = (i == active_tab);

    // Active tab: surface color with bold text
    // Inactive tab: slightly darkened background with muted text
    Color tab_bg =
        is_active ? ctx.theme.surface
                  : afterhours::colors::darken(ctx.theme.background, 0.92f);
    Color tab_text = is_active ? ctx.theme.font : ctx.theme.font_muted;

    // Active tab: bold accent underline (4px), unless the sliding
    // indicator is drawing it as one entity for the whole bar
    // Inactive tab: subtle muted line to separate from content
    const bool own_underline = is_active && !indicator_primed;
    Color underline_color =
        own_underline ? ctx.theme.accent
                      : afterhours::colors::darken(ctx.theme.background, 0.80f);
    float underline_h = own_underline ? 4.0f : 1.0f;

    // Tabs share the bar via expand() (even distribution), but each tab gets a
    // min-width equal to its own label so long labels never ellipsize when the
    // bar has room — short-label bars still look evenly split, long-label bars
    // grow tabs to fit instead of truncating.
    auto tab_config =
        ComponentConfig::inherit_from(config, fmt::format("tab_{}", i))
            .with_size(ComponentSize{expand(), config.size.y_axis})
            .with_label(std::string(label))
            .with_custom_background(tab_bg)
            .with_custom_text_color(tab_text)
            .with_align_items(AlignItems::Center)
            .with_justify_content(JustifyContent::Center)
            .with_text_overflow(TextOverflow::Ellipsis)
            .with_border_bottom(underline_color, pixels(underline_h));

    if (config.rounded_corners)
      tab_config.with_rounded_corners(*config.rounded_corners);
    if (is_active)
      tab_config.apply_overrides_from(active_config);

    // A click still switches tabs: is_mouse_click already requires that the
    // press did not move, so a drag cannot also select where it started.
    auto tab = button(
        ctx,
        config.draggable_tabs
            ? mk_item(entity, fmt::format("{}#{}", label,
                                          tab_seen[std::string(label)]++))
            : mk(entity, static_cast<EntityID>(i)),
        tab_config);
    // Content-fit floor: never shrink a tab below its label width (+ padding).
    tab.ent().template get<UIComponent>().set_min_width(
        Size{Dim::Text, 0.f, 1.f});
    // Last layout's rect: the tabs have just been rebuilt, and this frame's
    // positions are not known until autolayout runs after the build.
    tab_rects.push_back(tab.cmp().rect());
    if (tab) {
      active_tab = i;
      changed = true;
    }

    ++i;
  }

  const bool selection_moved = active_tab != tab_state.active_index;
  if (selection_moved) {
    tab_state.previous_index = tab_state.active_index;
    tab_state.active_index = active_tab;
  }
  if (animated && active_tab < tab_rects.size()) {
    const RectangleType bar = entity.template get<UIComponent>().rect();
    const RectangleType tab = tab_rects[active_tab];
    if (bar.width > 0.f && tab.width > 0.f) {
      const RectangleType goal{tab.x - bar.x, tab.y - bar.y + tab.height - 4.f,
                               tab.width, 4.f};
      auto &track = detail::widget_track<RectangleType>(
          entity, detail::WidgetTrack::TabIndicator);
      // One Rect track, so a jump between uneven tabs glides and stretches
      // in the same move. A resize is not a selection change, so an idle
      // indicator snaps to its tab rather than chasing the window edge.
      if (!track.started() || motion::is_instant() || motion::is_reduced() ||
          (!selection_moved && !track.active()))
        track.from(goal);
      else if (track.target().x != goal.x || track.target().y != goal.y ||
               track.target().width != goal.width)
        track.to(goal, motion::Spring::smooth());
      const RectangleType at = track.value();
      div(ctx, mk(entity),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(std::max(0.f, at.width)),
                                       pixels(at.height)})
              .with_absolute_position()
              .with_translate(pixels(at.x), pixels(at.y))
              .with_custom_background(ctx.theme.accent)
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer + 1)
              .with_debug_name("tab_indicator"));
    }
  }

  return ElementResult{changed, entity, static_cast<int>(active_tab)};
}


/// Segmented control - iOS-style row of equal segments inside an outer
/// track, with the selected segment shown as a pill.
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param labels Container of segment label strings
/// @param selected_index Reference to the currently selected index (owned by
///        the caller, updated on change)
/// @param config Component configuration
///
/// Features:
/// - Equal-width segments (expand) inside a Secondary track, or a
///   SegmentedStyle: colours, hugged segments, wrapping with a track per
///   line, and disabled segments the arrows skip
/// - Selected segment drawn as a Surface pill with Font text; inactive
///   segments are transparent with FontMuted text
/// - Click another segment to select it; clicking the selected segment is a
///   no-op (returns false)
/// - Stale selected index is clamped; empty labels are safe
///
/// Usage:
/// ```cpp
/// size_t selected = 0;
/// std::array<std::string_view, 3> options = {"Day", "Week", "Month"};
///
/// if (segmented_control(ctx, mk(parent), options, selected); selected == 1)
/// {
///   // Week selected
/// }
/// ```
template <typename Container>
ElementResult segmented_control(HasUIContext auto &ctx, EntityParent ep_pair,
                                const Container &labels,
                                size_t &selected_index,
                                ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (labels.empty())
    return {false, entity};

  detail::clamp_selection_index(selected_index, labels.size(),
                                "segmented_control");
  const std::string accessible_name = config.label;
  config.label = "";
  const std::optional<SegmentedStyle> style = config.segmented_style;
  const bool wrap = style.has_value() && style->wrap;
  const bool hug =
      style.has_value() && style->sizing == SegmentedSizing::Hug;
  const auto segment_disabled = [&](size_t i) {
    return style.has_value() &&
           std::find(style->disabled_segments.begin(),
                     style->disabled_segments.end(),
                     i) != style->disabled_segments.end();
  };
  std::vector<size_t> enabled;
  for (size_t i = 0; i < labels.size(); ++i)
    if (!segment_disabled(i))
      enabled.push_back(i);
  // Last frame's resolved width, before init touches anything. Layout runs
  // after building, so a percent() or expand() control has nothing to pack
  // against on its first frame and this from the second on.
  const std::optional<float> previous_width =
      entity.has<UIComponent>() &&
              entity.get<UIComponent>().computed[Axis::X] > 0.f
          ? std::optional<float>(entity.get<UIComponent>().computed[Axis::X])
          : std::nullopt;

  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def = styling_defaults.find_component_config(
            ComponentType::SegmentedControl)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize(percent(1.0f), pixels(40.f));
    }
  }
  // A percent() segment inside a children() line is circular; in wrap mode
  // the height is one line's track, and it has to be a height.
  if (wrap && config.size.y_axis.dim != Dim::Pixels &&
      config.size.y_axis.dim != Dim::ScreenPercent)
    config.size.y_axis = pixels(40.f);

  const ScalingMode mode = config.scaling_mode.value_or(
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode));
  const auto definite = [&](const Size &size,
                            float dimension) -> std::optional<float> {
    if (size.dim != Dim::Pixels && size.dim != Dim::ScreenPercent)
      return std::nullopt;
    return resolve_to_pixels(size, dimension, mode, ctx.theme.ui_scale,
                             ctx.screen_height);
  };
  // What there is to pack against. children() without a definite max width
  // does not wrap: last frame's width there is the previous packing reporting
  // back, and feeding it in again latches the control at whatever width it
  // first settled on.
  std::optional<float> available;
  if (wrap) {
    available = definite(config.size.x_axis, ctx.screen_width);
    if (!available && config.size.x_axis.dim != Dim::Children)
      available = previous_width;
    if (const auto cap = definite(config.max_width, ctx.screen_width))
      available = available ? std::min(*available, *cap) : cap;
  }

  config.with_no_wrap();
  if (style.has_value() && style->track.has_value())
    config.with_custom_background(style->track.value());
  else
    config.with_color_usage(Theme::Usage::Secondary);
  const bool user_padding = config.padding_explicitly_set;
  constexpr float TRACK_PAD = 3.f;
  // The track padding takes the height's unit, or a design-height control
  // would keep a screen-pixel inset that grows as the stage shrinks.
  const Size track_pad = is_exact_size(config.size.y_axis.dim)
                             ? with_value(config.size.y_axis, TRACK_PAD)
                             : pixels(TRACK_PAD);
  if (!user_padding)
    config.with_padding(Padding::all(track_pad));
  const Padding track_padding = config.padding;
  Size segment_height = config.size.y_axis;
  if (!user_padding && is_exact_size(config.size.y_axis.dim))
    segment_height = with_value(
        config.size.y_axis,
        std::max(1.f, config.size.y_axis.value - TRACK_PAD * 2.f));

  // One probe segment, through the same defaults a button gets, so the widths
  // packed against are the widths layout will measure -- a registered Button
  // default can change the face after a caller-only measurement.
  const float segment_padding =
      style.has_value()
          ? style->segment_padding.value_or(hug ? 10.f : ctx.theme.text_inset.x)
          : ctx.theme.text_inset.x;
  ComponentConfig probe = ComponentConfig::inherit_from(config, "segmented");
  // inherit_from does not carry the scaling mode, and a segment measured
  // Adaptive and laid out Proportional is a different width at any zoom.
  probe.with_scaling_mode(mode);
  if (style.has_value()) {
    probe.with_padding(Padding::all(pixels(0.f))).without_border();
    if (hug || wrap || style->segment_padding.has_value())
      probe.with_text_inset(segment_padding, ctx.theme.text_inset.y);
  }
  std::vector<float> widths(labels.size(), 0.f);
  if (hug || wrap) {
    ComponentConfig measured = probe;
    measured.with_size(ComponentSize{Size{Dim::Text}, segment_height});
    detail::overwrite_defaults(ctx, measured, ComponentType::Button, true);
    std::string font_name = measured.font_name;
    if (font_name != UIComponent::UNSET_FONT)
      if (auto *fm = EntityHelper::get_singleton_cmp<FontManager>())
        font_name = fm->resolve_weighted(font_name, measured.font_weight);
    const float font_size = resolve_font_size(
        measured.font_size, ctx.screen_height, mode, ctx.theme.ui_scale,
        ctx.theme.text_scale, ctx.screen_height, ctx.screen_width);
    const TextAdvance advance = measured.text_advance();
    const float spacing =
        advance.spacing(font_size, measured.letter_spacing.value_or(0.f));
    for (size_t i = 0; i < labels.size(); ++i) {
      const std::string text = pseudo_localize(
          std::string(labels[i]), UIStylingDefaults::get().pseudo_locale);
      widths[i] = ui::detail::measure_with_tabular(
                      text, advance.tabular_numbers,
                      [&](const std::string &one) {
                        return measure_text_line(one, font_name, font_size,
                                                 spacing);
                      })
                      .x +
                  2.f * segment_padding * ctx.theme.ui_scale;
    }
    if (!hug) // equal and wrapping: every segment takes the widest
      std::fill(widths.begin(), widths.end(),
                *std::max_element(widths.begin(), widths.end()));
  }

  const float track_pad_x =
      definite(track_padding.left, ctx.screen_width).value_or(0.f) +
      definite(track_padding.right, ctx.screen_width).value_or(0.f);
  const float gap = style.has_value()
                        ? definite(style->segment_gap, ctx.screen_width)
                              .value_or(0.f)
                        : 0.f;
  std::vector<std::vector<size_t>> lines;
  if (wrap && available.has_value()) {
    const float capacity = std::max(1.f, *available - track_pad_x);
    for (size_t i = 0; i < labels.size(); ++i) {
      float used = 0.f;
      if (!lines.empty())
        for (size_t j : lines.back())
          used += widths[j] + gap;
      // A segment wider than the line gets a line of its own, capped below
      // so it ellipsizes inside the pane instead of pushing the track out.
      if (lines.empty() ||
          (!lines.back().empty() && used + widths[i] > capacity))
        lines.push_back({});
      lines.back().push_back(i);
    }
  } else {
    lines.push_back({});
    for (size_t i = 0; i < labels.size(); ++i)
      lines.back().push_back(i);
  }

  ComponentConfig track_template = config;
  if (wrap) {
    config.flex_direction = FlexDirection::Column;
    config.size.y_axis = children();
    config.with_transparent_bg()
        .with_padding(Padding::all(pixels(0.f)))
        .with_gap(style->line_gap)
        .without_border();
  } else {
    config.flex_direction = FlexDirection::Row;
    if (style.has_value())
      config.with_gap(style->segment_gap);
  }
  init_component(ctx, ep_pair, config, ComponentType::SegmentedControl, false,
                 "segmented_control");
  HasTray &tray =
      detail::init_widget_tray(entity, config.disabled || enabled.empty());
  tray.navigable_descendants = wrap;
  tray.navigation_direction = FlexDirection::Row;

  bool changed = false;
  if (tray.navigation_delta != 0 && !config.disabled && !enabled.empty()) {
    // One label at a time, skipping disabled ones: key repeat can accumulate
    // a delta larger than one, and the selection itself may be disabled, in
    // which case the first arrow moves to the next enabled segment rather
    // than the build quietly rewriting the caller's state.
    const int direction = tray.navigation_delta > 0 ? 1 : -1;
    size_t at = selected_index;
    for (int step = 0; step < std::abs(tray.navigation_delta); ++step)
      do {
        const int count = static_cast<int>(labels.size());
        at = static_cast<size_t>(
            (static_cast<int>(at) + direction + count) % count);
      } while (segment_disabled(at));
    changed = at != selected_index;
    selected_index = at;
  }
  tray.navigation_delta = 0;
  // tray.selection_index counts NAVIGABLE children and selected_index counts
  // labels. They diverge as soon as one segment is disabled, and the focus
  // ring then lands on the wrong segment.
  const auto tray_index = [&]() {
    for (size_t i = 0; i < enabled.size(); ++i)
      if (enabled[i] >= selected_index)
        return static_cast<int>(i);
    return enabled.empty() ? 0 : static_cast<int>(enabled.size() - 1);
  };
  tray.selection_index = tray_index();
  const size_t current = selected_index;

  const auto build_segment = [&](size_t i, Entity &into) {
    const bool is_selected = (i == current);
    ComponentConfig segment_config = probe;
    segment_config.with_debug_name(
        fmt::format("segmented_control_segment_{}", i));
    Size width = expand();
    if (hug)
      width = Size{Dim::Text};
    else if (wrap)
      // Measured in real pixels; pixels() under Adaptive would scale it again.
      width = pixels(widths[i] / (mode == ScalingMode::Adaptive
                                      ? ctx.theme.ui_scale
                                      : 1.f));
    segment_config.with_size(ComponentSize{width, segment_height})
        .with_label(std::string(labels[i]))
        .with_custom_background(
            is_selected ? (style.has_value()
                               ? style->selection.value_or(ctx.theme.surface)
                               : ctx.theme.surface)
                        : colors::transparent())
        .with_custom_text_color(
            is_selected
                ? (style.has_value()
                       ? style->selected_text.value_or(ctx.theme.font)
                       : ctx.theme.font)
                : (style.has_value()
                       ? style->unselected_text.value_or(ctx.theme.font_muted)
                       : ctx.theme.font_muted))
        .with_align_items(AlignItems::Center)
        .with_justify_content(JustifyContent::Center)
        .with_text_overflow(TextOverflow::Ellipsis)
        .with_disabled(config.disabled || segment_disabled(i));
    if (style.has_value() && (hug || wrap))
      segment_config.with_skip_grid_snap(true);
    if (wrap && available.has_value() && hug)
      segment_config.with_max_width(pixels(
          std::max(1.f, *available - track_pad_x) /
          (mode == ScalingMode::Adaptive ? ctx.theme.ui_scale : 1.f)));
    if (config.rounded_corners)
      segment_config.with_rounded_corners(*config.rounded_corners);
    // Keyed to the root, built into its line: a segment that moves to another
    // line on a resize is the same entity, not a new one beside a lingering
    // old one with the same debug name.
    auto keyed = mk(entity, static_cast<EntityID>(i));
    auto segment =
        button(ctx, EntityParent{keyed.first, std::ref(into)}, segment_config);
    segment.ent().template get<UIComponent>().set_parent(into.id);
    segment.ent().template removeComponentIfExists<InFocusCluster>();
    if (segment && !config.disabled && !segment_disabled(i) && !is_selected) {
      selected_index = i;
      changed = true;
    }
  };

  if (!wrap) {
    for (size_t i : lines.front())
      build_segment(i, entity);
  } else {
    for (size_t line = 0; line < lines.size(); ++line) {
      ComponentConfig line_config = ComponentConfig::inherit_from(
          track_template, fmt::format("segmented_control_line_{}", line));
      line_config.with_size(ComponentSize{children(), children()})
          .with_padding(track_padding)
          .with_flex_direction(FlexDirection::Row)
          .with_no_wrap()
          .with_gap(style->segment_gap)
          .with_skip_grid_snap(true)
          .with_align_items(AlignItems::Center);
      if (track_template.color_usage == Theme::Usage::Custom &&
          track_template.custom_color.has_value())
        line_config.with_custom_background(track_template.custom_color.value());
      else
        line_config.with_color_usage(Theme::Usage::Secondary);
      if (track_template.rounded_corners)
        line_config.with_rounded_corners(*track_template.rounded_corners);
      if (track_template.border_config.has_value())
        line_config.border_config = track_template.border_config;
      line_config.disabled = config.disabled;
      line_config.with_scaling_mode(mode);
      auto track = div(ctx, mk(entity, static_cast<EntityID>(1000 + line)),
                       line_config);
      track.ent().template addComponentIfMissing<SkipWhenTabbing>();
      for (size_t i : lines[line])
        build_segment(i, track.ent());
    }
  }

  tray.selection_index = tray_index();
  detail::apply_accessibility(entity, config, AccessibleRole::Tab,
                              accessible_name,
                              std::string(labels[selected_index]));
  return ElementResult{changed, entity, static_cast<int>(selected_index)};
}


// breadcrumbs() lives in breadcrumbs.h: its dropdowns are menu_list(),
// and menu.h includes this file.

/// Frame style variants for decorative_frame()
enum struct DecorativeFrameStyle {
  KraftPaper, // Layered borders with corner accents (scrapbook feel)
  Simple,     // Single border with background
  Inset,      // Inset/sunken effect with shadow
};

/// Creates a decorative frame/border around content.
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param config Component configuration
/// @param style Frame style variant (default: KraftPaper)
///
/// Features:
/// - Multiple layered borders for depth
/// - Corner accent decorations
/// - Configurable colors via theme or custom
/// - Non-interactive (purely decorative)
///
/// Usage:
/// ```cpp
/// // Simple kraft-paper style frame using theme colors
/// auto frame = decorative_frame(ctx, mk(parent),
///     ComponentConfig{}
///         .with_size(pixels(400), pixels(300))
///         .with_background(Theme::Usage::Secondary));
///
/// // Custom colored frame
/// auto frame = decorative_frame(ctx, mk(parent),
///     ComponentConfig{}
///         .with_size(pixels(400), pixels(300))
///         .with_custom_background(kraft_tan)
///         .with_border(frame_brown, 12.0f));
/// ```
ElementResult decorative_frame(
    HasUIContext auto &ctx, EntityParent ep_pair,
    ComponentConfig config = ComponentConfig(),
    DecorativeFrameStyle style = DecorativeFrameStyle::KraftPaper) {
  auto [entity, parent] = deref(ep_pair);

  // Apply styling defaults if available
  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def = styling_defaults.find_component_config(
            ComponentType::DecorativeFrame)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize(percent(1.0f), percent(1.0f));
    }
  }

  const float screen_height = detail::measure_screen_dim(Axis::Y);
  const float screen_width = detail::measure_screen_dim(Axis::X);
  const ScalingMode scaling =
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);

  // Get frame thickness from border config or use responsive default
  Size frame_thickness_size = config.border_config.has_value()
                                  ? config.border_config->uniform_thickness()
                                  : h720(12.0f);
  float frame_thickness = resolve_to_logical_pixels(
      frame_thickness_size, screen_height, scaling, screen_height,
      screen_width);

  // Determine colors
  // Frame color: from border config, or derive from theme
  // Background color: from custom_color or theme
  Color frame_color = config.border_config.has_value()
                          ? config.border_config->uniform_color()
                          : ctx.theme.secondary;
  Color bg_color = config.custom_color.value_or(ctx.theme.surface);

  // Initialize main container (no background - children will draw it)
  config.with_color_usage(Theme::Usage::None);
  init_component(ctx, ep_pair, config, ComponentType::DecorativeFrame, false,
                 "decorative_frame");

  // Get computed size for positioning edge elements (corners, highlights)
  // Note: On first frame, computed values may be 0 - edge elements skip
  // rendering
  UIComponent &cmp = entity.template get<UIComponent>();
  float w = cmp.computed[Axis::X];
  float h = cmp.computed[Axis::Y];
  bool has_computed_size = w > 0 && h > 0;

  // Inner layers fill the decorative_frame using computed pixel values
  // This avoids percentage compounding issues across nested elements
  float fill_w = w > 0 ? w : 100.f;
  float fill_h = h > 0 ? h : 100.f;
  ComponentSize fill_size{pixels(fill_w), pixels(fill_h)};

  // An inset layer has to shrink by twice the inset, not just shift by it, or
  // it overhangs the bottom-right instead of nesting inside the frame.
  auto inset_fill = [&](float px) {
    return ComponentSize{pixels(std::max(0.f, fill_w - 2.f * px)),
                         pixels(std::max(0.f, fill_h - 2.f * px))};
  };

  if (style == DecorativeFrameStyle::KraftPaper) {
    // Kraft paper style: multiple layered borders with corner accents

    // Outer dark border (fills the whole frame area)
    div(ctx, mk(entity, 0),
        ComponentConfig{}
            .with_size(fill_size)
            .with_absolute_position()
            .with_custom_background(frame_color)
            .with_skip_tabbing(true)
            .with_debug_name("frame_outer"));

    // Inner lighter border (creates depth)
    Color lighter_frame = colors::lighten(frame_color, 0.1f);

    Size inset1 = pixels(frame_thickness * 0.3f);
    div(ctx, mk(entity, 1),
        ComponentConfig{}
            .with_size(inset_fill(frame_thickness * 0.3f))
            .with_absolute_position()
            .with_translate(inset1, inset1)
            .with_custom_background(lighter_frame)
            .with_skip_tabbing(true)
            .with_debug_name("frame_inner1"));

    // Main background
    Size inset2 = pixels(frame_thickness);
    div(ctx, mk(entity, 2),
        ComponentConfig{}
            .with_size(inset_fill(frame_thickness))
            .with_absolute_position()
            .with_translate(inset2, inset2)
            .with_custom_background(bg_color)
            .with_skip_tabbing(true)
            .with_debug_name("frame_bg"));

    // Corner accents for "hand-made" feel (only render when size is computed)
    if (has_computed_size) {
      Size corner_size = h720(8.0f);
      // Sit the accents on the frame band, clear of the rounded corner arc.
      Size corner_offset = pixels(frame_thickness);
      float corner_size_px = resolve_to_logical_pixels(corner_size, screen_height, scaling, screen_height, screen_width);
      float corner_offset_px = resolve_to_logical_pixels(corner_offset, screen_height, scaling, screen_height, screen_width);
      Color corner_color = colors::darken(frame_color, 0.85f);

      // Top-left corner
      div(ctx, mk(entity, 3),
          ComponentConfig{}
              .with_size(ComponentSize{corner_size, corner_size})
              .with_absolute_position()
              .with_translate(corner_offset, corner_offset)
              .with_custom_background(corner_color)
              .with_skip_tabbing(true)
              .with_debug_name("corner_tl"));

      // Top-right corner
      div(ctx, mk(entity, 4),
          ComponentConfig{}
              .with_size(ComponentSize{corner_size, corner_size})
              .with_absolute_position()
              .with_translate(w - corner_size_px - corner_offset_px,
                              corner_offset_px)
              .with_custom_background(corner_color)
              .with_skip_tabbing(true)
              .with_debug_name("corner_tr"));

      // Bottom-left corner
      div(ctx, mk(entity, 5),
          ComponentConfig{}
              .with_size(ComponentSize{corner_size, corner_size})
              .with_absolute_position()
              .with_translate(corner_offset_px,
                              h - corner_size_px - corner_offset_px)
              .with_custom_background(corner_color)
              .with_skip_tabbing(true)
              .with_debug_name("corner_bl"));

      // Bottom-right corner
      div(ctx, mk(entity, 6),
          ComponentConfig{}
              .with_size(ComponentSize{corner_size, corner_size})
              .with_absolute_position()
              .with_translate(w - corner_size_px - corner_offset_px,
                              h - corner_size_px - corner_offset_px)
              .with_custom_background(corner_color)
              .with_skip_tabbing(true)
              .with_debug_name("corner_br"));
    }

  } else if (style == DecorativeFrameStyle::Simple) {
    // Simple style: just background with border
    div(ctx, mk(entity, 0),
        ComponentConfig{}
            .with_size(fill_size)
            .with_absolute_position()
            .with_custom_background(bg_color)
            .with_border(frame_color, frame_thickness)
            .with_skip_tabbing(true)
            .with_debug_name("frame_simple"));

  } else if (style == DecorativeFrameStyle::Inset) {
    // Inset style: sunken effect with shadow
    Color shadow_color =
        colors::opacity_pct(colors::darken(frame_color, 0.8f), 0.6f);
    Color highlight_color = colors::lighten(frame_color, 0.2f);

    // Outer frame
    div(ctx, mk(entity, 0),
        ComponentConfig{}
            .with_size(fill_size)
            .with_absolute_position()
            .with_custom_background(frame_color)
            .with_skip_tabbing(true)
            .with_debug_name("frame_outer"));

    // Shadow/highlight edges - only render when size is computed
    // (uses fixed pixel sizes to ensure edges stay within bounds)
    if (has_computed_size) {
      Size edge = h720(3.0f);
      float edge_px = resolve_to_logical_pixels(edge, screen_height, scaling, screen_height, screen_width);

      // Shadow edge top (spans full width)
      div(ctx, mk(entity, 1),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(w), edge})
              .with_absolute_position()
              .with_translate(0.0f, 0.0f)
              .with_custom_background(shadow_color)
              .with_skip_tabbing(true)
              .with_debug_name("frame_shadow_top"));

      // Shadow edge left (spans full height)
      div(ctx, mk(entity, 2),
          ComponentConfig{}
              .with_size(ComponentSize{edge, pixels(h)})
              .with_absolute_position()
              .with_translate(0.0f, 0.0f)
              .with_custom_background(shadow_color)
              .with_skip_tabbing(true)
              .with_debug_name("frame_shadow_left"));

      // Highlight edge bottom (spans full width)
      div(ctx, mk(entity, 3),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(w), edge})
              .with_absolute_position()
              .with_translate(0.0f, h - edge_px)
              .with_custom_background(highlight_color)
              .with_skip_tabbing(true)
              .with_debug_name("frame_highlight_bottom"));

      // Highlight edge right (spans full height)
      div(ctx, mk(entity, 4),
          ComponentConfig{}
              .with_size(ComponentSize{edge, pixels(h)})
              .with_absolute_position()
              .with_translate(w - edge_px, 0.0f)
              .with_custom_background(highlight_color)
              .with_skip_tabbing(true)
              .with_debug_name("frame_highlight_right"));
    }

    // Inner background
    Size inset = pixels(frame_thickness);
    div(ctx, mk(entity, 5),
        ComponentConfig{}
            .with_size(inset_fill(frame_thickness))
            .with_absolute_position()
            .with_translate(inset, inset)
            .with_custom_background(bg_color)
            .with_skip_tabbing(true)
            .with_debug_name("frame_bg"));
  }

  return ElementResult{false, entity};
}


} // namespace imm

} // namespace ui

} // namespace afterhours
