#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <chrono>
#include <fstream>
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

  bool has_label_child = !label_str.empty();
  if (has_label_child) {
    config_size = config_size.scale_x(0.5f);
    button_corners = RoundedCorners(button_corners).left_sharp();

    auto label = div(
        ctx, mk(entity),
        ComponentConfig::inherit_from(config, "dropdown_label")
            .with_size(config_size)
            .with_label(std::string(label_str))
            .with_color_usage(config.color_usage == Theme::Usage::Default
                ? Theme::Usage::None : config.color_usage)
            .with_rounded_corners(RoundedCorners(button_corners).right_sharp())
            .with_render_layer(config.render_layer + 0));
    label.ent().template addComponentIfMissing<InFocusCluster>();
  }

  // Index of the trigger button within the dropdown entity's children
  const size_t trigger_child_index = label_str.empty() ? 0 : 1;

  const bool drawn_indicator = !config.dropdown_closed_indicator.has_value() &&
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
          fmt::format("{}{}", std::string(options[opt]),
                      config.dropdown_closed_indicator.value_or(
                          ComponentConfig::DEFAULT_DROPDOWN_CLOSED));
    }
    ctx.set_focus(trigger.id);
  };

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
      drawn_indicator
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
  auto trigger_config = ComponentConfig::inherit_from(config, "option 1")
      .with_size(config_size)
      .with_label(main_button_label)
      .with_rounded_corners(button_corners)
      .with_render_layer(config.render_layer);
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
        ComponentConfig::inherit_from(config, "dropdown_value")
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
            .with_debug_name("dropdown_indicator")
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

  // When open, show options in a tray for arrow-key navigation
  if (dropdownState.on) {
    // Flip above the trigger when the tray would run off the bottom. Options
    // are uniform, so the height is known before layout.
    const RectangleType anchor = entity.template get<UIComponent>().rect();
    const float row_height = main_btn.cmp().height() > 0.f
        ? main_btn.cmp().height() : config.size.y_axis.value;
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

    auto options_tray =
        tray(ctx, mk(entity),
             ComponentConfig::inherit_from(config, "dropdown_options_tray")
                 .with_size(ComponentSize{percent(1.0f),
                                          pixels(tray_h)})
                 .with_overflow(Overflow::Scroll, Axis::Y)
                 .with_flex_direction(FlexDirection::Column)
                 .with_no_wrap()
                 .with_absolute_position()
                 .with_translate(pixels(placed.x - anchor.x),
                                 pixels(placed.y - anchor.y))
                 .with_render_layer(config.render_layer +
                                    overlay::OVERLAY_BASE));

    // Set tray selection to current option only when first opened
    if (!dropdownState.was_open_last_frame &&
        options_tray.ent().template has<HasTray>()) {
      options_tray.ent().template get<HasTray>().selection_index =
          static_cast<int>(dropdownState.last_option_clicked);
    }

    for (size_t i = 0; i < options.size(); ++i) {
      if (button(
              ctx, mk(options_tray.ent(), i),
              ComponentConfig::inherit_from(config,
                                            fmt::format("dropdown_opt_{}", i))
                  .with_size(ComponentSize{percent(1.0f), pixels(row_height)})
                  .with_label(std::string(options[i])))) {
        on_option_click(entity, i);
      }
    }

    // Move focus to tray when first opened
    if (!dropdownState.was_open_last_frame) {
      ctx.set_focus(options_tray.ent().id);
    }

    ctx.push_dismissal_layer(
        entity.id, options_tray.ent().id,
        std::remove_cvref_t<decltype(ctx)>::DismissalKind::Menu);
    const bool outside_press = dropdownState.was_open_last_frame &&
        ctx.dismissal_outside_press(
            entity.id, is_point_inside_entity_tree(entity.id, ctx.mouse.pos));
    if (ctx.dismissal_escape(entity.id) || outside_press) {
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

  div(ctx, mk(entity),
      ComponentConfig::inherit_from(config, "center_label")
          .with_size(ComponentSize{percent(label_ratio), config.size.y_axis})
          .with_label(std::string(options[navState.current_index()]))
          .with_color_usage(Theme::Usage::Primary)
          .with_rounded_corners(RoundedCorners().all_sharp())
          .with_skip_tabbing(true)
          .with_margin(Margin{}));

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
  init_component(ctx, ep_pair, config, ComponentType::TabContainer, false,
                 "tab_container");

  bool changed = false;

  size_t i = 0;
  for (const auto &label : tab_labels) {
    bool is_active = (i == active_tab);

    // Active tab: surface color with bold text
    // Inactive tab: slightly darkened background with muted text
    Color tab_bg =
        is_active ? ctx.theme.surface
                  : afterhours::colors::darken(ctx.theme.background, 0.92f);
    Color tab_text = is_active ? ctx.theme.font : ctx.theme.font_muted;

    // Active tab: bold accent underline (4px)
    // Inactive tab: subtle muted line to separate from content
    Color underline_color =
        is_active ? ctx.theme.accent
                  : afterhours::colors::darken(ctx.theme.background, 0.80f);
    float underline_h = is_active ? 4.0f : 1.0f;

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

    auto tab = button(ctx, mk(entity, i), tab_config);
    // Content-fit floor: never shrink a tab below its label width (+ padding).
    tab.ent().template get<UIComponent>().set_min_width(
        Size{Dim::Text, 0.f, 1.f});
    if (tab) {
      active_tab = i;
      changed = true;
    }

    ++i;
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
  if (!user_padding)
    config.with_padding(Padding::all(pixels(TRACK_PAD)));
  const Padding track_padding = config.padding;
  Size segment_height = config.size.y_axis;
  if (!user_padding && config.size.y_axis.dim == Dim::Pixels)
    segment_height =
        pixels(std::max(1.f, config.size.y_axis.value - TRACK_PAD * 2.f));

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
        ctx.theme.text_scale);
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

  // Resolve screen height for sizing
  float screen_height = 720.f;
  if (auto *pcr = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>()) {
    screen_height = static_cast<float>(pcr->current_resolution.height);
  }

  // Get frame thickness from border config or use responsive default
  Size frame_thickness_size = config.border_config.has_value()
                                  ? config.border_config->uniform_thickness()
                                  : h720(12.0f);
  float frame_thickness =
      resolve_to_pixels(frame_thickness_size, screen_height);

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
      float corner_size_px = resolve_to_pixels(corner_size, screen_height);
      float corner_offset_px = resolve_to_pixels(corner_offset, screen_height);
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
      float edge_px = resolve_to_pixels(edge, screen_height);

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
