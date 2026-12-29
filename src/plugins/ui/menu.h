#pragma once

// Menus: one anchored list, three entry points. dropdown_menu opens under a
// trigger button, context_menu opens at a point, popover anchors caller-drawn
// content. All share MenuItem and overlay::place, so flipping and dismissal
// behave the same everywhere. A MenuItem with children opens a submenu beside
// its row, and that submenu is the same list again, so marks, shortcuts,
// scrolling and dismissal don't stop at the first level.

#include <algorithm>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "../animation/store.h"
#include "imm_components.h"
#include "overlay.h"

namespace afterhours {
namespace ui {
namespace imm {

// Mixed is the selection that disagrees with itself: bold over a paragraph
// half of which is bold, a folder some of whose files are included. It draws
// a dash where the check would go, because the honest answer is neither.
enum class MenuMark { None, Check, Radio, Mixed };

struct MenuItem {
  std::string label;
  std::string shortcut;      // right-aligned hint, e.g. "Cmd+S"
  bool separator = false;    // a rule; not selectable, ignores label
  bool disabled = false;
  MenuMark mark = MenuMark::None;
  bool checked = false;
  bool destructive = false;
  std::string debug_name;
  float height = 0.f;
  std::function<void(Entity &, bool)> render_row;
  // Non-empty makes this row a submenu parent rather than something the
  // caller can choose. The children are ordinary MenuItems by value, so a
  // tree can't cycle and there's no separate submenu type to keep in step.
  // A separator ignores them, and a disabled parent keeps them unreachable.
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
  static MenuItem destructive_item(std::string label,
                                   std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.destructive = true;
    return m;
  }
  // No bool: mixed is the state, not a kind of checked. checked is set so
  // the one gate that decides whether a mark is built needs no second case,
  // which also means a hand-built Mixed item with checked left false shows
  // an empty column rather than a dash nobody asked for.
  static MenuItem mixed(std::string label, std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.mark = MenuMark::Mixed;
    m.checked = true;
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
inline constexpr int NO_MENU_SELECTION = -1;

// What a menu with submenus chose: one item index per level, starting at the
// top. Choosing "PDF" under Export under File gives {0, 2, 1}, and an empty
// path means nothing was chosen this frame. Indices count separators and
// disabled rows, exactly as the plain int result always has, so a path can
// index straight back into the items the caller passed.
struct MenuSelection {
  std::vector<int> path;

  explicit operator bool() const { return !path.empty(); }

  // The chosen leaf in the caller's own tree, or nullptr when nothing was
  // chosen or the tree no longer has that path. That second case is real:
  // menus are rebuilt from live data, and a file list can shrink between the
  // press and the frame that reports it.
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

// How long an open submenu survives the pointer crossing another row on its
// way into that submenu. Opening stays immediate; only closing or switching
// waits, because a diagonal trip to a lower item passes over the rows below
// the parent and shouldn't take the menu away mid-gesture.
inline constexpr float MENU_SUBMENU_HOVER_GRACE_SECONDS = 0.25f;

// Opt-in presence for a menu or popover. Menus are quick things, so the
// durations are reveal's 200ms in and 150ms out rather than a dialog's, and
// the panel grows from the anchor that opened it. Passing nothing keeps
// today's pop-in and instant dismissal exactly.
struct MenuMotion {
  float enter_seconds = 0.20f;
  float exit_seconds = 0.15f;
  float from_scale = 0.96f;
};

// Tracks the opening edge, the open chain of panels, and the focus to restore
// on dismissal. `panel` stays the top panel, which is all a popover has.
struct HasMenuState : BaseComponent {
  bool was_open_last_frame = false;
  // The press that's closing this panel began on its anchor while it was
  // open, so the click that press turns into must not toggle it back.
  // `ended` bounds the memory: the click arrives by the build after the
  // release, or it isn't coming (the pointer dragged off).
  bool anchor_press_began_while_open = false;
  bool anchor_press_ended = false;
  EntityID panel = -1;
  FocusReturnToken restore_focus;
  // The parent row open at each level: open_path[0] opened panels[1], and so
  // on. One chain, never a set of branches, which is what makes Escape and
  // the left arrow mean one level.
  std::vector<int> open_path;
  std::vector<EntityID> panels;
  // Panels by depth across closes too, so a level that reopens can have its
  // tray selection and scroll reset instead of inheriting the branch that
  // used the entity last.
  std::vector<EntityID> panel_cache;
  // Row entities by level and item index from the last build (-1 for a
  // separator). Presses and hover are resolved after a frame is built, so
  // the next build needs last frame's identities to read them back.
  std::vector<std::vector<EntityID>> rows;
  std::vector<int> selections; // selected item index per level, -1 for none
  // The row whose hover would close or switch a submenu, and how long the
  // pointer has rested on it. See MENU_SUBMENU_HOVER_GRACE_SECONDS.
  int hover_depth = -1;
  int hover_index = -1;
  float hover_elapsed = 0.f;
  // Hover is read from last frame's hot entity, so the movement that caused
  // it happened last frame too. Remembering it keeps a parked pointer from
  // fighting the keyboard without losing the move that just settled.
  bool pointer_moved = false;
  input::MousePosition last_pointer{-1.f, -1.f};
  std::optional<MenuMotion> motion_cfg;
  motion::Track<float> presence;
  // Closed, but still on screen: the caller keeps emitting it (for a
  // popover that includes its own content, which is the only way immediate
  // mode can draw an exit at all) and nothing in it can be chosen. A menu
  // keeps its whole chain here, so submenus fade with the panel that opened
  // them instead of vanishing a frame early.
  bool exiting = false;
};

namespace detail {
// A panel id can outlive the entity -- retirement takes a menu nobody built
// for a while, and ids get reused -- so a cached id only counts while it
// still names a tray under the menu's own root.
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

inline void hide_menu_panels(HasMenuState &state) {
  if (state.panels.empty()) {
    auto panel = UICollectionHolder::getEntityForID(state.panel);
    if (panel.valid()) panel.asE().template addComponentIfMissing<ShouldHide>();
  }
  for (EntityID id : state.panels) {
    auto panel = UICollectionHolder::getEntityForID(id);
    if (panel.valid()) panel.asE().template addComponentIfMissing<ShouldHide>();
  }
}

template <typename Ctx>
bool focus_inside_menu(Ctx &ctx, const HasMenuState &state) {
  if (state.panels.empty())
    return ctx.focus_in_subtree(state.panel);
  return std::any_of(state.panels.begin(), state.panels.end(),
                     [&](EntityID panel) {
                       return ctx.focus_in_subtree(panel);
                     });
}

template <typename Ctx>
bool dismiss_menu(Ctx &ctx, HasMenuState &state, bool open, EntityID owner,
                  bool keep_panel = false) {
  if (!state.was_open_last_frame) return !open;
  if (open && !ctx.is_dismissal_top(owner)) {
    const auto top = ctx.dismissal_top();
    using Kind = std::remove_cvref_t<decltype(ctx)>::DismissalKind;
    // A sibling menu still closes this one through focus loss below. A
    // menu opened from any panel in this chain is above it, not beside it.
    const bool nested =
        top && (ctx.contains_in_subtree(state.panel, top->owner) ||
                std::any_of(state.panels.begin(), state.panels.end(),
                            [&](EntityID panel) {
                              return ctx.contains_in_subtree(panel,
                                                             top->owner);
                            }));
    if (!top || top->kind != Kind::Menu || nested)
      return false;
  }
  // Submenus are siblings of the top panel, not children of it, so focus and
  // presses have to be asked about the whole chain. A child of the panel
  // would inherit its scroll clip and disappear exactly when the menu is
  // long enough to need one.
  const bool inside = focus_inside_menu(ctx, state);
  const auto press_inside = [&](EntityID panel) {
    return is_point_inside_entity_tree(panel, ctx.mouse.pos);
  };
  const bool press_in_chain =
      state.panels.empty() ? press_inside(state.panel)
                           : std::any_of(state.panels.begin(),
                                         state.panels.end(), press_inside);
  const bool outside_press =
      open && ctx.dismissal_outside_press(owner, press_in_chain);
  const bool escape = inside && ctx.dismissal_escape(owner);
  if (open && inside && !escape && !outside_press) return false;
  ctx.remove_dismissal_layer(owner);
  if (inside) ctx.restore_focus(state.restore_focus);
  state.was_open_last_frame = false;
  if (!keep_panel) {
    hide_menu_panels(state);
    clear_menu_chain(state);
  }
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
    hide_menu_panels(state);
    clear_menu_chain(state);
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
    hide_menu_panels(state);
    clear_menu_chain(state);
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

// A shadow belongs to the floating panel, which is why this is an explicit
// copy here rather than a new field in apply_inheritable_from: every row,
// separator and accessory inherits through that path, and a shadow under
// each one would stripe the panel instead of lifting it. Nothing is copied
// when the caller set no shadow, so an unconfigured menu keeps today's
// pixels and a reused panel drops a shadow its config no longer asks for.
inline void copy_panel_shadow(ComponentConfig &panel,
                              const ComponentConfig &config) {
  if (config.shadow_config.has_value())
    panel.with_shadow(*config.shadow_config);
}

// Own the anchor's toggle, so re-clicking the anchor closes a panel instead
// of dismissing and reopening it. Dismissal happens on the press (it's an
// outside press as far as the panel is concerned) while the anchor's click
// only becomes visible on a later build -- the next one in press mode, the
// one after the release in release mode -- and every caller who toggled on
// that click reopened what the press had just closed. Color swatch kept a
// private latch for this; it cleared on the release, which is one build too
// early in release mode, where the click hasn't arrived yet.
//
// Call before dismissal runs, and don't toggle `open` for the anchor's click
// anywhere else. `state` is null until the panel first opens, which is also
// why a closed popover still creates no menu state.
template <typename Ctx>
void apply_anchor_toggle(Ctx &ctx, HasMenuState *state, Entity &anchor,
                         bool &open) {
  if (!anchor.template has<HasClickListener>()) {
    warn_once(anchor.id,
              "popover anchor {} has no click listener, so clicking it can "
              "never toggle the panel. Anchor to a button(), or keep the "
              "rect spelling and own `open` yourself.",
              anchor.id);
    return;
  }
  const bool disabled = is_disabled(anchor);
  const bool clicked = anchor.template get<HasClickListener>().down && !disabled;
  if (!state) {
    if (clicked)
      open = !open;
    return;
  }
  // The click first: it belongs to the previous gesture, and a press that
  // starts this same frame must not claim or suppress it.
  if (clicked) {
    if (state->anchor_press_began_while_open)
      state->anchor_press_began_while_open = state->anchor_press_ended = false;
    else
      open = !open;
  } else if (state->anchor_press_ended) {
    // A build has passed since the release with no click, so the press
    // dragged off. Forgetting here is what lets a later keyboard press on
    // the anchor toggle normally.
    state->anchor_press_began_while_open = state->anchor_press_ended = false;
  }
  if (ctx.mouse.just_pressed) {
    // was_open_last_frame, not just open: a panel opened programmatically
    // this frame hasn't been through dismissal, so a press on its anchor
    // closes nothing and the click should toggle for real.
    // Latch, never overwrite: a press edge can stay raised into a build
    // after dismissal already set open false, and re-recording then would
    // clear the memory this guard exists to keep.
    if (!state->anchor_press_began_while_open) {
      state->anchor_press_began_while_open =
          open && state->was_open_last_frame && !disabled &&
          is_point_inside_entity_tree(anchor.id, ctx.mouse.pos);
      state->anchor_press_ended = false;
    }
  }
  if (ctx.mouse.just_released && state->anchor_press_began_while_open)
    state->anchor_press_ended = true;
}

// The anchor in screen space, modifiers and ancestor transforms included --
// where hit-testing and rendering already put it. Callers who passed
// rect() themselves got the untransformed box.
inline RectangleType anchor_screen_rect(const Entity &anchor) {
  return ui::detail::screen_bounds(anchor, anchor.get<UIComponent>().rect());
}

// The items at one level of the open chain. Callers validate the path first.
inline std::span<const MenuItem>
menu_items_at(std::span<const MenuItem> top, const std::vector<int> &path,
              int depth) {
  std::span<const MenuItem> level = top;
  for (int d = 0; d < depth; d++)
    level = level[static_cast<size_t>(path[static_cast<size_t>(d)])].children;
  return level;
}

// Rows a tray can land on: enabled, and not a rule. This has to agree with
// HandleTrayNavigation, which builds its list from the entities that carry a
// click listener, were rendered, and aren't disabled.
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

// A submenu panel is one entity per depth, reused by every branch that opens
// there. Without this a branch inherits the previous one's selection and
// scroll, which reads as the menu remembering something it was never told.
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

// The caller rebuilds its items every frame, so a path can stop naming a
// parent -- the row became a leaf, was disabled, or the list shrank under
// it. Truncate there rather than indexing past the new tree. An exiting
// menu needs the same answer, because it rebuilds its chain to fade it.
template <typename Ctx>
void truncate_menu_path(Ctx &ctx, HasMenuState &state,
                        std::span<const MenuItem> top) {
  int focused_before = -1;
  for (size_t d = 0; d < state.panels.size(); d++)
    if (ctx.focus_in_subtree(state.panels[d]))
      focused_before = static_cast<int>(d);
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
  // Focus may have been in a level the new items just removed, and the
  // panels list no longer names it, so this has to be repaired here or the
  // menu reads its own truncation as focus loss and closes outright.
  if (focused_before >= static_cast<int>(levels) && !state.panels.empty())
    ctx.set_focus(state.panels.back(), FocusSource::Explicit);
}

// Decide the shape of the chain before anything is built, from what the input
// systems resolved after last frame's layout: a pressed row's click flag, the
// hot entity, each tray's selection, and this frame's key. Building first and
// adjusting after would mean rebuilding a panel whose branch just changed,
// and an imm panel can't be built twice in one frame without duplicating its
// children.
template <typename Ctx>
MenuFrameDecision decide_menu_frame(Ctx &ctx, HasMenuState &state,
                                    EntityID root,
                                    std::span<const MenuItem> top,
                                    bool pointer_moved) {
  MenuFrameDecision out;
  if (!state.was_open_last_frame || state.panels.empty())
    return out;

  truncate_menu_path(ctx, state, top);
  const std::vector<int> before = state.open_path;

  int focused_depth = -1;
  for (size_t d = 0; d < state.panels.size(); d++)
    if (ctx.focus_in_subtree(state.panels[d]))
      focused_depth = static_cast<int>(d);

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

  // A press resolved last frame comes first, including a leaf chosen in a
  // level this frame's Escape would otherwise close. The caller already
  // heard the click through the listener; dropping the result would be the
  // library losing a selection it accepted.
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
      // Clicking or pressing Enter on a parent opens it and moves in. It
      // doesn't toggle: a parent isn't a disclosure, and the press that
      // opened it through hover shouldn't close it again.
      const bool by_pointer =
          ctx.focus_id ==
          state.rows[static_cast<size_t>(pressed_depth)]
                    [static_cast<size_t>(pressed_index)];
      state.open_path.resize(static_cast<size_t>(pressed_depth));
      state.open_path.push_back(pressed_index);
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
    // Escape belongs to the top dismissal layer. A submenu is one level of
    // this menu's layer, so it peels here only when nothing opened above it.
    if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
      back = ctx.last_action == Action::MenuBack && ctx.is_dismissal_top(root);
    if constexpr (magic_enum::enum_contains<Action>("WidgetLeft"))
      left = ctx.last_action == Action::WidgetLeft;
    if constexpr (magic_enum::enum_contains<Action>("WidgetRight"))
      right = ctx.last_action == Action::WidgetRight;
    if constexpr (magic_enum::enum_contains<Action>("WidgetUp"))
      vertical = vertical || ctx.last_action == Action::WidgetUp;
    if constexpr (magic_enum::enum_contains<Action>("WidgetDown"))
      vertical = vertical || ctx.last_action == Action::WidgetDown;
    // The focused menu owns these keys even where they do nothing, so a
    // slider behind it doesn't take the left arrow that meant a submenu.
    // Up and down stay unconsumed: the tray moves its own selection after
    // layout, and that's the one implementation of wrapping and key repeat.
    if (back || left || right) {
      if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
        if (back) (void)ctx.pressed(Action::MenuBack);
      if constexpr (magic_enum::enum_contains<Action>("WidgetLeft"))
        if (left) (void)ctx.pressed(Action::WidgetLeft);
      if constexpr (magic_enum::enum_contains<Action>("WidgetRight"))
        if (right) (void)ctx.pressed(Action::WidgetRight);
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
      // One level, and the key is already consumed, so a modal underneath
      // doesn't also close on the press that peeled a submenu.
      if (state.open_path.empty())
        out.close_all = true;
      else
        state.open_path.pop_back();
    } else if (left) {
      // Left means shallower and right means deeper, even where a submenu
      // flipped to the left for room. Tying the keys to the placement would
      // make the same menu answer differently at one edge of the screen.
      if (focused_depth > 0) {
        state.open_path.resize(static_cast<size_t>(focused_depth - 1));
        out.pending_focus_depth = focused_depth - 1;
      }
    } else if (right) {
      if (selected >= 0 &&
          focused_items[static_cast<size_t>(selected)].has_submenu()) {
        state.open_path.resize(static_cast<size_t>(focused_depth));
        state.open_path.push_back(selected);
        out.pending_focus_depth = focused_depth + 1;
      }
    } else if (vertical &&
               ctx.focus_id ==
                   state.panels[static_cast<size_t>(focused_depth)]) {
      // The selection is about to move in this panel, so its submenu goes
      // now rather than hanging beside the new row for a frame.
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
          if (!has_child && item.has_submenu() && !item.disabled) {
            state.open_path.resize(static_cast<size_t>(hover_depth));
            state.open_path.push_back(hover_index);
          }
        } else {
          if (!candidate) {
            state.hover_depth = hover_depth;
            state.hover_index = hover_index;
            state.hover_elapsed = 0.f;
          }
          state.hover_elapsed += std::max(0.f, ctx.dt);
          if (state.hover_elapsed >= MENU_SUBMENU_HOVER_GRACE_SECONDS) {
            clear_menu_hover(state);
            state.open_path.resize(static_cast<size_t>(hover_depth));
            if (item.has_submenu() && !item.disabled)
              state.open_path.push_back(hover_index);
          }
        }
      } else {
        if (pointer_moved)
          clear_menu_hover(state);
        // Selection moved without a key we saw -- held-key repeat in the
        // tray, or the items shrank and clamped it. Its submenu described a
        // row that isn't selected any more.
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

  // Focus can't stay in a level that just closed. A pending focus wins,
  // because that panel may not exist until this frame builds it.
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
    out.total_h += it.separator ? item_h * 0.25f
                                : (it.height > 0.f ? it.height : item_h);
    longest_shortcut = std::max(longest_shortcut, it.shortcut.size());
    out.any_marks = out.any_marks || it.mark != MenuMark::None;
    any_parents = any_parents || it.has_submenu();
  }
  out.mark_col = out.any_marks ? item_h : 0.f;
  // Reserved for the whole panel when any row is a parent, so the shortcuts
  // of the rows beside it keep one right edge instead of stepping in and out.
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

// One level of a menu, at a placement the caller already chose. The top menu
// and every submenu go through here, which is why a third level still gets
// marks, a shortcut gutter, a bounded scroll view and the tray's wrapping
// arrow keys rather than a thinner copy of them.
template <typename Ctx>
BuiltMenuPanel build_menu_panel(Ctx &ctx, Entity &root,
                                std::span<const MenuItem> items, int depth,
                                int open_row, overlay::Placed placed,
                                const MenuPanelMeasure &measure, float width,
                                float item_h, const ComponentConfig &config,
                                const HasMenuState &state,
                                const RectangleType &anchor) {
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
                       ? menu_px(ctx, config,
                                 config.border_config->top.thickness, 0.f)
                       : 0.f;
  // Two layers a level: the panel and its rows, then their accessories, then
  // the submenu over both. Hit testing reads the same layers, so the panel
  // you can see on top is the one that takes the press.
  const int layer =
      config.render_layer + overlay::OVERLAY_BASE + depth * 2;

  auto list_config =
      ComponentConfig::inherit_from(
          config, config.part_name(depth == 0 ? "menu_list" : prefix))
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
  if (state.exiting)
    list_config.with_inert().with_skip_tabbing(true);
  detail::copy_panel_shadow(list_config, config);
  // One panel entity per depth under the root, so a submenu doesn't inherit
  // its parent's scroll clip and the tray above it doesn't count the panel as
  // one of its navigable rows. Every panel stays a tab stop on purpose:
  // EndUIContextManager drops focus that isn't in the tab order, so a
  // skip-tabbing submenu couldn't hold keyboard focus for a full frame.
  auto list = tray(ctx, mk(root, depth), list_config);
  if (list.ent().template has<HasColor>())
    list.ent().template get<HasColor>().skip_hover_override = true;
  apply_presence(list.ent(), state, anchor, placed, width, measure.bounded_h);

  Size row_pad_left = spacing_to_size(Spacing::sm);
  if (const auto *def = UIStylingDefaults::get().find_component_config(
          ComponentType::Button)) {
    if (def->padding.left.dim != Dim::None)
      row_pad_left = def->padding.left;
  }
  if (!config.padding_is_default) {
    if (config.padding.left.dim != Dim::None)
      row_pad_left = config.padding.left;
  }
  const auto scaling =
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const float row_pad = resolve_to_pixels(row_pad_left, ctx.screen_height,
                                          scaling, ctx.theme.ui_scale,
                                          ctx.screen_height, ctx.screen_width);
  const auto accessory_color = [&](bool highlighted) {
    return highlighted
               ? ctx.theme.from_usage(Theme::Usage::Font)
               : config.custom_text_color.has_value()
                     ? *config.custom_text_color
                     : config.text_color_usage != Theme::Usage::Default
                           ? ctx.theme.from_usage(config.text_color_usage)
                           : ctx.theme.from_usage(Theme::Usage::FontMuted);
  };

  BuiltMenuPanel out;
  out.panel = list.ent().id;
  out.rect = {placed.x, placed.y, width, measure.bounded_h};
  out.rows.assign(items.size(), -1);
  out.row_rects.resize(items.size());
  // Row geometry comes from the placement rather than last frame's layout, so
  // a submenu opens beside the row as it sits this frame -- scrolled, moved
  // or newly anchored -- instead of snapping there a frame later.
  const float scroll_y = list.ent().template has<HasScrollView>()
                             ? list.ent()
                                   .template get<HasScrollView>()
                                   .scroll_offset.y
                             : 0.f;
  float cursor_y = placed.y + bw - scroll_y;

  int index = 0;
  for (const auto &item : items) {
    const float row_h = item.separator ? item_h * 0.25f
                        : item.height > 0.f ? item.height : item_h;
    out.row_rects[static_cast<size_t>(index)] = {
        placed.x + bw, cursor_y, std::max(0.f, width - bw * 2.f), row_h};
    cursor_y += row_h;
    if (item.separator) {
      // Transparent band: the list's surface shows through it, which is the
      // divider. A drawn rule would need to fit a band this thin, and the
      // theme's separator thickness is sized for full rows.
      div(ctx, mk(list.ent(), index),
          ComponentConfig::inherit_from(
              config, config.part_name(depth == 0
                          ? "menu_separator"
                          : fmt::format("{}_separator_{}", prefix, index)))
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
                   config, !item.debug_name.empty()
                               ? item.debug_name
                               : config.part_name(depth == 0
                               ? fmt::format("menu_item_{}", index)
                               : fmt::format("{}_item_{}", prefix, index)))
                   .with_size(ComponentSize{percent(1.0f), pixels(row_h)})
                   .disable_rounded_corners()
                   .without_border()
                   .with_label(item.render_row ? std::string{} : item.label)
                   .with_disabled(item.disabled);
    if (item.render_row && !item.label.empty())
      row.with_accessible_name(item.label);
    if (item.destructive && !item.disabled)
      row.with_custom_text_color(ctx.theme.error)
          .with_custom_hover_bg(
              colors::mix(ctx.theme.from_usage(Theme::Usage::Surface),
                          ctx.theme.error, 0.18f));
    const bool caller_set_padding =
        config.padding_explicitly_set || config.padding.top.dim != Dim::None ||
        config.padding.left.dim != Dim::None ||
        config.padding.bottom.dim != Dim::None ||
        config.padding.right.dim != Dim::None;
    if (!config.padding_is_default && caller_set_padding)
      row.with_padding(config.padding);
    // A button's absolute children measure from its box, so the mark and
    // shortcut below need no padding offset at all.
    detail::pad_button_if_unset(row);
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
      // The parent stays lit while its submenu is open, since neither the
      // pointer nor the focus ring is on it any more and the chain would
      // otherwise be unreadable. Hover override goes off with it: the fill is
      // already the hover fill, and deriving it twice would tint it again
      // whenever the pointer came back.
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
    if (item.render_row)
      item.render_row(item_el.ent(), highlighted);
    if (!item.render_row && !item.shortcut.empty()) {
      const float shortcut_pad = item_h * 0.25f;
      div(ctx, mk(item_el.ent(), 1),
          ComponentConfig::inherit_from(
              config, config.part_name(depth == 0
                          ? "menu_shortcut"
                          : fmt::format("{}_shortcut_{}", prefix, index)))
              .with_size(ComponentSize{pixels(measure.gutter - shortcut_pad),
                                       pixels(row_h)})
              .without_border()
              .with_transparent_bg()
              .with_absolute_position(width - measure.arrow_col -
                                          measure.gutter - bw,
                                      0.f)
              .with_label(item.shortcut)
              .with_alignment(TextAlignment::Right)
              .with_custom_text_color(item.destructive
                                          ? ctx.theme.error
                                          : accessory_color(highlighted))
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(layer + 1));
    }
    if (!item.render_row && item.checked && item.mark != MenuMark::None) {
      // The same drawn mark the checkbox draws, so it takes the same
      // style. A disabled row keeps its muted colour whatever was asked
      // for, because that muting is the state.
      const CheckboxMarkStyle mark_style =
          config.checkbox_mark_style.value_or(CheckboxMarkStyle{});
      const Color mark_color = item.disabled
          ? ctx.theme.from_usage(Theme::Usage::FontMuted)
          : mark_style.color.value_or(ctx.theme.from_usage(Theme::Usage::Font));
      const MenuMark mark = item.mark;
      div(ctx, mk(item_el.ent(), 2),
          ComponentConfig::inherit_from(
              config, config.part_name(depth == 0
                          ? fmt::format("menu_mark_{}", index)
                          : fmt::format("{}_mark_{}", prefix, index)))
              .with_size(ComponentSize{pixels(item_h), pixels(row_h)})
              .with_absolute_position(0.f, 0.f)
              .without_border()
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(layer + 1)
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
                } else if (mark == MenuMark::Mixed) {
                  // As wide as the check it stands in for and no taller than
                  // its stroke, centred on the row: at a glance it has to
                  // read as a third answer, not as a check seen edge on.
                  afterhours::draw_line_ex(
                      {x + size * 0.20f, r.y + r.height * 0.5f},
                      {x + size * 0.82f, r.y + r.height * 0.5f}, thickness,
                      mark_color);
                } else {
                  afterhours::draw_circle_v(
                      {r.x + r.width * 0.5f, r.y + r.height * 0.5f},
                      size * 0.22f, mark_color);
                }
              }));
    }
    if (item.has_submenu()) {
      // Drawn, not a glyph in the label: the chevron has to sit in its own
      // column at every row height, and a font may not carry one at all. It
      // points right even where the panel flips left, because it says "this
      // row goes deeper", not where the screen had room.
      const Color chevron_color =
          item.disabled
              ? ctx.theme.from_usage(Theme::Usage::FontMuted)
              : config.custom_text_color.has_value()
                    ? *config.custom_text_color
                    : config.text_color_usage != Theme::Usage::Default
                          ? ctx.theme.from_usage(config.text_color_usage)
                          : ctx.theme.from_usage(Theme::Usage::Font);
      div(ctx, mk(item_el.ent(), 3),
          ComponentConfig::inherit_from(
              config, config.part_name(fmt::format("{}_chevron_{}", prefix, index)))
              .with_size(ComponentSize{pixels(measure.arrow_col),
                                       pixels(row_h)})
              .with_absolute_position(width - measure.arrow_col - bw, 0.f)
              .without_border()
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(layer + 1)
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
//
// Rows with children open submenus beside them, to whatever depth the
// caller's tree goes. Hovering a parent opens it, clicking it or pressing
// Enter moves in, and the right and left arrows go deeper and shallower
// while up and down stay with the focused panel's tray. Escape peels one
// level, a press outside every panel closes the menu, and choosing a leaf at
// any depth closes all of it and returns the path to that leaf.
template <typename Container>
MenuSelection menu_list_selection(
    HasUIContext auto &ctx, EntityParent ep_pair, const Container &items,
    const RectangleType &anchor, bool &open,
    overlay::Placement preferred = overlay::Placement::Below,
    ComponentConfig config = ComponentConfig(),
    std::optional<MenuMotion> motion_cfg = std::nullopt) {
  auto [entity, parent] = deref(ep_pair);
  auto &state = entity.template addComponentIfMissing<HasMenuState>();
  if (motion_cfg) state.motion_cfg = motion_cfg;
  detail::advance_presence(ctx.dt, state);
  const std::span<const MenuItem> top(items);

  // The menu's own entity is a zero-size holder: the list hangs off it and is
  // absolutely positioned, but it still needs a UIComponent to be a parent.
  // Built even while closed: the list's screen placement is converted
  // through this holder's rect, so the holder needs a laid out rect
  // before the first open or the list lands a parent offset away for
  // one frame and snaps back on the next. Submenus hang off it too, which is
  // what keeps them out of a scrolling parent's clip.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, config.part_name("menu_root"))
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 config.part_name("menu_root"));

  if (!open && !top.empty() && state.motion_cfg &&
      state.was_open_last_frame && !state.exiting) {
    detail::dismiss_menu(ctx, state, false, entity.id, true);
    detail::begin_exit(state);
  }
  if ((!open && !state.exiting) || top.empty()) {
    detail::dismiss_menu(ctx, state, false, entity.id);
    state.exiting = false;
    detail::clear_menu_chain(state);
    state.last_pointer = ctx.mouse.pos;
    open = false;
    state.was_open_last_frame = false;
    return {};
  }
  const bool exiting_frame = state.exiting && !open;
  if (open && !state.was_open_last_frame) {
    // Presence resumes from a mid-exit fade; the chain doesn't, because a
    // reopened menu is a new menu.
    detail::begin_enter(state);
    detail::hide_menu_panels(state);
    detail::clear_menu_chain(state);
  }
  if (exiting_frame) {
    config.with_skip_tabbing(true);
    detail::truncate_menu_path(ctx, state, top);
  }

  bool pointer_moved = state.pointer_moved;
  state.pointer_moved = ctx.mouse.pos.x != state.last_pointer.x ||
                        ctx.mouse.pos.y != state.last_pointer.y;
  state.last_pointer = ctx.mouse.pos;
  if (!state.was_open_last_frame && !exiting_frame) {
    detail::clear_menu_chain(state);
    state.pointer_moved = false;
    pointer_moved = false;
  }
  const auto decision =
      detail::decide_menu_frame(ctx, state, entity.id, top, pointer_moved);

  const float item_h =
      detail::menu_px(ctx, config, config.size.y_axis, default_component_size.y);
  const float width =
      detail::menu_px(ctx, config, config.size.x_axis, anchor.width);

  std::vector<detail::BuiltMenuPanel> built;
  overlay::Placement submenu_side = overlay::Placement::Right;
  for (size_t depth = 0; depth <= state.open_path.size(); depth++) {
    const auto level =
        detail::menu_items_at(top, state.open_path, static_cast<int>(depth));
    overlay::Placed placed;
    detail::MenuPanelMeasure measure;
    RectangleType panel_anchor = anchor;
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
      // A submenu may use the screen's height less the inset its placement
      // keeps from every edge, then scroll. place_submenu decides the side:
      // it overlaps the parent so the pointer can't fall through a gap, flips
      // left at the right edge, and stays right when neither side fits rather
      // than jumping to whichever side is roomier this frame.
      measure = detail::measure_menu_panel(level, width, item_h,
                                           ctx.screen_height - 8.f);
      const auto &parent_panel = built.back();
      const int parent_row = state.open_path[depth - 1];
      panel_anchor = parent_panel.row_rects[static_cast<size_t>(parent_row)];
      placed = overlay::place_submenu(
          parent_panel.rect,
          parent_panel.row_rects[static_cast<size_t>(parent_row)].y, width,
          measure.bounded_h, ctx.screen_width, ctx.screen_height, 4.f, 4.f,
          submenu_side);
      submenu_side = placed.used;
    }
    const int open_row = depth < state.open_path.size()
                             ? state.open_path[depth]
                             : NO_MENU_SELECTION;
    built.push_back(detail::build_menu_panel(
        ctx, entity, level, static_cast<int>(depth), open_row, placed,
        measure, width, item_h, config, state, panel_anchor));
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

  if (exiting_frame)
    return {};
  if (!state.was_open_last_frame) {
    state.restore_focus = ctx.capture_focus_return();
    ctx.set_focus(state.panel);
  } else if (decision.pending_focus_depth >= 0 &&
             static_cast<size_t>(decision.pending_focus_depth) <
                 state.panels.size()) {
    ctx.set_focus(
        state.panels[static_cast<size_t>(decision.pending_focus_depth)],
        decision.pending_focus_source);
  }
  ctx.push_dismissal_layer(entity.id, state.panel,
                             std::remove_cvref_t<decltype(ctx)>::DismissalKind::Menu);
  if (decision.close_all)
    open = false;
  if (detail::dismiss_menu(ctx, state, open, entity.id,
                           state.motion_cfg.has_value())) {
    open = false;
    // Choosing something is the answer, so the whole chain goes now rather
    // than lingering over whatever the choice just did. Being dismissed
    // from outside isn't an answer, and that one fades.
    if (!decision.chosen.path.empty()) {
      state.exiting = false;
      detail::hide_menu_panels(state);
      detail::clear_menu_chain(state);
    } else if (state.motion_cfg) {
      detail::begin_exit(state);
      // The panels were built active this frame; dismissal makes them
      // inert now, not on the next rebuild.
      for (EntityID id : state.panels)
        if (auto panel = UICollectionHolder::getEntityForID(id);
            panel.valid())
          panel.asE().template addComponentIfMissing<Inert>();
    }
  }
  if (!open) ctx.remove_dismissal_layer(entity.id);
  state.was_open_last_frame = open;
  return decision.chosen;
}

namespace detail {
// The int result the flat entry points have always returned. A nested leaf
// has no honest spelling there -- the top index would tell the caller it
// chose the parent -- so it says what to call instead of guessing.
inline int plain_menu_index(const MenuSelection &chosen, EntityID menu,
                            const char *selection_fn) {
  if (chosen.path.empty())
    return NO_MENU_SELECTION;
  if (chosen.path.size() == 1)
    return chosen.path.front();
  warn_once(menu,
            "menu {} chose an item {} levels deep, which an int index can't "
            "name; use {} and read the path",
            menu, chosen.path.size(), selection_fn);
  return NO_MENU_SELECTION;
}
} // namespace detail

// The shared list for a flat menu. Returns the clicked index, or
// NO_MENU_SELECTION. Items with children still open submenus here, but a leaf
// under one needs menu_list_selection to be reported.
template <typename Container>
int menu_list(HasUIContext auto &ctx, EntityParent ep_pair,
              const Container &items, const RectangleType &anchor, bool &open,
              overlay::Placement preferred = overlay::Placement::Below,
              ComponentConfig config = ComponentConfig(),
              std::optional<MenuMotion> motion_cfg = std::nullopt) {
  const EntityID menu = deref(ep_pair).first.id;
  return detail::plain_menu_index(
      menu_list_selection(ctx, ep_pair, items, anchor, open, preferred,
                          config, motion_cfg),
      menu, "menu_list_selection");
}

// Trigger button plus a menu beneath it, reporting a submenu path.
template <typename Container>
MenuSelection dropdown_menu_selection(HasUIContext auto &ctx,
                                      EntityParent ep_pair,
                                      const std::string &label,
                                      const Container &items, bool &open,
                                      ComponentConfig config =
                                          ComponentConfig(),
                                      std::optional<MenuMotion> motion_cfg =
                                          std::nullopt) {
  auto [entity, parent] = deref(ep_pair);

  // Container for the trigger + the menu. Uses the caller's config rather than
  // inherit_from, which drops position -- the holder is what gets placed, and
  // the menu anchors to its rect.
  ComponentConfig holder = config;
  // Except the shadow, which menu_list puts on the panel. Left here it
  // painted behind the trigger even while the menu was closed, which was
  // the one place a shadow-configured dropdown did show one.
  holder.shadow_config.reset();
  holder.with_debug_name("dropdown_menu");
  init_component(ctx, ep_pair, holder, ComponentType::Div, false,
                 "dropdown_menu");

  // Square too: an open menu butts straight up against the trigger, and a
  // rounded trigger notches that seam.
  auto trigger =
      button(ctx, mk(entity, 0),
             ComponentConfig::inherit_from(config, config.part_name("dropdown_menu_trigger"))
                 .with_size(ComponentSize{percent(1.0f), config.size.y_axis})
                 .disable_rounded_corners()
                 .with_label(label));

  // The menu's own state, reached through the pair menu_list is about to
  // build: mk() is location-sensitive, so asking twice would name a second
  // entity. This is the same toggle popover's anchor spelling owns -- the
  // trigger used to flip `open` on its click, which reopened a menu the
  // press half of that click had just dismissed.
  auto menu_pair = mk(entity, 1);
  auto [menu_entity, menu_parent] = deref(menu_pair);
  (void)menu_parent;
  detail::apply_anchor_toggle(
      ctx, &menu_entity.template addComponentIfMissing<HasMenuState>(),
      trigger.ent(), open);

  const RectangleType anchor = entity.template get<UIComponent>().rect();
  return menu_list_selection(ctx, menu_pair, items, anchor, open,
                             overlay::Placement::Below, config, motion_cfg);
}

// Trigger button plus a menu beneath it.
template <typename Container>
int dropdown_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                  const std::string &label, const Container &items, bool &open,
                  ComponentConfig config = ComponentConfig(),
                  std::optional<MenuMotion> motion_cfg = std::nullopt) {
  const EntityID menu = deref(ep_pair).first.id;
  return detail::plain_menu_index(
      dropdown_menu_selection(ctx, ep_pair, label, items, open, config,
                              motion_cfg), menu,
      "dropdown_menu_selection");
}

// A menu at a point, for right-click. `at` is in screen space.
template <typename Container>
MenuSelection context_menu_selection(HasUIContext auto &ctx,
                                     EntityParent ep_pair,
                                     const Container &items,
                                     const Vector2Type &at, bool &open,
                                     ComponentConfig config =
                                         ComponentConfig(),
                                     std::optional<MenuMotion> motion_cfg =
                                         std::nullopt) {
  const RectangleType anchor{at.x, at.y, 0.f, 0.f};
  return menu_list_selection(ctx, ep_pair, items, anchor, open,
                             overlay::Placement::Below, config, motion_cfg);
}

template <typename Container>
int context_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                 const Container &items, const Vector2Type &at, bool &open,
                 ComponentConfig config = ComponentConfig(),
                 std::optional<MenuMotion> motion_cfg = std::nullopt) {
  const EntityID menu = deref(ep_pair).first.id;
  return detail::plain_menu_index(
      context_menu_selection(ctx, ep_pair, items, at, open, config,
                             motion_cfg), menu,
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

  if (was_open)
    ctx.push_dismissal_layer(entity.id, state.panel,
                             std::remove_cvref_t<decltype(ctx)>::DismissalKind::Popover);
  const bool dismissed =
      !was_exiting &&
      detail::dismiss_menu(ctx, state, open, entity.id,
                           state.motion_cfg.has_value());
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
      ComponentConfig::inherit_from(config, config.debug_name.empty()
                                                ? "popover_panel"
                                                : config.debug_name)
          .with_background(Theme::Usage::Surface)
          .with_size(ComponentSize{pixels(width), pixels(height)})
          .with_flex_direction(FlexDirection::Column)
          .with_absolute_position(placed.x - root_rect.x,
                                  placed.y - root_rect.y)
          .with_render_layer(config.render_layer + overlay::OVERLAY_BASE);
  detail::copy_panel_shadow(panel_config, config);
  if (state.exiting)
    panel_config.with_inert();
  auto panel = tray(ctx, mk(entity), panel_config);
  if (panel.ent().template has<HasColor>())
    panel.ent().template get<HasColor>().skip_hover_override = true;
  detail::apply_presence(panel.ent(), state, anchor, placed, width, height);

  state.panel = panel.ent().id;
  if (open)
    ctx.push_dismissal_layer(entity.id, state.panel,
                             std::remove_cvref_t<decltype(ctx)>::DismissalKind::Popover);
  if (!was_open && open) {
    state.restore_focus = ctx.capture_focus_return();
    ctx.set_focus(state.panel);
  }
  state.was_open_last_frame = open;

  return ElementResult{true, panel.ent()};
}

// The same popover, anchored to the element that opens it. This spelling
// owns the toggle: build the anchor, hand it over, and don't flip `open`
// for its click yourself.
//
//   auto anchor = button(ctx, mk(entity, 0), config.with_label("Colour"));
//   if (auto pop = popover(ctx, mk(entity, 1), anchor, open)) { ... }
//
// Re-clicking the anchor then closes the panel. With the rect spelling
// the press half of that click is an outside press that dismisses, and
// the click arrives a build or two later as a fresh toggle, so the panel
// reopened unless the caller hand-tracked press-began-while-open. The
// anchor needs a click listener (a button, usually); a plain div warns
// once and toggles nothing, which beats reading a div's always-true bool.
// Placement uses the anchor's screen rect, transforms included. Keep the
// rect spelling when there's no anchor element -- a point, a caret, a
// thing another system drew -- and own `open` there.
inline ElementResult
popover(HasUIContext auto &ctx, EntityParent ep_pair, Entity &anchor,
        bool &open, overlay::Placement preferred = overlay::Placement::Below,
        ComponentConfig config = ComponentConfig(),
        std::optional<MenuMotion> motion_cfg = std::nullopt) {
  auto [entity, parent] = deref(ep_pair);
  (void)parent;
  detail::apply_anchor_toggle(
      ctx,
      entity.template has<HasMenuState>()
          ? &entity.template get<HasMenuState>()
          : nullptr,
      anchor, open);
  return popover(ctx, ep_pair, detail::anchor_screen_rect(anchor), open,
                 preferred, config, motion_cfg);
}

inline ElementResult
popover(HasUIContext auto &ctx, EntityParent ep_pair,
        const ElementResult &anchor, bool &open,
        overlay::Placement preferred = overlay::Placement::Below,
        ComponentConfig config = ComponentConfig(),
        std::optional<MenuMotion> motion_cfg = std::nullopt) {
  return popover(ctx, ep_pair, anchor.ent(), open, preferred, config,
                 motion_cfg);
}

} // namespace imm
} // namespace ui
} // namespace afterhours
