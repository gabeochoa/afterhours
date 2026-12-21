#pragma once

// Menus: one anchored list, three entry points. dropdown_menu opens under a
// trigger button, context_menu opens at a point, popover anchors caller-drawn
// content. All share MenuItem and overlay::place, so flipping and dismissal
// behave the same everywhere.

#include <algorithm>
#include <cstddef>
#include <optional>
#include <source_location>
#include <string>
#include <vector>

#include "imm_components.h"
#include "overlay.h"

namespace afterhours {
namespace ui {
namespace imm {

enum class MenuMark { None, Check, Radio };

struct MenuItem {
  std::string label;
  std::string shortcut;      // right-aligned hint, e.g. "Cmd+S"
  bool separator = false;    // a rule; not selectable, ignores label
  bool disabled = false;
  MenuMark mark = MenuMark::None;
  bool checked = false;

  static MenuItem sep() {
    MenuItem m;
    m.separator = true;
    return m;
  }
  static MenuItem check(std::string label, bool checked,
                        std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.mark = MenuMark::Check;
    m.checked = checked;
    return m;
  }
  static MenuItem radio(std::string label, bool checked,
                        std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.mark = MenuMark::Radio;
    m.checked = checked;
    return m;
  }
};

// Result of a menu: index of the item chosen this frame, or -1.
inline constexpr int kNoMenuSelection = -1;

// Tracks the opening edge, panel, and focus to restore on dismissal.
struct HasMenuState : BaseComponent {
  bool was_open_last_frame = false;
  EntityID panel = -1;
  EntityHandle restore_focus = EntityHandle::invalid();
};

namespace detail {
template <typename Ctx>
bool dismiss_menu(Ctx &ctx, HasMenuState &state, bool open) {
  if (!state.was_open_last_frame) return !open;
  const bool inside = ctx.focus_in_subtree(state.panel);
  const bool outside_press = ctx.mouse.just_pressed &&
      !is_point_inside_entity_tree(state.panel, ctx.mouse.pos);
  using Action = std::remove_cvref_t<decltype(ctx.last_action)>;
  bool escape = false;
  if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
    escape = inside && ctx.pressed(Action::MenuBack);
  if (open && inside && !escape && !outside_press) return false;
  if (inside) ctx.restore_focus(state.restore_focus);
  state.was_open_last_frame = false;
  auto panel = UICollectionHolder::getEntityForID(state.panel);
  if (panel.valid()) panel.asE().template addComponentIfMissing<ShouldHide>();
  return true;
}

// Where a parent's children start, in screen space, as of the last layout:
// exactly the offset compute_rect_bounds adds to a child. An absolute child
// at (0, 0) lands here, so this is all a screen placement needs to become
// parent-relative -- no holder has to have been laid out last frame.
inline Vector2Type content_origin(const UIComponent &parent) {
  return {parent.computed_rel[Axis::X] + parent.computed_margin[Axis::left] +
              parent.computed_padd[Axis::left],
          parent.computed_rel[Axis::Y] + parent.computed_margin[Axis::top] +
              parent.computed_padd[Axis::top]};
}

// Focus anywhere in a subtree. A menu can use exact-id focus because focusing
// an item means choosing it, but a popover holds arbitrary controls and must
// survive focus landing on one of them.
//
// Walks UP from the focused element, not down from `id`. The tree is cleared
// and rebuilt every frame and a popover runs this check before its caller has
// re-added any content, so walking down would always see an empty subtree.
// ClearUIComponentChildren empties `children` but leaves `parent` intact.
// The upward walk lives on UIContext so the hover query shares it.
template <typename Ctx> bool focus_within(Ctx &ctx, EntityID id) {
  return ctx.focus_in_subtree(id);
}
} // namespace detail

// The shared list. `anchor` is what it opens against, in screen space.
// Returns the clicked index, or kNoMenuSelection.
template <typename Container>
int menu_list(HasUIContext auto &ctx, EntityParent ep_pair,
              const Container &items, const RectangleType &anchor, bool &open,
              overlay::Placement preferred = overlay::Placement::Below,
              ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  auto &state = entity.template addComponentIfMissing<HasMenuState>();

  // The menu's own entity is a zero-size holder: the list hangs off it and is
  // absolutely positioned, but it still needs a UIComponent to be a parent.
  // Built even while closed: the list's screen placement is converted
  // through this holder's rect, so the holder needs a laid out rect
  // before the first open or the list lands a parent offset away for
  // one frame and snaps back on the next.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, "menu_root")
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 "menu_root");

