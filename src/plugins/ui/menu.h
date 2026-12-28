#pragma once

// Menus: one anchored list, three entry points. dropdown_menu opens under a
// trigger button, context_menu opens at a point, popover anchors caller-drawn
// content. All share MenuItem and overlay::place, so flipping and dismissal
// behave the same everywhere.

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../animation/store.h"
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

// Opt-in presence for a menu or popover. Menus are quick things, so the
// durations are reveal's 200ms in and 150ms out rather than a dialog's, and
// the panel grows from the anchor that opened it. Passing nothing keeps
// today's pop-in and instant dismissal exactly.
struct MenuMotion {
  float enter_seconds = 0.20f;
  float exit_seconds = 0.15f;
  float from_scale = 0.96f;
};

// Tracks the opening edge, panel, and focus to restore on dismissal.
struct HasMenuState : BaseComponent {
  bool was_open_last_frame = false;
  EntityID panel = -1;
  EntityHandle restore_focus = EntityHandle::invalid();
  std::optional<MenuMotion> motion_cfg;
  motion::Track<float> presence;
  // Closed, but still on screen: the caller keeps emitting it (for a
  // popover that includes its own content, which is the only way immediate
  // mode can draw an exit at all) and nothing in it can be chosen.
  bool exiting = false;
};

namespace detail {
// A menu measures itself before layout, so it has to resolve the caller's
// size rather than read its number: h720(28) carries 28/720, and
// design_px(28) means 28 only on a full-size stage. Logical, because the
// result goes back in as pixels().
inline float menu_px(HasUIContext auto &ctx, const ComponentConfig &config,
                     const Size &size, float fallback) {
  if (!resolves_without_tree(size.dim) || size.value <= 0.f)
    return fallback;
  return resolve_to_logical_pixels(
      size, ctx.screen_height,
      config.scaling_mode.value_or(
          ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode)),
      ctx.screen_height, ctx.screen_width);
}

