#pragma once

// Menus: one anchored list, three entry points. dropdown_menu opens under a
// trigger button, context_menu opens at a point, popover anchors caller-drawn
// content. All share MenuItem and overlay::place, so flipping and dismissal
// behave the same everywhere. Children on a MenuItem open that same list
// beside the row, as deep as the tree goes.

#include <algorithm>
#include <cstddef>
#include <span>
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
  // By value, so the tree can't cycle. Separators ignore them.
  std::vector<MenuItem> children{};

  bool has_submenu() const { return !separator && !children.empty(); }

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
  static MenuItem submenu(std::string label, std::vector<MenuItem> children,
                          std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.children = std::move(children);
    return m;
  }
};

// Result of a menu: index of the item chosen this frame, or -1.
inline constexpr int kNoMenuSelection = -1;

// One index per level; empty means nothing chosen. Indices count
// separators and disabled rows, as the plain int always has.
struct MenuSelection {
  std::vector<int> path;

  explicit operator bool() const { return !path.empty(); }

  // nullptr if nothing was chosen or the tree shrank under the path.
  template <typename Container>
  const MenuItem *item_in(const Container &items) const {
    std::span<const MenuItem> level(items);
    const MenuItem *chosen = nullptr;
    for (int index : path) {
      if (index < 0 || static_cast<size_t>(index) >= level.size())
        return nullptr;
      chosen = &level[static_cast<size_t>(index)];
      level = chosen->children;
    }
    return chosen;
  }
};

// Opening is immediate; only closing or switching waits, so a diagonal
// trip into the submenu doesn't lose it crossing the rows below.
inline constexpr float kMenuSubmenuHoverGraceSeconds = 0.25f;

// `panel` stays the top panel, which is all a popover has.
struct HasMenuState : BaseComponent {
  bool was_open_last_frame = false;
  EntityID panel = -1;
  EntityHandle restore_focus = EntityHandle::invalid();
  // One chain, never branches: open_path[0] opened panels[1].
  std::vector<int> open_path;
  std::vector<EntityID> panels;
  // By depth across closes too, so a reopened level can reset its tray.
  std::vector<EntityID> panel_cache;
  // Last build's rows (-1 for a separator): input resolves after a frame
  // is built, so the next one reads it back through these ids.
  std::vector<std::vector<EntityID>> rows;
  std::vector<int> selections; // selected item index per level, -1 for none
  // The row hover would close or switch on, and how long it's rested there.
  int hover_depth = -1;
  int hover_index = -1;
  float hover_elapsed = 0.f;
  // Hover reads last frame's hot entity, so remember last frame's movement
  // too, or a parked pointer fights the keyboard.
  bool pointer_moved = false;
  input::MousePosition last_pointer{-1.f, -1.f};
};