  if (!open || items.empty()) {
    detail::dismiss_menu(ctx, state, false);
    open = false;
    state.was_open_last_frame = false;
    return kNoMenuSelection;
  }

  const float item_h = config.size.y_axis.value > 0.f
                           ? config.size.y_axis.value
                           : default_component_size.y;
  const float width =
      config.size.x_axis.value > 0.f ? config.size.x_axis.value : anchor.width;

  float total_h = 0.f;
  size_t longest_shortcut = 0;
  bool any_marks = false;
  for (const auto &it : items) {
    total_h += it.separator ? item_h * 0.25f : item_h;
    longest_shortcut = std::max(longest_shortcut, it.shortcut.size());
    any_marks = any_marks || it.mark != MenuMark::None;
  }
  const float mark_col = any_marks ? item_h : 0.f;

  const float room = std::max(
      overlay::detail::room_for(overlay::Placement::Below, anchor,
                                ctx.screen_width, ctx.screen_height, 0.f),
      overlay::detail::room_for(overlay::Placement::Above, anchor,
                                ctx.screen_width, ctx.screen_height, 0.f));
  const float bounded_h = std::min(total_h, std::max(item_h, room));
  const bool bounded = bounded_h < total_h;

  // Gutter for the shortcuts. No font is reachable here, so a glyph is
  // approximated at half the row height -- over-wide is harmless since the
  // shortcut is right-aligned inside it. Half the menu is the ceiling: past
  // that the label has nowhere to go and truncating the shortcut is better.
  const float shortcut_pad = item_h * 0.25f;
  const float gutter =
      longest_shortcut == 0
          ? 0.f
          : std::min(width * 0.5f, static_cast<float>(longest_shortcut) *
                                           item_h * 0.3f +
                                       shortcut_pad * 2.f);

  const auto placed =
      overlay::place(anchor, width, bounded_h, ctx.screen_width,
                     ctx.screen_height, preferred);

  // with_absolute_position is relative to the IMMEDIATE parent, which for the
  // list is menu_root -- not menu_root's parent. Subtracting the latter leaves
  // menu_root's own offset in, and inside a dropdown holder that offset is the
  // trigger's height, so every menu lands one trigger too far along.
  const RectangleType root_rect = entity.template get<UIComponent>().rect();
  const float local_x = placed.x - root_rect.x;
  const float local_y = placed.y - root_rect.y;

  // The list is the panel: it owns the background, so rows sit flush and a
  // separator reads as a band on a continuous surface. Square, like everything
  // else in the menu -- a rounded panel shows through the last row whenever
  // that row is disabled, since disabled backgrounds are translucent.
  // A border draws inside the panel rect and layout does not inset children,
  // so without this the rows paint over three of its four edges.
  const float bw = config.border_config.has_value()
                       ? config.border_config->top.thickness.value
                       : 0.f;

  auto list_config =
      ComponentConfig::inherit_from(config, "menu_list")
          .with_background(Theme::Usage::Surface)
          .disable_rounded_corners()
          .with_padding(Padding::all(pixels(bw)))
          .with_size(ComponentSize{pixels(width),
                                   bounded ? pixels(bounded_h)
                                           : children(item_h)})
          .with_flex_direction(FlexDirection::Column)
          .with_no_wrap()
          .with_absolute_position(local_x, local_y)
          .with_render_layer(config.render_layer + overlay::OVERLAY_BASE);
  if (bounded)
    list_config.with_overflow(Overflow::Scroll, Axis::Y);
  auto list = tray(ctx, mk(entity), list_config);
  if (list.ent().template has<HasColor>())
    list.ent().template get<HasColor>().skip_hover_override = true;

  Size row_pad_left = spacing_to_size(Spacing::sm);
  Size row_pad_top = spacing_to_size(Spacing::sm);
  if (const auto *def = UIStylingDefaults::get().find_component_config(
          ComponentType::Button)) {
    if (def->padding.left.dim != Dim::None)
      row_pad_left = def->padding.left;
    if (def->padding.top.dim != Dim::None)
      row_pad_top = def->padding.top;
  }
  if (!config.padding_is_default) {
    if (config.padding.left.dim != Dim::None)
      row_pad_left = config.padding.left;
    if (config.padding.top.dim != Dim::None)
      row_pad_top = config.padding.top;
  }
  const auto scaling =
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const float row_pad = resolve_to_pixels(row_pad_left, ctx.screen_height,
                                          scaling, ctx.theme.ui_scale,
                                          ctx.screen_height);
  const float row_pad_y = resolve_to_pixels(row_pad_top, ctx.screen_height,
                                            scaling, ctx.theme.ui_scale,
                                            ctx.screen_height);