inline void hide_panel(HasMenuState &state) {
  auto panel = UICollectionHolder::getEntityForID(state.panel);
  if (panel.valid()) panel.asE().template addComponentIfMissing<ShouldHide>();
}
template <typename Ctx>
bool dismiss_menu(Ctx &ctx, HasMenuState &state, bool open,
                  bool keep_panel = false) {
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
  if (!keep_panel) hide_panel(state);
  return true;
}
inline motion::Mode menu_mode(float seconds) {
  if (motion::is_reduced()) seconds = std::min(seconds, 0.15f);
  return motion::ease(std::max(seconds, 0.f), motion::ease_out_strong());
}
// One frame of the presence clock, at the top of the widget. Menus aren't
// in a system, so ctx.dt is the only clock they have; scaled_dt is what
// makes a pause pause them too.
inline void advance_presence(float dt, HasMenuState &state) {
  if (!state.motion_cfg) return;
  state.presence.advance(motion::scaled_dt(dt));
  if (state.exiting && !state.presence.active()) {
    state.exiting = false;
    hide_panel(state);
  }
}
inline void begin_enter(HasMenuState &state) {
  if (!state.motion_cfg) return;
  const bool resumed = state.exiting && state.presence.started();
  state.exiting = false;
  state.presence.reduced_fade(true);
  if (motion::is_instant()) { state.presence.from(1.f); return; }
  if (!resumed) state.presence.from(0.f);
  state.presence.to(1.f, menu_mode(state.motion_cfg->enter_seconds));
}
inline void begin_exit(HasMenuState &state) {
  if (!state.motion_cfg || motion::is_instant()) {
    state.exiting = false;
    hide_panel(state);
    return;
  }
  state.exiting = true;
  state.presence.reduced_fade(true);
  if (!state.presence.started()) state.presence.from(1.f);
  state.presence.to(0.f, menu_mode(state.motion_cfg->exit_seconds));
}
inline float presence_of(const HasMenuState &state) {
  return state.presence.started()
             ? std::clamp(state.presence.value(), 0.f, 1.f)
             : 1.f;
}
// Fade, and on the way in a grow from the anchor. The origin is the
// anchor's own centre clamped into the panel, not the middle of the edge
// it landed on, so a menu clamped against the screen edge still grows out
// of the button that opened it. The exit only fades: shrinking a menu the
// user has already dismissed draws the eye back to it.
inline void apply_presence(Entity &panel, const HasMenuState &state,
                           const RectangleType &anchor,
                           const overlay::Placed &placed, float w, float h) {
  if (!state.motion_cfg) return;
  const float presence = presence_of(state);
  panel.template addComponentIfMissing<HasOpacity>().value = presence;
  auto &mods = panel.template addComponentIfMissing<HasUIModifiers>();
  const auto clamp01 = [](float v) { return std::clamp(v, 0.f, 1.f); };
  const float ax = w > 0.f ? clamp01((anchor.x + anchor.width / 2.f - placed.x) / w) : .5f;
  const float ay = h > 0.f ? clamp01((anchor.y + anchor.height / 2.f - placed.y) / h) : .5f;
  using P = overlay::Placement;
  mods.origin_x = placed.used == P::Right ? 0.f : placed.used == P::Left ? 1.f : ax;
  mods.origin_y = placed.used == P::Below ? 0.f : placed.used == P::Above ? 1.f : ay;
  mods.scale = (state.exiting || motion::is_reduced())
                   ? 1.f
                   : 1.f - (1.f - presence) *
                               (1.f - state.motion_cfg->from_scale);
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
              ComponentConfig config = ComponentConfig(),
              std::optional<MenuMotion> motion_cfg = std::nullopt) {
  auto [entity, parent] = deref(ep_pair);
  auto &state = entity.template addComponentIfMissing<HasMenuState>();
  if (motion_cfg) state.motion_cfg = motion_cfg;
  detail::advance_presence(ctx.dt, state);

  // The menu's own entity is a zero-size holder: the list hangs off it and is
  // absolutely positioned, but it still needs a UIComponent to be a parent.
  // Built even while closed: the list's screen placement is converted
  // through this holder's rect, so the holder needs a laid out rect
  // before the first open or the list lands a parent offset away for
  // one frame and snaps back on the next.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, config.part_name("menu_root"))
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 config.part_name("menu_root"));

  bool exiting_frame = state.exiting;
  if (!open && !items.empty() && state.motion_cfg &&
      state.was_open_last_frame && !state.exiting) {
    detail::dismiss_menu(ctx, state, false, true);
    detail::begin_exit(state);
    exiting_frame = state.exiting;
  }
  if ((!open && !exiting_frame) || items.empty()) {
    detail::dismiss_menu(ctx, state, false);
    state.exiting = false;
    open = false;
    state.was_open_last_frame = false;
    return kNoMenuSelection;
  }
  if (open && !state.was_open_last_frame) detail::begin_enter(state);
  if (exiting_frame) config.with_skip_tabbing(true);

  const float item_h =
      detail::menu_px(ctx, config, config.size.y_axis, default_component_size.y);
  const float width =
      detail::menu_px(ctx, config, config.size.x_axis, anchor.width);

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
                       ? detail::menu_px(ctx, config,
                                         config.border_config->top.thickness,
                                         0.f)
                       : 0.f;

  auto list_config =
      ComponentConfig::inherit_from(config, config.part_name("menu_list"))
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
  if (exiting_frame)
    list_config.with_inert(); // fading out isn't a thing to click or read
  auto list = tray(ctx, mk(entity), list_config);
  if (list.ent().template has<HasColor>())
    list.ent().template get<HasColor>().skip_hover_override = true;
  detail::apply_presence(list.ent(), state, anchor, placed, width, bounded_h);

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
                                          ctx.screen_height, ctx.screen_width);
  const float row_pad_y = resolve_to_pixels(row_pad_top, ctx.screen_height,
                                            scaling, ctx.theme.ui_scale,
                                            ctx.screen_height,
                                            ctx.screen_width);

  int chosen = kNoMenuSelection;
  int index = 0;
  for (const auto &item : items) {
    if (item.separator) {
      // Transparent band: the list's surface shows through it, which is the
      // divider. A drawn rule would need to fit a band this thin, and the
      // theme's separator thickness is sized for full rows.
      div(ctx, mk(list.ent(), index),
          ComponentConfig::inherit_from(config, config.part_name("menu_separator"))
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
                   config, config.part_name(fmt::format("menu_item_{}", index)))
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
          ComponentConfig::inherit_from(config, config.part_name("menu_shortcut"))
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
      // The same drawn check the checkbox draws, so it takes the same
      // style. A disabled row keeps its muted colour whatever was asked
      // for, because that muting is the state.
      const CheckboxMarkStyle mark_style =
          config.checkbox_mark_style.value_or(CheckboxMarkStyle{});
      const Color mark_color = item.disabled
          ? ctx.theme.from_usage(Theme::Usage::FontMuted)
          : mark_style.color.value_or(ctx.theme.from_usage(Theme::Usage::Font));
      const MenuMark mark = item.mark;
      div(ctx, mk(item_el.ent(), 2),
          ComponentConfig::inherit_from(config,
                                        config.part_name(fmt::format("menu_mark_{}", index)))
              .with_size(ComponentSize{pixels(item_h), pixels(item_h)})
              .with_absolute_position(-row_pad, -row_pad_y)
              .without_border()
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer +
                                 overlay::OVERLAY_BASE + 1)
              .with_on_draw_fg([mark, mark_color, mark_style](RectangleType r) {
                const float size = std::min(r.width, r.height) *
                                   std::clamp(mark_style.size_fraction, 0.f, 1.f);
                const float thickness =
                    std::max(0.f, mark_style.thickness.value_or(size / 11.f));
                const float x = r.x + (r.width - size) * 0.5f;
                const float y = r.y + (r.height - size) * 0.5f;
                if (mark == MenuMark::Check) {
                  afterhours::draw_line_ex({x + size * 0.20f, y + size * 0.50f},
                                             {x + size * 0.43f, y + size * 0.73f},
                                             thickness, mark_color);
                  afterhours::draw_line_ex({x + size * 0.43f, y + size * 0.73f},
                                             {x + size * 0.82f, y + size * 0.25f},
                                             thickness, mark_color);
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
  if (exiting_frame) return kNoMenuSelection;
  if (!state.was_open_last_frame) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  }
  if (chosen != kNoMenuSelection) open = false;
  if (detail::dismiss_menu(ctx, state, open, state.motion_cfg.has_value())) {
    open = false;
    // Choosing something is the answer, so the menu goes now rather than
    // lingering over whatever the choice just did. Being dismissed from
    // outside isn't an answer, and that one fades.
    if (chosen != kNoMenuSelection) {
      state.exiting = false;
      if (state.motion_cfg) detail::hide_panel(state);
    } else {
      detail::begin_exit(state);
    }
  }
  state.was_open_last_frame = open;

  return chosen;
}

// Trigger button plus a menu beneath it.
template <typename Container>
int dropdown_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                  const std::string &label, const Container &items, bool &open,
                  ComponentConfig config = ComponentConfig(),
                  std::optional<MenuMotion> motion_cfg = std::nullopt) {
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
             ComponentConfig::inherit_from(config, config.part_name("dropdown_menu_trigger"))
                 .with_size(ComponentSize{percent(1.0f), config.size.y_axis})
                 .disable_rounded_corners()
                 .with_label(label)))
    open = !open;

  const RectangleType anchor = entity.template get<UIComponent>().rect();
  return menu_list(ctx, mk(entity, 1), items, anchor, open,
                   overlay::Placement::Below, config, motion_cfg);
}