namespace detail {
// Ids get reused, so a cached one must still name a tray under this root.
inline Entity *live_menu_panel(EntityID id, EntityID root) {
  auto opt = UICollectionHolder::getEntityForID(id);
  if (!opt.valid())
    return nullptr;
  Entity &e = opt.asE();
  if (!e.template has<UIComponent>() || !e.template has<HasTray>() ||
      e.template get<UIComponent>().parent != root)
    return nullptr;
  return &e;
}

inline void clear_menu_hover(HasMenuState &state) {
  state.hover_depth = -1;
  state.hover_index = -1;
  state.hover_elapsed = 0.f;
}

inline void clear_menu_chain(HasMenuState &state) {
  state.open_path.clear();
  state.panels.clear();
  state.rows.clear();
  state.selections.clear();
  clear_menu_hover(state);
  state.pointer_moved = false;
}

template <typename Ctx>
bool dismiss_menu(Ctx &ctx, HasMenuState &state, bool open) {
  if (!state.was_open_last_frame) return !open;
  // Panels are siblings, so ask the whole chain about focus and presses.
  // A child would inherit the scrolling panel's clip.
  const std::vector<EntityID> panels =
      state.panels.empty() ? std::vector<EntityID>{state.panel} : state.panels;
  const bool inside = std::any_of(panels.begin(), panels.end(),
                                  [&](EntityID panel) {
                                    return ctx.focus_in_subtree(panel);
                                  });
  const bool outside_press =
      ctx.mouse.just_pressed &&
      std::none_of(panels.begin(), panels.end(), [&](EntityID panel) {
        return is_point_inside_entity_tree(panel, ctx.mouse.pos);
      });
  using Action = std::remove_cvref_t<decltype(ctx.last_action)>;
  bool escape = false;
  if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
    escape = inside && ctx.pressed(Action::MenuBack);
  if (open && inside && !escape && !outside_press) return false;
  if (inside) ctx.restore_focus(state.restore_focus);
  state.was_open_last_frame = false;
  for (EntityID id : panels) {
    auto panel = UICollectionHolder::getEntityForID(id);
    if (panel.valid()) panel.asE().template addComponentIfMissing<ShouldHide>();
  }
  clear_menu_chain(state);
  return true;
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

// Callers validate the path first.
inline std::span<const MenuItem>
menu_items_at(std::span<const MenuItem> top, const std::vector<int> &path,
              int depth) {
  std::span<const MenuItem> level = top;
  for (int d = 0; d < depth; d++)
    level = level[static_cast<size_t>(path[static_cast<size_t>(d)])].children;
  return level;
}

// Must agree with HandleTrayNavigation's click-listener list.
inline std::vector<int> navigable_menu_rows(std::span<const MenuItem> items) {
  std::vector<int> out;
  for (size_t i = 0; i < items.size(); i++)
    if (!items[i].separator && !items[i].disabled)
      out.push_back(static_cast<int>(i));
  return out;
}

inline int selected_menu_row(Entity *panel, std::span<const MenuItem> items) {
  const auto rows = navigable_menu_rows(items);
  if (rows.empty())
    return -1;
  const int index =
      panel ? panel->template get<HasTray>().selection_index : 0;
  return rows[static_cast<size_t>(
      std::clamp(index, 0, static_cast<int>(rows.size()) - 1))];
}

inline void select_menu_row(Entity *panel, std::span<const MenuItem> items,
                            int index) {
  if (!panel)
    return;
  const auto rows = navigable_menu_rows(items);
  const auto it = std::find(rows.begin(), rows.end(), index);
  if (it != rows.end())
    panel->template get<HasTray>().selection_index =
        static_cast<int>(it - rows.begin());
}

// One entity per depth, reused: reset it or branches inherit selection.
inline void reset_menu_panel(HasMenuState &state, EntityID root, int depth) {
  if (depth < 0 || static_cast<size_t>(depth) >= state.panel_cache.size())
    return;
  Entity *panel =
      live_menu_panel(state.panel_cache[static_cast<size_t>(depth)], root);
  if (!panel)
    return;
  auto &tray = panel->template get<HasTray>();
  tray.selection_index = 0;
  tray.navigation_delta = 0;
  tray.repeat_timer = 0.f;
  tray.was_held = false;
  if (panel->template has<HasScrollView>()) {
    auto &scroll = panel->template get<HasScrollView>();
    scroll.scroll_offset = {};
    scroll.scroll_target = {};
  }
}

struct MenuFrameDecision {
  MenuSelection chosen;
  bool close_all = false;
  int pending_focus_depth = -1;
  FocusSource pending_focus_source = FocusSource::Explicit;
};

// Decide before building, from last frame's resolved input. An imm panel
// can't be built twice in a frame without duplicating its children.
template <typename Ctx>
MenuFrameDecision decide_menu_frame(Ctx &ctx, HasMenuState &state,
                                    EntityID root,
                                    std::span<const MenuItem> top,
                                    bool pointer_moved) {
  MenuFrameDecision out;
  if (!state.was_open_last_frame || state.panels.empty())
    return out;
  const auto focused_panel_depth = [&] {
    int depth = -1;
    for (size_t d = 0; d < state.panels.size(); d++)
      if (ctx.focus_in_subtree(state.panels[d]))
        depth = static_cast<int>(d);
    return depth;
  };
  const auto open_at = [&](int depth, int index) {
    state.open_path.resize(static_cast<size_t>(depth));
    state.open_path.push_back(index);
  };

  // Items are rebuilt every frame; truncate a path that stops naming a parent.
  {
    const int focused_before = focused_panel_depth();
    std::span<const MenuItem> level = top;
    size_t valid = 0;
    for (int index : state.open_path) {
      if (index < 0 || static_cast<size_t>(index) >= level.size())
        break;
      const MenuItem &item = level[static_cast<size_t>(index)];
      if (!item.has_submenu() || item.disabled)
        break;
      level = item.children;
      valid++;
    }
    state.open_path.resize(valid);
    const size_t levels =
        std::min(state.panels.size(), valid + 1);
    state.panels.resize(levels);
    state.rows.resize(std::min(state.rows.size(), levels));
    state.selections.resize(std::min(state.selections.size(), levels));
    if (state.hover_depth >= static_cast<int>(levels))
      clear_menu_hover(state);
    // Repair focus here, or the menu reads its truncation as focus loss.
    if (focused_before >= static_cast<int>(levels) && !state.panels.empty())
      ctx.set_focus(state.panels.back(), FocusSource::Explicit);
  }
  const std::vector<int> before = state.open_path;

  int focused_depth = focused_panel_depth();

  const auto row_at = [&](EntityID id, int &depth, int &index) {
    for (size_t d = 0; d < state.rows.size(); d++)
      for (size_t i = 0; i < state.rows[d].size(); i++)
        if (id >= 0 && state.rows[d][i] == id) {
          depth = static_cast<int>(d);
          index = static_cast<int>(i);
          return true;
        }
    return false;
  };
  // A row is only ours while it still hangs under the panel we built it in.
  const auto live_row = [&](int depth, int index) -> Entity * {
    if (depth < 0 || index < 0 ||
        static_cast<size_t>(depth) >= state.rows.size() ||
        static_cast<size_t>(index) >=
            state.rows[static_cast<size_t>(depth)].size())
      return nullptr;
    auto opt = UICollectionHolder::getEntityForID(
        state.rows[static_cast<size_t>(depth)][static_cast<size_t>(index)]);
    if (!opt.valid() || !opt.asE().template has<UIComponent>() ||
        opt.asE().template get<UIComponent>().parent !=
            state.panels[static_cast<size_t>(depth)])
      return nullptr;
    return &opt.asE();
  };

  // Presses come first, even in a level this Escape would close.
  int pressed_depth = -1, pressed_index = -1;
  for (size_t d = 0; d < state.rows.size(); d++) {
    const auto items = menu_items_at(top, state.open_path, static_cast<int>(d));
    for (size_t i = 0; i < state.rows[d].size() && i < items.size(); i++) {
      Entity *row = live_row(static_cast<int>(d), static_cast<int>(i));
      if (row && row->template has<HasClickListener>() &&
          row->template get<HasClickListener>().down &&
          !items[i].separator && !items[i].disabled) {
        pressed_depth = static_cast<int>(d);
        pressed_index = static_cast<int>(i);
      }
    }
  }
  if (pressed_depth >= 0) {
    const auto items = menu_items_at(top, state.open_path, pressed_depth);
    const MenuItem &item = items[static_cast<size_t>(pressed_index)];
    clear_menu_hover(state);
    if (item.has_submenu()) {
      // A parent moves in; it doesn't toggle.
      const bool by_pointer =
          ctx.focus_id ==
          state.rows[static_cast<size_t>(pressed_depth)]
                    [static_cast<size_t>(pressed_index)];
      open_at(pressed_depth, pressed_index);
      if (focused_depth >= 0)
        out.pending_focus_depth = pressed_depth + 1;
      out.pending_focus_source =
          by_pointer ? FocusSource::Pointer : FocusSource::Explicit;
    } else {
      out.chosen.path.assign(
          state.open_path.begin(),
          state.open_path.begin() + std::min<size_t>(
                                        static_cast<size_t>(pressed_depth),
                                        state.open_path.size()));
      out.chosen.path.push_back(pressed_index);
      out.close_all = true;
    }
  } else if (focused_depth >= 0) {
    using Action = std::remove_cvref_t<decltype(ctx.last_action)>;
    bool back = false, left = false, right = false, vertical = false;
    if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
      back = ctx.last_action == Action::MenuBack;
    if constexpr (magic_enum::enum_contains<Action>("WidgetLeft"))
      left = ctx.last_action == Action::WidgetLeft;
    if constexpr (magic_enum::enum_contains<Action>("WidgetRight"))
      right = ctx.last_action == Action::WidgetRight;
    if constexpr (magic_enum::enum_contains<Action>("WidgetUp"))
      vertical = vertical || ctx.last_action == Action::WidgetUp;
    if constexpr (magic_enum::enum_contains<Action>("WidgetDown"))
      vertical = vertical || ctx.last_action == Action::WidgetDown;
    // The menu owns these keys even where they do nothing. Up and down stay
    // unconsumed for the tray, which owns wrapping and repeat.
    if (back || left || right) {
      ctx.last_action = Action::None;
      clear_menu_hover(state);
    }

    const auto focused_items =
        menu_items_at(top, state.open_path, focused_depth);
    Entity *focused_panel = live_menu_panel(
        state.panels[static_cast<size_t>(focused_depth)], root);
    int selected = selected_menu_row(focused_panel, focused_items);
    int focus_row_depth = -1, focus_row = -1;
    if (row_at(ctx.focus_id, focus_row_depth, focus_row) &&
        focus_row_depth == focused_depth &&
        static_cast<size_t>(focus_row) < focused_items.size() &&
        !focused_items[static_cast<size_t>(focus_row)].disabled &&
        !focused_items[static_cast<size_t>(focus_row)].separator)
      selected = focus_row;

    if (back) {
      // Already consumed, so a modal underneath doesn't also close.
      if (state.open_path.empty())
        out.close_all = true;
      else
        state.open_path.pop_back();
    } else if (left) {
      // Left is shallower even where a panel flipped left for room.
      if (focused_depth > 0) {
        state.open_path.resize(static_cast<size_t>(focused_depth - 1));
        out.pending_focus_depth = focused_depth - 1;
      }
    } else if (right) {
      if (selected >= 0 &&
          focused_items[static_cast<size_t>(selected)].has_submenu()) {
        open_at(focused_depth, selected);
        out.pending_focus_depth = focused_depth + 1;
      }
    } else if (vertical &&
               ctx.focus_id ==
                   state.panels[static_cast<size_t>(focused_depth)]) {
      // The selection is about to move, so its submenu goes now.
      clear_menu_hover(state);
      state.open_path.resize(
          std::min<size_t>(static_cast<size_t>(focused_depth),
                           state.open_path.size()));
    } else {
      int hover_depth = -1, hover_index = -1;
      const bool hovered =
          row_at(ctx.prev_hot_id, hover_depth, hover_index) &&
          live_row(hover_depth, hover_index) != nullptr &&
          static_cast<size_t>(hover_index) <
              menu_items_at(top, state.open_path, hover_depth).size();
      const bool candidate = hovered && state.hover_depth == hover_depth &&
                             state.hover_index == hover_index;
      if (hovered && (pointer_moved || candidate)) {
        const auto items = menu_items_at(top, state.open_path, hover_depth);
        const MenuItem &item = items[static_cast<size_t>(hover_index)];
        Entity *panel = live_menu_panel(
            state.panels[static_cast<size_t>(hover_depth)], root);
        if (panel)
          ctx.set_focus(panel->id, FocusSource::Pointer);
        select_menu_row(panel, items, hover_index);
        focused_depth = hover_depth;
        const bool has_child =
            static_cast<size_t>(hover_depth) < state.open_path.size();
        const bool open_row =
            has_child &&
            state.open_path[static_cast<size_t>(hover_depth)] == hover_index;
        if (!has_child || open_row) {
          clear_menu_hover(state);
          if (!has_child && item.has_submenu() && !item.disabled)
            open_at(hover_depth, hover_index);
        } else {
          if (!candidate) {
            state.hover_depth = hover_depth;
            state.hover_index = hover_index;
            state.hover_elapsed = 0.f;
          }
          state.hover_elapsed += std::max(0.f, ctx.dt);
          if (state.hover_elapsed >= kMenuSubmenuHoverGraceSeconds) {
            clear_menu_hover(state);
            state.open_path.resize(static_cast<size_t>(hover_depth));
            if (item.has_submenu() && !item.disabled)
              state.open_path.push_back(hover_index);
          }
        }
      } else {
        if (pointer_moved)
          clear_menu_hover(state);
        // Selection moved unseen (key repeat, a clamp); its submenu is stale.
        if (state.hover_depth < 0 &&
            static_cast<size_t>(focused_depth) < state.open_path.size() &&
            static_cast<size_t>(focused_depth) < state.selections.size() &&
            selected !=
                state.selections[static_cast<size_t>(focused_depth)])
          state.open_path.resize(static_cast<size_t>(focused_depth));
      }
    }
  }

  for (size_t d = 0; d < state.open_path.size(); d++)
    if (d >= before.size() || before[d] != state.open_path[d])
      reset_menu_panel(state, root, static_cast<int>(d) + 1);

  // A pending focus wins: that panel may not exist until this build.
  if (!out.close_all && out.pending_focus_depth < 0 &&
      focused_depth > static_cast<int>(state.open_path.size())) {
    const int depth = static_cast<int>(state.open_path.size());
    if (static_cast<size_t>(depth) < state.panels.size())
      ctx.set_focus(state.panels[static_cast<size_t>(depth)],
                    FocusSource::Explicit);
  }
  return out;
}

struct MenuPanelMeasure {
  float total_h = 0.f;
  float bounded_h = 0.f;
  bool bounded = false;
  float gutter = 0.f;
  float mark_col = 0.f;
  float arrow_col = 0.f;
  bool any_marks = false;
};

inline MenuPanelMeasure measure_menu_panel(std::span<const MenuItem> items,
                                           float width, float item_h,
                                           float max_h) {
  MenuPanelMeasure out;
  size_t longest_shortcut = 0;
  bool any_parents = false;
  for (const auto &it : items) {
    out.total_h += it.separator ? item_h * 0.25f : item_h;
    longest_shortcut = std::max(longest_shortcut, it.shortcut.size());
    out.any_marks = out.any_marks || it.mark != MenuMark::None;
    any_parents = any_parents || it.has_submenu();
  }
  out.mark_col = out.any_marks ? item_h : 0.f;
  // Panel-wide, so shortcuts keep one right edge.
  out.arrow_col = any_parents ? item_h * 0.8f : 0.f;
  out.bounded_h = std::min(out.total_h, std::max(item_h, max_h));
  out.bounded = out.bounded_h < out.total_h;

  // Gutter for the shortcuts. No font is reachable here, so a glyph is
  // approximated at half the row height -- over-wide is harmless since the
  // shortcut is right-aligned inside it. Half the menu is the ceiling: past
  // that the label has nowhere to go and truncating the shortcut is better.
  const float shortcut_pad = item_h * 0.25f;
  out.gutter = longest_shortcut == 0
                   ? 0.f
                   : std::min(width * 0.5f,
                              static_cast<float>(longest_shortcut) *
                                      item_h * 0.3f +
                                  shortcut_pad * 2.f);
  return out;
}

struct BuiltMenuPanel {
  EntityID panel = -1;
  RectangleType rect{};
  std::vector<EntityID> rows;
  std::vector<RectangleType> row_rects;
};

// Every level goes through here, so none gets a thinner copy.
template <typename Ctx>
BuiltMenuPanel build_menu_panel(Ctx &ctx, Entity &root,
                                std::span<const MenuItem> items, int depth,
                                int open_row, overlay::Placed placed,
                                const MenuPanelMeasure &measure, float width,
                                float item_h, const ComponentConfig &config) {
  const std::string prefix =
      depth == 0 ? "menu" : fmt::format("menu_submenu_{}", depth);
  // with_absolute_position is relative to the IMMEDIATE parent, which for
  // every level is menu_root. Subtracting the root's own parent would leave
  // the root's offset in, and inside a dropdown holder that offset is the
  // trigger's height, so every menu lands one trigger too far along.
  const RectangleType root_rect = root.template get<UIComponent>().rect();
  const float local_x = placed.x - root_rect.x;
  const float local_y = placed.y - root_rect.y;

  // The list is the panel: it owns the background, so rows sit flush and a
  // separator reads as a band on a continuous surface. Square, like
  // everything else in the menu -- a rounded panel shows through the last row
  // whenever that row is disabled, since disabled backgrounds are
  // translucent. A border draws inside the panel rect and layout does not
  // inset children, so without this the rows paint over three of its four
  // edges.
  const float bw = config.border_config.has_value()
                       ? config.border_config->top.thickness.value
                       : 0.f;
  // Two layers a level; hit testing reads the same layers.
  const int layer =
      config.render_layer + overlay::OVERLAY_BASE + depth * 2;

  auto list_config =
      ComponentConfig::inherit_from(
          config, depth == 0 ? "menu_list" : prefix)
          .with_background(Theme::Usage::Surface)
          .disable_rounded_corners()
          .with_padding(Padding::all(pixels(bw)))
          .with_size(ComponentSize{pixels(width),
                                   measure.bounded
                                       ? pixels(measure.bounded_h)
                                       : children(item_h)})
          .with_flex_direction(FlexDirection::Column)
          .with_no_wrap()
          .with_absolute_position(local_x, local_y)
          .with_render_layer(layer);
  if (measure.bounded)
    list_config.with_overflow(Overflow::Scroll, Axis::Y);
  // Under the root, out of the parent's clip. Panels stay tab stops:
  // EndUIContextManager drops focus that isn't in the tab order.
  auto list = tray(ctx, mk(root, depth), list_config);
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
  const auto configured_color = [&](Theme::Usage fallback) {
    return config.custom_text_color.has_value()
               ? *config.custom_text_color
               : config.text_color_usage != Theme::Usage::Default
                     ? ctx.theme.from_usage(config.text_color_usage)
                     : ctx.theme.from_usage(fallback);
  };
  const auto accessory = [&](std::string name, float w, float x) {
    auto c = ComponentConfig::inherit_from(config, std::move(name));
    c.with_size(ComponentSize{pixels(w), pixels(item_h)})
        .with_absolute_position(x, -row_pad_y)
        .without_border()
        .with_transparent_bg()
        .with_ignore_pointer_events()
        .with_skip_tabbing(true)
        .with_render_layer(layer + 1);
    return c;
  };

  BuiltMenuPanel out;
  out.panel = list.ent().id;
  out.rect = {placed.x, placed.y, width, measure.bounded_h};
  out.rows.assign(items.size(), -1);
  out.row_rects.resize(items.size());
  // From the placement, not last layout, so scrolled rows sit right.
  const float scroll_y = list.ent().template has<HasScrollView>()
                             ? list.ent()
                                   .template get<HasScrollView>()
                                   .scroll_offset.y
                             : 0.f;
  float cursor_y = placed.y + bw - scroll_y;

  int index = 0;
  for (const auto &item : items) {
    const float row_h = item.separator ? item_h * 0.25f : item_h;
    out.row_rects[static_cast<size_t>(index)] = {
        placed.x + bw, cursor_y, std::max(0.f, width - bw * 2.f), row_h};
    cursor_y += row_h;
    if (item.separator) {
      // Transparent band: the list's surface shows through it, which is the
      // divider. A drawn rule would need to fit a band this thin, and the
      // theme's separator thickness is sized for full rows.
      div(ctx, mk(list.ent(), index),
          ComponentConfig::inherit_from(
              config, depth == 0
                          ? "menu_separator"
                          : fmt::format("{}_separator_{}", prefix, index))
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
                   config, fmt::format("{}_item_{}", prefix, index))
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
    if (measure.gutter > 0.f || measure.any_marks || measure.arrow_col > 0.f)
      row.with_alignment(TextAlignment::Left);
    if (measure.any_marks)
      row.with_text_inset(measure.mark_col, 0.f);
    else if (row.label_alignment == TextAlignment::Left)
      row.with_text_inset(row_pad / ctx.theme.ui_scale, 0.f);
    if (item.has_submenu())
      row.with_accessible_description(index == open_row
                                          ? "submenu, expanded"
                                          : "submenu");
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
    out.rows[static_cast<size_t>(index)] = item_el.ent().id;
    const bool is_open_parent = index == open_row && item.has_submenu();
    if (is_open_parent && item_el.ent().template has<HasColor>()) {
      // Lit while open, with hover override off so the fill isn't tinted twice.
      auto &color = item_el.ent().template get<HasColor>();
      color.set(color.hover_bg());
      color.skip_hover_override = true;
    }
    const bool highlighted =
        !item.disabled &&
        (is_open_parent || ctx.mouse_was_in_subtree(item_el.ent().id) ||
         ctx.visual_focus_id == item_el.ent().id);

    // Accessories are children of the row so they scroll with it. The scroll
    // measurement sums the list's own children, so anything hung on the list
    // at a row offset would double-count that row's height.
    if (!item.shortcut.empty()) {
      const float shortcut_pad = item_h * 0.25f;
      div(ctx, mk(item_el.ent(), 1),
          accessory(depth == 0 ? "menu_shortcut"
                               : fmt::format("{}_shortcut_{}", prefix, index),
                    measure.gutter - shortcut_pad,
                    width - measure.arrow_col - measure.gutter - bw - row_pad)
              .with_label(item.shortcut)
              .with_alignment(TextAlignment::Right)
              .with_custom_text_color(
                  highlighted ? ctx.theme.from_usage(Theme::Usage::Font)
                              : configured_color(Theme::Usage::FontMuted)));
    }
    if (item.checked && item.mark != MenuMark::None) {
      const Color mark_color = ctx.theme.from_usage(
          item.disabled ? Theme::Usage::FontMuted : Theme::Usage::Font);
      const MenuMark mark = item.mark;
      div(ctx, mk(item_el.ent(), 2),
          accessory(fmt::format("{}_mark_{}", prefix, index), item_h, -row_pad)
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
    if (item.has_submenu()) {
      // Drawn, and always right: it means deeper, not where there was room.
      const Color chevron_color =
          item.disabled ? ctx.theme.from_usage(Theme::Usage::FontMuted)
                        : configured_color(Theme::Usage::Font);
      div(ctx, mk(item_el.ent(), 3),
          accessory(fmt::format("{}_chevron_{}", prefix, index),
                    measure.arrow_col, width - measure.arrow_col - bw - row_pad)
              .with_on_draw_fg([chevron_color](RectangleType r) {
                const float size = std::min(r.width, r.height) * 0.42f;
                const float x = r.x + (r.width - size) * 0.5f;
                const float y = r.y + (r.height - size) * 0.5f;
                const float thick = std::max(1.5f, size / 8.f);
                afterhours::draw_line_ex({x + size * 0.30f, y + size * 0.12f},
                                           {x + size * 0.72f, y + size * 0.50f},
                                           thick, chevron_color);
                afterhours::draw_line_ex({x + size * 0.72f, y + size * 0.50f},
                                           {x + size * 0.30f, y + size * 0.88f},
                                           thick, chevron_color);
              }));
    }
    index++;
  }
  return out;
}

} // namespace detail

// The shared list. `anchor` is what it opens against, in screen space.
// Escape peels one level; choosing a leaf closes all of it.
template <typename Container>
MenuSelection menu_list_selection(
    HasUIContext auto &ctx, EntityParent ep_pair, const Container &items,
    const RectangleType &anchor, bool &open,
    overlay::Placement preferred = overlay::Placement::Below,
    ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  auto &state = entity.template addComponentIfMissing<HasMenuState>();
  const std::span<const MenuItem> top(items);

  // The menu's own entity is a zero-size holder: the list hangs off it and is
  // absolutely positioned, but it still needs a UIComponent to be a parent.
  // Built even while closed: the list's screen placement is converted
  // through this holder's rect, so the holder needs a laid out rect
  // before the first open or the list lands a parent offset away for
  // one frame and snaps back on the next. Submenus hang off it too, which is
  // what keeps them out of a scrolling parent's clip.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, "menu_root")
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 "menu_root");

  if (!open || top.empty()) {
    detail::dismiss_menu(ctx, state, false);
    detail::clear_menu_chain(state);
    state.last_pointer = ctx.mouse.pos;
    open = false;
    state.was_open_last_frame = false;
    return {};
  }

  bool pointer_moved = state.pointer_moved;
  state.pointer_moved = ctx.mouse.pos.x != state.last_pointer.x ||
                        ctx.mouse.pos.y != state.last_pointer.y;
  state.last_pointer = ctx.mouse.pos;
  if (!state.was_open_last_frame) {
    detail::clear_menu_chain(state);
    state.pointer_moved = false;
    pointer_moved = false;
  }
  const auto decision =
      detail::decide_menu_frame(ctx, state, entity.id, top, pointer_moved);

  const float item_h = config.size.y_axis.value > 0.f
                           ? config.size.y_axis.value
                           : default_component_size.y;
  const float width =
      config.size.x_axis.value > 0.f ? config.size.x_axis.value : anchor.width;

  std::vector<detail::BuiltMenuPanel> built;
  overlay::Placement submenu_side = overlay::Placement::Right;
  for (size_t depth = 0; depth <= state.open_path.size(); depth++) {
    const auto level =
        detail::menu_items_at(top, state.open_path, static_cast<int>(depth));
    overlay::Placed placed;
    detail::MenuPanelMeasure measure;
    if (depth == 0) {
      const float room = std::max(
          overlay::detail::room_for(overlay::Placement::Below, anchor,
                                    ctx.screen_width, ctx.screen_height, 0.f),
          overlay::detail::room_for(overlay::Placement::Above, anchor,
                                    ctx.screen_width, ctx.screen_height, 0.f));
      measure = detail::measure_menu_panel(level, width, item_h, room);
      placed = overlay::place(anchor, width, measure.bounded_h,
                              ctx.screen_width, ctx.screen_height, preferred);
    } else {
      // Screen height less the inset, then it scrolls.
      measure = detail::measure_menu_panel(level, width, item_h,
                                           ctx.screen_height - 8.f);
      const auto &parent_panel = built.back();
      const int parent_row = state.open_path[depth - 1];
      placed = overlay::place_submenu(
          parent_panel.rect,
          parent_panel.row_rects[static_cast<size_t>(parent_row)].y, width,
          measure.bounded_h, ctx.screen_width, ctx.screen_height, 4.f, 4.f,
          submenu_side);
      submenu_side = placed.used;
    }
    const int open_row = depth < state.open_path.size()
                             ? state.open_path[depth]
                             : kNoMenuSelection;
    built.push_back(detail::build_menu_panel(
        ctx, entity, level, static_cast<int>(depth), open_row, placed,
        measure, width, item_h, config));
  }

  state.panel = built.front().panel;
  state.panels.clear();
  state.rows.clear();
  state.selections.clear();
  if (state.panel_cache.size() < built.size())
    state.panel_cache.resize(built.size(), -1);
  for (size_t depth = 0; depth < built.size(); depth++) {
    state.panels.push_back(built[depth].panel);
    state.panel_cache[depth] = built[depth].panel;
    state.rows.push_back(built[depth].rows);
    state.selections.push_back(detail::selected_menu_row(
        detail::live_menu_panel(built[depth].panel, entity.id),
        detail::menu_items_at(top, state.open_path,
                              static_cast<int>(depth))));
  }

  if (!state.was_open_last_frame) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  } else if (decision.pending_focus_depth >= 0 &&
             static_cast<size_t>(decision.pending_focus_depth) <
                 state.panels.size()) {
    ctx.set_focus(
        state.panels[static_cast<size_t>(decision.pending_focus_depth)],
        decision.pending_focus_source);
  }
  if (decision.close_all)
    open = false;
  if (detail::dismiss_menu(ctx, state, open))
    open = false;
  state.was_open_last_frame = open;
  return decision.chosen;
}

namespace detail {
// A nested leaf has no honest int spelling, so name what to call.
inline int plain_menu_index(const MenuSelection &chosen, EntityID menu,
                            const char *selection_fn) {
  if (chosen.path.empty())
    return kNoMenuSelection;
  if (chosen.path.size() == 1)
    return chosen.path.front();
  warn_once(menu,
            "menu {} chose an item {} levels deep, which an int index can't "
            "name; use {} and read the path",
            menu, chosen.path.size(), selection_fn);
  return kNoMenuSelection;
}
} // namespace detail

// Submenus still open here; a leaf under one needs menu_list_selection.
template <typename Container>
int menu_list(HasUIContext auto &ctx, EntityParent ep_pair,
              const Container &items, const RectangleType &anchor, bool &open,
              overlay::Placement preferred = overlay::Placement::Below,
              ComponentConfig config = ComponentConfig()) {
  const EntityID menu = deref(ep_pair).first.id;
  return detail::plain_menu_index(
      menu_list_selection(ctx, ep_pair, items, anchor, open, preferred,
                          config),
      menu, "menu_list_selection");
}

// Trigger button plus a menu beneath it, reporting a submenu path.
template <typename Container>
MenuSelection dropdown_menu_selection(HasUIContext auto &ctx,
                                      EntityParent ep_pair,
                                      const std::string &label,
                                      const Container &items, bool &open,
                                      ComponentConfig config =
                                          ComponentConfig()) {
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
  return menu_list_selection(ctx, mk(entity, 1), items, anchor, open,
                             overlay::Placement::Below, config);
}

// Trigger button plus a menu beneath it.
template <typename Container>
int dropdown_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                  const std::string &label, const Container &items, bool &open,
                  ComponentConfig config = ComponentConfig()) {
  const EntityID menu = deref(ep_pair).first.id;
  return detail::plain_menu_index(
      dropdown_menu_selection(ctx, ep_pair, label, items, open, config), menu,
      "dropdown_menu_selection");
}

// A menu at a point, for right-click. `at` is in screen space.
template <typename Container>
MenuSelection context_menu_selection(HasUIContext auto &ctx,
                                     EntityParent ep_pair,
                                     const Container &items,
                                     const Vector2Type &at, bool &open,
                                     ComponentConfig config =
                                         ComponentConfig()) {
  const RectangleType anchor{at.x, at.y, 0.f, 0.f};
  return menu_list_selection(ctx, ep_pair, items, anchor, open,
                             overlay::Placement::Below, config);
}

template <typename Container>
int context_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                 const Container &items, const Vector2Type &at, bool &open,
                 ComponentConfig config = ComponentConfig()) {
  const EntityID menu = deref(ep_pair).first.id;
  return detail::plain_menu_index(
      context_menu_selection(ctx, ep_pair, items, at, open, config), menu,
      "context_menu_selection");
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

  // Built even while closed, like menu_root: the panel's screen
  // placement is converted through this holder's rect, so the holder
  // needs a laid out rect before the first open.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, "popover_root")
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 "popover_root");

  const bool was_open =
      entity.template has<HasMenuState>() &&
      entity.template get<HasMenuState>().was_open_last_frame;
  if (!open && !was_open) return ElementResult{false, entity};
  auto &state = entity.template addComponentIfMissing<HasMenuState>();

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

  // Parent-relative, against popover_root itself -- see the same conversion in
  // menu_list for why its parent is the wrong thing to subtract.
  const RectangleType root_rect = entity.template get<UIComponent>().rect();

  auto panel =
      tray(ctx, mk(entity),
           ComponentConfig::inherit_from(
               config, config.debug_name.empty() ? "popover_panel"
                                                 : config.debug_name)
               .with_background(Theme::Usage::Surface)
               .with_size(ComponentSize{pixels(width), pixels(height)})
               .with_flex_direction(FlexDirection::Column)
               .with_absolute_position(placed.x - root_rect.x,
                                       placed.y - root_rect.y)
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

} // namespace imm
} // namespace ui
} // namespace afterhours