  int chosen = kNoMenuSelection;
  int index = 0;
  for (const auto &item : items) {
    if (item.separator) {
      // Transparent band: the list's surface shows through it, which is the
      // divider. A drawn rule would need to fit a band this thin, and the
      // theme's separator thickness is sized for full rows.
      div(ctx, mk(list.ent(), index),
          ComponentConfig::inherit_from(config, "menu_separator")
              .with_size(ComponentSize{percent(1.0f), pixels(item_h * 0.25f)})
              .disable_rounded_corners()
              .without_border()
              .with_transparent_bg()
              .with_skip_tabbing(true));
      index++;
      continue;
    }

    // Square rows: rounding each one carves notches out of the edge it shares
    // with its neighbour, which reads as a gap between them.
    auto row = ComponentConfig::inherit_from(
                   config, fmt::format("menu_item_{}", index))
                   .with_size(ComponentSize{percent(1.0f), pixels(item_h)})
                   .disable_rounded_corners()
                   .without_border()
                   .with_label(item.label)
                   .with_disabled(item.disabled);
    const bool caller_set_padding =
        config.padding_explicitly_set || config.padding.top.dim != Dim::None ||
        config.padding.left.dim != Dim::None ||
        config.padding.bottom.dim != Dim::None ||
        config.padding.right.dim != Dim::None;
    if (!config.padding_is_default && caller_set_padding)
      row.with_padding(config.padding);
    if (config.color_usage != Theme::Usage::Default &&
        config.color_usage != Theme::Usage::Custom)
      row.with_background(config.color_usage);
    if (config.hover_color.has_value())
      row.with_custom_hover_bg(*config.hover_color);
    if (config.text_color_usage != Theme::Usage::Default &&
        config.text_color_usage != Theme::Usage::Custom)
      row.with_text_color(config.text_color_usage);
    // Labels default to centred, which walks straight into the gutter.
    if (gutter > 0.f || any_marks)
      row.with_alignment(TextAlignment::Left);
    if (any_marks)
      row.with_text_inset(mark_col, 0.f);
    else if (row.label_alignment == TextAlignment::Left)
      row.with_text_inset(row_pad / ctx.theme.ui_scale, 0.f);
    if (item.disabled) {
      // The fill sits behind the label: a disabled row's own background is
      // muted to near-transparent and reads as a wide separator without it.
      const Color fill = colors::lighten(
          ctx.theme.from_usage(Theme::Usage::Surface), 0.06f);
      row.with_custom_background(colors::transparent())
          .with_on_draw_bg([fill](RectangleType r) {
            afterhours::draw_rectangle(r, fill);
          });
    }

    auto item_el = button(ctx, mk(list.ent(), index), row);
    if (item_el && !item.disabled)
      chosen = index;

    // Accessories are children of the row so they scroll with it. The scroll
    // measurement sums the list's own children, so anything hung on the list
    // at a row offset would double-count that row's height.
    if (!item.shortcut.empty()) {
      const bool highlighted =
          !item.disabled &&
          (ctx.mouse_was_in_subtree(item_el.ent().id) ||
           ctx.visual_focus_id == item_el.ent().id);
      div(ctx, mk(item_el.ent(), 1),
          ComponentConfig::inherit_from(config, "menu_shortcut")
              .with_size(ComponentSize{pixels(gutter - shortcut_pad),
                                       pixels(item_h)})
              .without_border()
              .with_transparent_bg()
              .with_absolute_position(width - gutter - bw - row_pad,
                                      -row_pad_y)
              .with_label(item.shortcut)
              .with_alignment(TextAlignment::Right)
              .with_custom_text_color(
                  highlighted
                      ? ctx.theme.from_usage(Theme::Usage::Font)
                      : config.custom_text_color.has_value()
                            ? *config.custom_text_color
                            : config.text_color_usage != Theme::Usage::Default
                                  ? ctx.theme.from_usage(
                                        config.text_color_usage)
                                  : ctx.theme.from_usage(
                                        Theme::Usage::FontMuted))
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer +
                                 overlay::OVERLAY_BASE + 1));
    }
    if (item.checked && item.mark != MenuMark::None) {
      const Color mark_color = ctx.theme.from_usage(
          item.disabled ? Theme::Usage::FontMuted : Theme::Usage::Font);
      const MenuMark mark = item.mark;
      div(ctx, mk(item_el.ent(), 2),
          ComponentConfig::inherit_from(config,
                                        fmt::format("menu_mark_{}", index))
              .with_size(ComponentSize{pixels(item_h), pixels(item_h)})
              .with_absolute_position(-row_pad, -row_pad_y)
              .without_border()
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer +
                                 overlay::OVERLAY_BASE + 1)
              .with_on_draw_fg([mark, mark_color](RectangleType r) {
                const float size = std::min(r.width, r.height) * 0.5f;
                const float x = r.x + (r.width - size) * 0.5f;
                const float y = r.y + (r.height - size) * 0.5f;
                if (mark == MenuMark::Check) {
                  afterhours::draw_line_ex({x + size * 0.20f, y + size * 0.50f},
                                             {x + size * 0.43f, y + size * 0.73f},
                                             size / 11.f, mark_color);
                  afterhours::draw_line_ex({x + size * 0.43f, y + size * 0.73f},
                                             {x + size * 0.82f, y + size * 0.25f},
                                             size / 11.f, mark_color);
                } else {
                  afterhours::draw_circle_v(
                      {r.x + r.width * 0.5f, r.y + r.height * 0.5f},
                      size * 0.22f, mark_color);
                }
              }));
    }
    index++;
  }