// A menu at a point, for right-click. `at` is in screen space.
template <typename Container>
int context_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                 const Container &items, const Vector2Type &at, bool &open,
                 ComponentConfig config = ComponentConfig(),
                 std::optional<MenuMotion> motion_cfg = std::nullopt) {
  const RectangleType anchor{at.x, at.y, 0.f, 0.f};
  return menu_list(ctx, ep_pair, items, anchor, open,
                   overlay::Placement::Below, config, motion_cfg);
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
        ComponentConfig config = ComponentConfig(),
        std::optional<MenuMotion> motion_cfg = std::nullopt) {
  auto [entity, parent] = deref(ep_pair);

  // Built even while closed, like menu_root: the panel's screen
  // placement is converted through this holder's rect, so the holder
  // needs a laid out rect before the first open.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, config.part_name("popover_root"))
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 config.part_name("popover_root"));

  // A closed popover creates no state at all, which a test holds us to, so
  // the motion config only lands once there's something to move.
  if (entity.template has<HasMenuState>()) {
    auto &existing = entity.template get<HasMenuState>();
    if (motion_cfg) existing.motion_cfg = motion_cfg;
    detail::advance_presence(ctx.dt, existing);
  }
  const bool was_open =
      entity.template has<HasMenuState>() &&
      entity.template get<HasMenuState>().was_open_last_frame;
  const bool was_exiting = entity.template has<HasMenuState>() &&
                           entity.template get<HasMenuState>().exiting;
  if (!open && !was_open && !was_exiting)
    return ElementResult{false, entity};
  auto &state = entity.template addComponentIfMissing<HasMenuState>();
  if (motion_cfg) state.motion_cfg = motion_cfg;

  if (open && !was_open) detail::begin_enter(state);
  const bool dismissed =
      !was_exiting &&
      detail::dismiss_menu(ctx, state, open, state.motion_cfg.has_value());
  if (dismissed && state.motion_cfg && was_open) {
    // The pending click still gets delivered, because the body keeps
    // running for the whole fade rather than one final frame.
    open = false;
    detail::begin_exit(state);
    if (!state.exiting) return ElementResult{false, entity};
  } else if (dismissed) {
    const bool final_frame = open && was_open;
    if (!final_frame) {
      open = false;
      return ElementResult{false, entity};
    }
    open = false;
  }

  const float width =
      detail::menu_px(ctx, config, config.size.x_axis, anchor.width);
  const float height =
      detail::menu_px(ctx, config, config.size.y_axis, default_component_size.y);

  const auto placed = overlay::place(anchor, width, height, ctx.screen_width,
                                     ctx.screen_height, preferred);

  // Parent-relative, against popover_root itself -- see the same conversion in
  // menu_list for why its parent is the wrong thing to subtract.
  const RectangleType root_rect = entity.template get<UIComponent>().rect();

  auto panel_config =
      ComponentConfig::inherit_from(
          config, config.debug_name.empty() ? "popover_panel"
                                            : config.debug_name)
          .with_background(Theme::Usage::Surface)
          .with_size(ComponentSize{pixels(width), pixels(height)})
          .with_flex_direction(FlexDirection::Column)
          .with_absolute_position(placed.x - root_rect.x,
                                  placed.y - root_rect.y)
          .with_render_layer(config.render_layer + overlay::OVERLAY_BASE);
  if (state.exiting)
    panel_config.with_inert();
  auto panel = tray(ctx, mk(entity), panel_config);
  if (panel.ent().template has<HasColor>())
    panel.ent().template get<HasColor>().skip_hover_override = true;
  detail::apply_presence(panel.ent(), state, anchor, placed, width, height);

  state.panel = panel.ent().id;
  if (!was_open && open) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  }
  state.was_open_last_frame = open;

  return ElementResult{true, panel.ent()};
}

} // namespace imm
} // namespace ui
} // namespace afterhours