  state.panel = list.ent().id;
  if (!state.was_open_last_frame) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  }
  if (chosen != kNoMenuSelection) open = false;
  if (detail::dismiss_menu(ctx, state, open)) open = false;
  state.was_open_last_frame = open;

  return chosen;
}

// Trigger button plus a menu beneath it.
template <typename Container>
int dropdown_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                  const std::string &label, const Container &items, bool &open,
                  ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  // Container for the trigger + the menu. Uses the caller's config rather than
  // inherit_from, which drops position -- the holder is what gets placed, and
  // the menu anchors to its rect.
  ComponentConfig holder = config;
  holder.with_debug_name("dropdown_menu");
  init_component(ctx, ep_pair, holder, ComponentType::Div, false,
                 "dropdown_menu");

  // Square too: an open menu butts straight up against the trigger, and a
  // rounded trigger notches that seam.
  if (button(ctx, mk(entity, 0),
             ComponentConfig::inherit_from(config, "dropdown_menu_trigger")
                 .with_size(ComponentSize{percent(1.0f), config.size.y_axis})
                 .disable_rounded_corners()
                 .with_label(label)))
    open = !open;

  const RectangleType anchor = entity.template get<UIComponent>().rect();
  return menu_list(ctx, mk(entity, 1), items, anchor, open,
                   overlay::Placement::Below, config);
}

// A menu at a point, for right-click. `at` is in screen space.
template <typename Container>
int context_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                 const Container &items, const Vector2Type &at, bool &open,
                 ComponentConfig config = ComponentConfig()) {
  const RectangleType anchor{at.x, at.y, 0.f, 0.f};
  return menu_list(ctx, ep_pair, items, anchor, open,
                   overlay::Placement::Below, config);
}

// An anchored panel whose contents the caller draws. Same placement and
// dismissal as a menu; the difference is what closes it -- see focus_within.
//
//   auto pop = popover(ctx, mk(entity), anchor, open, Placement::Below,
//                      ComponentConfig{}.with_size({pixels(220),
//                                                   pixels(140)}));
//   if (pop)
//     button(ctx, mk(pop.ent(), 0), ComponentConfig{}.with_label("Apply"));
//
// Returns the panel, falsy when closed, so the body only runs when open.
inline ElementResult
popover(HasUIContext auto &ctx, EntityParent ep_pair,
        const RectangleType &anchor, bool &open,
        overlay::Placement preferred = overlay::Placement::Below,
        ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  const bool was_open =
      entity.template has<HasMenuState>() &&
      entity.template get<HasMenuState>().was_open_last_frame;
  // Steady closed builds nothing. The holder used to be built here so it
  // would have a laid-out rect by the first open, which made every closed
  // popover on the screen pay a component init per frame for a placement
  // the parent's own rect already answers (below). What this spelling
  // cannot undo is the caller's mk(), which resolved and stamped the entity
  // before open was ever looked at; the PopoverHistory spelling below is
  // the one that mints nothing.
  if (!open && !was_open) return ElementResult{false, entity};
  auto &state = entity.template addComponentIfMissing<HasMenuState>();

  // A zero-size holder pinned to the parent's content origin, absolute so
  // the flow around it -- siblings, gaps, justification -- cannot move it.
  // That is what makes its position knowable on the frame it first exists.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, "popover_root")
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .with_padding(Padding::all(pixels(0.f)))
          .with_margin(Margin::all(pixels(0.f)))
          .with_absolute_position(0.f, 0.f)
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 "popover_root");

  const bool dismissed = detail::dismiss_menu(ctx, state, open);
  const bool final_frame = dismissed && open && was_open;
  if (dismissed && !final_frame) {
    open = false;
    return ElementResult{false, entity};
  }
  if (final_frame) open = false;

  const float width =
      config.size.x_axis.value > 0.f ? config.size.x_axis.value : anchor.width;
  const float height = config.size.y_axis.value > 0.f
                           ? config.size.y_axis.value
                           : default_component_size.y;

  const auto placed = overlay::place(anchor, width, height, ctx.screen_width,
                                     ctx.screen_height, preferred);

  // Parent-relative, against where the holder sits. The holder is absolute
  // at the parent's content origin, and the parent is built every frame, so
  // its last layout answers this on the first open too. Same staleness the
  // holder rect had: a parent that moves this frame is read where it was.
  const Vector2Type root_at =
      detail::content_origin(parent.template get<UIComponent>());

  auto panel =
      tray(ctx, mk(entity),
           ComponentConfig::inherit_from(
               config, config.debug_name.empty() ? "popover_panel"
                                                 : config.debug_name)
               .with_background(Theme::Usage::Surface)
               .with_size(ComponentSize{pixels(width), pixels(height)})
               .with_flex_direction(FlexDirection::Column)
               .with_absolute_position(placed.x - root_at.x,
                                       placed.y - root_at.y)
               .with_render_layer(config.render_layer +
                                  overlay::OVERLAY_BASE));
  if (panel.ent().template has<HasColor>())
    panel.ent().template get<HasColor>().skip_hover_override = true;

  state.panel = panel.ent().id;
  if (!was_open) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  }
  state.was_open_last_frame = open;

  return ElementResult{true, panel.ent()};
}


// What a popover remembers between frames when the caller owns it: whether
// it was open, which is the only thing the closed path ever needed the
// entity for. One per popover, not shared.
struct PopoverHistory {
  bool was_open = false;
};

// A popover that mints nothing while closed.
//
// The spelling above takes an EntityParent, so mk() has already resolved,
// created and stamped an entity by the time `open` is read -- a screen with
// five closed pickers retains five entities and retirement can never take
// them, because they are built every frame. Hanabi worked around it by
// guarding the call with its own was-open bool and returning before mk,
// which is this, in the library: parent and slot instead of a resolved
// pair, and the history that says whether a closed call is a transition.
//
//   PopoverHistory history;  // in the app state, beside `open`
//   if (auto pop = popover(ctx, parent, 3200, history, anchor, open))
//     button(ctx, mk(pop->ent(), 0), ...);
//
// Nullopt whenever the body should not run: steady closed (nothing minted,
// nothing looked up), and the caller's own close, which does run once to
// restore focus and reset the menu state. A dismissal still returns the
// panel for its final frame, so a click recorded inside it is delivered
// before it closes, exactly as above.
inline std::optional<ElementResult> popover(
    HasUIContext auto &ctx, Entity &parent, EntityID slot,
    PopoverHistory &history, const RectangleType &anchor, bool &open,
    overlay::Placement preferred = overlay::Placement::Below,
    ComponentConfig config = ComponentConfig(),
    const std::source_location location = std::source_location::current()) {
  if (!open && !history.was_open)
    return std::nullopt;
  ElementResult panel = popover(ctx, mk(parent, slot, location), anchor, open,
                                preferred, config);
  // `open` as the call left it, not as it arrived: a dismissal's final
  // frame closes it and resets the state, so there is no transition left
  // to run next frame. A body that sets open = false after this returns
  // leaves the history true, which is what makes its transition run.
  history.was_open = open;
  if (!panel)
    return std::nullopt;
  return panel;
}

} // namespace imm
} // namespace ui
} // namespace afterhours
