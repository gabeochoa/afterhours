#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <chrono>
#include <cmath>
#include <numbers>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../../logging.h"
#include "../input_system.h"
#include "../polyline.h"
#include "component_init.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"
#include "overlay.h"
#include "text_selection.h"

namespace afterhours {

namespace ui {

namespace imm {

template <typename T> struct TreeNode {
  T data;
  std::vector<TreeNode<T>> children;
  bool is_leaf = false;
};

enum class TreeSelectionMode {
  // What the tree always did: one selected id, every click replaces it.
  Single,
  // Shift extends a range of visible rows from an anchor, and the platform
  // primary modifier (Cmd on macOS, Ctrl elsewhere) toggles single rows.
  Multiple,
};

enum class TreeDropKind {
  // Same parent the node came from; only its place among siblings moves.
  Reorder,
  // A different parent, the root list included.
  Reparent,
};

// A finished drop, for the caller to apply to its own data. The widget
// never edits the roots it was handed, and it queues this rather than
// calling back during the build, because moving a node while the row list
// still points into the old shape is how drag-and-drop corrupts outlines.
//
// target_index counts siblings after the dragged node has been removed,
// matching DragGroupState::Event, so applying it is an erase and an insert
// with no adjustment for which way the node travelled.
struct TreeDropEvent {
  std::string dragged_id;
  std::optional<std::string> source_parent_id;
  int source_index = 0;
  std::optional<std::string> target_parent_id;
  int target_index = 0;
  TreeDropKind kind = TreeDropKind::Reorder;
  // The row the pointer dropped onto, when it dropped into a row rather
  // than on a line between two. That row is target_parent_id.
  std::optional<std::string> into_id;
};

// Where a drag in flight would land right now. absent while the pointer is
// somewhere the node can't go, which is also when no line is drawn.
struct TreeDropTarget {
  std::optional<std::string> parent_id;
  int index = 0; // after removal, as in the event
  int depth = 0;
  int boundary = 0; // visible rows above the insertion line
  TreeDropKind kind = TreeDropKind::Reorder;
  std::optional<std::string> into_id;
};

struct HasTreeViewState : BaseComponent {
  std::unordered_set<std::string> expanded_nodes;
  // The primary selection: the only selection in Single mode, and the row
  // most recently touched in Multiple mode.
  std::string selected_node_id;
  // Multiple mode's full selection, the primary included. Collapsing a
  // parent doesn't clear it, because the rows still exist; the widget also
  // doesn't prune ids the caller removed from the roots, since that would
  // mean walking every collapsed subtree each frame to prove a negative.
  std::unordered_set<std::string> selected_node_ids;
  // Where the keyboard is. It can sit on an unselected row, because
  // Cmd+Down walks without disturbing the selection it walks away from.
  std::string cursor_node_id;
  // The fixed end of a Shift range. A plain click or key moves it, a Shift
  // one doesn't, which is the whole reason the range can shrink again.
  std::string selection_anchor_id;
  bool changed_since = false;
  // Node id -> row slot, so a row is the same entity wherever the tree puts
  // it. Keying rows by their visible index meant expanding one node handed
  // every row below it somebody else's focus, hover and animation state.
  std::unordered_map<std::string, EntityID> row_slots;
  EntityID next_row_slot = 0;

  bool is_expanded(const std::string &id) const {
    return expanded_nodes.contains(id);
  }

  void toggle_expanded(const std::string &id) {
    if (expanded_nodes.contains(id)) {
      expanded_nodes.erase(id);
    } else {
      expanded_nodes.insert(id);
    }
  }

  bool is_selected(const std::string &id) const {
    return selected_node_ids.contains(id) || selected_node_id == id;
  }

  // The supported way in from outside: writing selected_node_id alone seeds
  // an empty selection, but it can't say what should happen to the rest of
  // a multiple one, so the widget doesn't guess.
  void select_only(const std::string &id) {
    selected_node_ids = id.empty() ? std::unordered_set<std::string>{}
                                   : std::unordered_set<std::string>{id};
    selected_node_id = id;
    cursor_node_id = id;
    selection_anchor_id = id;
  }

  void clear_selection() {
    selected_node_ids.clear();
    selected_node_id.clear();
    selection_anchor_id.clear();
  }

  // Which entity showed which node on the last build, in visible order.
  // Rows keep their entities by node id, and focus and clicks still arrive
  // naming an entity, so this is the table back to the outline.
  struct BuiltRow {
    EntityID entity = -1;
    std::string id;
  };
  std::vector<BuiltRow> built_rows;

  // Finished drops waiting for the caller. The widget only ever adds to
  // this, so a caller that reads it late still sees every move in order.
  std::vector<TreeDropEvent> drop_events;

  std::vector<TreeDropEvent> take_drop_events() {
    auto taken = std::move(drop_events);
    drop_events.clear();
    return taken;
  }

  // The drag in flight, with where it would land. A caller painting its
  // own status line reads the same target the line is drawn from.
  struct Drag {
    std::string id;
    EntityID entity = -1;
    std::optional<TreeDropTarget> target;
  };
  std::optional<Drag> drag;
  // Pressed on a row but not yet past the drag threshold, so it's still a
  // click. Cancelled means Escape ended a drag the pointer hasn't let go
  // of, and holding still must not start it again.
  std::optional<Drag> drag_armed;
  bool drag_cancelled = false;
  EntityID suppress_click_entity = -1;
};

struct TreeRowInfo {
  int depth = 0;
  bool expandable = false;
  bool expanded = false;
  bool selected = false;
  // The keyboard cursor, which isn't always the selection (see above).
  // Default rows leave it to the focus ring; a custom row that paints its
  // own selection needs it to say where the next arrow starts.
  bool cursor = false;
  int visible_index = 0;
  // The row being dragged, and the row a drop would go into. Default rows
  // dim one and highlight the other; a custom row has to say it itself.
  bool dragging = false;
  bool drop_target = false;
  float chevron_degrees = 0.f; // 0 right, 90 down; in between while turning
};

struct HasTreeChevronState : BaseComponent {
  motion::AnimatedValue<float> angle;
  bool primed = false;
};

template <typename T> struct TreeViewConfig {
  float indent_width = 20.0f;
  float row_height = 28.0f;
  TreeSelectionMode selection_mode = TreeSelectionMode::Single;
  // Arrows, Home/End and Enter/Space, taken only while focus sits on one of
  // this tree's rows. Turn it off when the app owns those keys itself; the
  // rows go back to being plain buttons that Tab and the tabbing arrows
  // walk through.
  bool keyboard_navigation = true;
  // Drag a row to a line between rows or into a row that holds children,
  // with the move queued in HasTreeViewState::drop_events for the caller to
  // apply. Off by default, and turning it on moves row clicks from the
  // press to the release, because a press isn't a click yet when it might
  // still become a drag.
  bool drag_and_drop = false;
  // Refuse parents the data doesn't allow, on top of the widget's own rule
  // that a node can't land inside itself. Called with the root list as an
  // empty optional, and a refusal draws no line at all.
  std::function<bool(const std::string &dragged_id,
                     const std::optional<std::string> &parent_id)>
      can_drop = nullptr;
  // Off unless asked: the default row then draws a real chevron that turns,
  // instead of swapping ">" for "v" in the label.
  bool animate_chevron = false;
  float chevron_seconds = 0.15f;
  std::function<std::string(const T &)> get_label = nullptr;
  std::function<std::string(const T &)> get_id = nullptr;
  std::function<bool(const T &)> is_expandable = nullptr;
  std::function<void(Entity &row, const T &, const TreeRowInfo &)> render_row =
      nullptr;
};

// One row the tree is actually showing, in the order it shows it. The
// pointer borrows the caller's roots and lasts exactly as long as they do.
template <typename T> struct TreeVisibleRow {
  const TreeNode<T> *node = nullptr;
  std::string id;
  std::optional<std::string> parent_id;
  int depth = 0;
  int sibling_index = 0;
  bool expandable = false;
  bool expanded = false;
};

namespace detail {

template <typename T>
void collect_tree_rows(const TreeNode<T> &node,
                       const TreeViewConfig<T> &view_config,
                       const HasTreeViewState &state,
                       const std::optional<std::string> &parent_id, int depth,
                       int sibling_index,
                       std::vector<TreeVisibleRow<T>> &rows) {
  const std::string id = view_config.get_id(node.data);
  const bool expandable = view_config.is_expandable
                              ? view_config.is_expandable(node.data)
                              : !node.children.empty();
  const bool expanded = expandable && state.is_expanded(id);
  rows.push_back(TreeVisibleRow<T>{&node, id, parent_id, depth, sibling_index,
                                   expandable, expanded});
  if (!expanded)
    return;
  for (size_t i = 0; i < node.children.size(); i++)
    collect_tree_rows(node.children[i], view_config, state, id, depth + 1,
                      static_cast<int>(i), rows);
}

} // namespace detail

// The rows tree_view will build, before it builds them. Navigation, ranges
// and anything the caller layers on top all read this one list, so an arrow
// can't land on a row the paint doesn't show.
template <typename T>
std::vector<TreeVisibleRow<T>>
tree_visible_rows(const std::vector<TreeNode<T>> &roots,
                  const TreeViewConfig<T> &view_config,
                  const HasTreeViewState &state) {
  std::vector<TreeVisibleRow<T>> rows;
  if (!view_config.get_id)
    return rows;
  for (size_t i = 0; i < roots.size(); i++)
    detail::collect_tree_rows(roots[i], view_config, state, std::nullopt, 0,
                              static_cast<int>(i), rows);
  return rows;
}

namespace detail {

template <typename T>
int tree_row_index(const std::vector<TreeVisibleRow<T>> &rows,
                   const std::string &id) {
  if (id.empty())
    return -1;
  for (size_t i = 0; i < rows.size(); i++)
    if (rows[i].id == id)
      return static_cast<int>(i);
  return -1;
}

// Cmd on macOS, Ctrl elsewhere, matching default_keymap's platform chords.
// Accepting both everywhere would make macOS Ctrl+Down a tree walk it isn't.
inline uint8_t tree_primary_modifier() {
#if defined(__APPLE__)
  return input::KeyChord::MOD_SUPER;
#else
  return input::KeyChord::MOD_CTRL;
#endif
}

enum class TreeKey { None, Up, Down, Left, Right, Home, End, Press };

// Take this frame's tree key, if there is one. A fresh press beats a held
// key's repeat, or tapping Down while Up is still repeating would move the
// wrong way and leave the Down for tabbing to spend. Shift+Left arrives as
// TextSelectLeft, because default_keymap binds that chord explicitly and
// the input system suppresses the bare WidgetLeft it shares a key with.
// Enter and Space stay fused on purpose: the library binds both to
// WidgetPress, so a tree that told them apart would have to read raw keys
// and ignore an app that rebound either one.
template <typename Ctx> TreeKey take_tree_key(Ctx &ctx) {
  using Action = std::remove_cvref_t<decltype(ctx.last_action)>;
  if constexpr (magic_enum::enum_contains<Action>("WidgetUp"))
    if (ctx.pressed(Action::WidgetUp))
      return TreeKey::Up;
  if constexpr (magic_enum::enum_contains<Action>("WidgetDown"))
    if (ctx.pressed(Action::WidgetDown))
      return TreeKey::Down;
  if constexpr (magic_enum::enum_contains<Action>("WidgetLeft"))
    if (ctx.pressed(Action::WidgetLeft))
      return TreeKey::Left;
  if constexpr (magic_enum::enum_contains<Action>("WidgetRight"))
    if (ctx.pressed(Action::WidgetRight))
      return TreeKey::Right;
  if constexpr (magic_enum::enum_contains<Action>("TextSelectLeft"))
    if (ctx.pressed(Action::TextSelectLeft))
      return TreeKey::Left;
  if constexpr (magic_enum::enum_contains<Action>("TextSelectRight"))
    if (ctx.pressed(Action::TextSelectRight))
      return TreeKey::Right;
  // HOME is double-bound and one press carries one action name, whichever
  // the host enum put last. A focused tree owns the key either way.
  if constexpr (magic_enum::enum_contains<Action>("TextHome"))
    if (ctx.pressed(Action::TextHome))
      return TreeKey::Home;
  if constexpr (magic_enum::enum_contains<Action>("ScrollHome"))
    if (ctx.pressed(Action::ScrollHome))
      return TreeKey::Home;
  if constexpr (magic_enum::enum_contains<Action>("TextEnd"))
    if (ctx.pressed(Action::TextEnd))
      return TreeKey::End;
  if constexpr (magic_enum::enum_contains<Action>("ScrollEnd"))
    if (ctx.pressed(Action::ScrollEnd))
      return TreeKey::End;
  if constexpr (magic_enum::enum_contains<Action>("WidgetPress"))
    if (ctx.pressed(Action::WidgetPress))
      return TreeKey::Press;

  if constexpr (magic_enum::enum_contains<Action>("WidgetUp"))
    if (ctx.pressed_or_repeat(Action::WidgetUp))
      return TreeKey::Up;
  if constexpr (magic_enum::enum_contains<Action>("WidgetDown"))
    if (ctx.pressed_or_repeat(Action::WidgetDown))
      return TreeKey::Down;
  if constexpr (magic_enum::enum_contains<Action>("WidgetLeft"))
    if (ctx.pressed_or_repeat(Action::WidgetLeft))
      return TreeKey::Left;
  if constexpr (magic_enum::enum_contains<Action>("WidgetRight"))
    if (ctx.pressed_or_repeat(Action::WidgetRight))
      return TreeKey::Right;
  if constexpr (magic_enum::enum_contains<Action>("TextSelectLeft"))
    if (ctx.pressed_or_repeat(Action::TextSelectLeft))
      return TreeKey::Left;
  if constexpr (magic_enum::enum_contains<Action>("TextSelectRight"))
    if (ctx.pressed_or_repeat(Action::TextSelectRight))
      return TreeKey::Right;
  return TreeKey::None;
}

// The selection half of a move, shared by keys and clicks so Shift means
// one thing. Rows must already show the shape the move left behind, or a
// range over a just-expanded node stops at the old shape.
template <typename T>
void tree_apply_selection(HasTreeViewState &state,
                          const std::vector<TreeVisibleRow<T>> &rows,
                          bool multiple, uint8_t modifiers,
                          bool keep_on_primary) {
  const bool shift = modifiers & input::KeyChord::MOD_SHIFT;
  const bool primary = modifiers & tree_primary_modifier();
  if (multiple && keep_on_primary && primary && !shift)
    return;
  if (multiple && shift) {
    const int anchor = tree_row_index(rows, state.selection_anchor_id);
    const int cursor = tree_row_index(rows, state.cursor_node_id);
    if (anchor >= 0 && cursor >= 0) {
      state.selected_node_ids.clear();
      for (int i = std::min(anchor, cursor); i <= std::max(anchor, cursor);
           i++)
        state.selected_node_ids.insert(rows[static_cast<size_t>(i)].id);
      state.selected_node_id = state.cursor_node_id;
      return;
    }
  }
  state.select_only(state.cursor_node_id);
}

// Cmd/Ctrl on one row. Removing the primary hands that job to the first
// selected row still showing, because is_selected trusts the primary and
// a stale one would keep painting the row just turned off.
template <typename T>
void tree_toggle_selected(HasTreeViewState &state,
                          const std::vector<TreeVisibleRow<T>> &rows,
                          const std::string &id) {
  if (state.selected_node_ids.contains(id))
    state.selected_node_ids.erase(id);
  else
    state.selected_node_ids.insert(id);
  state.selection_anchor_id = id;
  if (state.selected_node_ids.contains(id)) {
    state.selected_node_id = id;
    return;
  }
  if (state.selected_node_id != id)
    return;
  state.selected_node_id.clear();
  for (const auto &row : rows)
    if (state.selected_node_ids.contains(row.id)) {
      state.selected_node_id = row.id;
      return;
    }
  if (!state.selected_node_ids.empty())
    state.selected_node_id = *state.selected_node_ids.begin();
}

// Bring the cursor row inside the viewport by the smallest amount that
// shows it whole. Geometry comes from the last build, which is the only
// layout that exists while this one is being built; a row that wasn't in
// it falls back to the uniform row height. RevealKeyboardFocus would get
// there too, but only in an app that registers it, and only once visual
// focus has been recomputed.
template <typename T>
void tree_reveal_cursor(Entity &scroll_entity, const HasTreeViewState &state,
                        const std::vector<TreeVisibleRow<T>> &rows,
                        float row_height) {
  if (!scroll_entity.has<HasScrollView>() || !scroll_entity.has<UIComponent>())
    return;
  auto &scroll = scroll_entity.get<HasScrollView>();
  if (!scroll.viewport_size.has_value() || scroll.viewport_size->y <= 0.f)
    return;
  const int index = tree_row_index(rows, state.cursor_node_id);
  if (index < 0)
    return;

  float top = static_cast<float>(index) * row_height;
  float height = row_height;
  for (const auto &built : state.built_rows) {
    if (built.id != state.cursor_node_id)
      continue;
    auto opt = UICollectionHolder::getEntityForID(built.entity);
    if (opt.valid() && opt.asE().has<UIComponent>()) {
      const RectangleType rect = opt.asE().get<UIComponent>().rect();
      if (rect.height > 0.f) {
        top = rect.y - scroll_entity.get<UIComponent>().rect().y;
        height = rect.height;
      }
    }
    break;
  }

  float offset = scroll.scroll_offset.y;
  if (top < offset)
    offset = top;
  else if (top + height > offset + scroll.viewport_size->y)
    offset = top + height - scroll.viewport_size->y;
  if (offset != scroll.scroll_offset.y)
    scroll.scroll_to({scroll.scroll_offset.x, offset});
}

// Row geometry from the last build: layout space for placing the line
// inside the scroll content, drawn space for asking where the pointer is.
// A row that wasn't in the last build gets the uniform row height where it
// should land, so a tree the caller just reshaped doesn't lose its drag.
struct TreeRowGeometry {
  RectangleType layout{};
  RectangleType drawn{};
};

template <typename T>
std::vector<TreeRowGeometry>
tree_row_geometry(Entity &scroll_entity, const HasTreeViewState &state,
                  const std::vector<TreeVisibleRow<T>> &rows,
                  float row_height) {
  const RectangleType view = scroll_entity.get<UIComponent>().rect();
  const RectangleType view_drawn =
      ui::detail::apply_ancestor_transform(scroll_entity, view);
  const Vector2Type offset = scroll_entity.has<HasScrollView>()
                                 ? scroll_entity.get<HasScrollView>().scroll_offset
                                 : Vector2Type{};
  std::vector<TreeRowGeometry> geometry;
  for (size_t i = 0; i < rows.size(); i++) {
    TreeRowGeometry row;
    row.layout = {view.x, view.y + static_cast<float>(i) * row_height,
                  view.width, row_height};
    row.drawn = {view_drawn.x - offset.x,
                 row.layout.y + (view_drawn.y - view.y) - offset.y, view.width,
                 row_height};
    for (const auto &built : state.built_rows) {
      if (built.id != rows[i].id)
        continue;
      auto opt = UICollectionHolder::getEntityForID(built.entity);
      if (opt.valid() && opt.asE().has<UIComponent>()) {
        const RectangleType rect = opt.asE().get<UIComponent>().rect();
        if (rect.width > 0.f && rect.height > 0.f) {
          row.layout = rect;
          row.drawn = ui::detail::apply_ancestor_transform(opt.asE(), rect);
        }
      }
      break;
    }
    geometry.push_back(row);
  }
  return geometry;
}

template <typename T>
bool tree_is_descendant(const std::vector<TreeVisibleRow<T>> &rows,
                        const std::string &ancestor, const std::string &id) {
  const int index = tree_row_index(rows, id);
  if (index < 0)
    return false;
  std::optional<std::string> parent = rows[static_cast<size_t>(index)].parent_id;
  for (int guard = 0; parent && guard < 256; guard++) {
    if (*parent == ancestor)
      return true;
    const int at = tree_row_index(rows, *parent);
    if (at < 0)
      return false;
    parent = rows[static_cast<size_t>(at)].parent_id;
  }
  return false;
}

// Turn a parent and a place among its children into a target, or refuse it.
// The place arrives counting the dragged node where it still sits, because
// that's what the visible rows show; it leaves counting the list without it.
template <typename T>
std::optional<TreeDropTarget> tree_make_target(
    const std::vector<TreeVisibleRow<T>> &rows,
    const TreeViewConfig<T> &view_config, const TreeVisibleRow<T> &source,
    std::optional<std::string> parent_id, int insertion_index, int depth,
    int boundary, std::optional<std::string> into_id) {
  if (parent_id &&
      (*parent_id == source.id ||
       tree_is_descendant(rows, source.id, *parent_id)))
    return std::nullopt;
  if (view_config.can_drop && !view_config.can_drop(source.id, parent_id))
    return std::nullopt;
  const bool same_parent = parent_id == source.parent_id;
  if (same_parent && (insertion_index == source.sibling_index ||
                      insertion_index == source.sibling_index + 1))
    return std::nullopt; // the node already sits exactly there
  const int index = same_parent && insertion_index > source.sibling_index
                        ? insertion_index - 1
                        : insertion_index;
  return TreeDropTarget{parent_id,
                        index,
                        depth,
                        boundary,
                        same_parent ? TreeDropKind::Reorder
                                    : TreeDropKind::Reparent,
                        into_id};
}

// Where the pointer would drop the dragged node.
//
// The middle of a row that can hold children means into that row, at its
// end. Everything else is the nearest boundary between rows, and the
// pointer's x picks the depth, because the boundary under an expanded
// subtree is two different places: the last child of that subtree, or the
// next root. Only depths the boundary can really mean are offered, and a
// depth the node can't take shows no line rather than silently clamping to
// a shallower one the pointer didn't ask for.
template <typename T>
std::optional<TreeDropTarget> tree_drop_target(
    Entity &scroll_entity, const std::vector<TreeVisibleRow<T>> &rows,
    const std::vector<TreeRowGeometry> &geometry,
    const TreeViewConfig<T> &view_config, const TreeVisibleRow<T> &source,
    input::MousePosition pointer) {
  if (rows.empty() || geometry.size() != rows.size())
    return std::nullopt;
  const RectangleType view = ui::detail::apply_ancestor_transform(
      scroll_entity, scroll_entity.get<UIComponent>().rect());
  if (pointer.x < view.x || pointer.x > view.x + view.width ||
      pointer.y < view.y || pointer.y > view.y + view.height)
    return std::nullopt;

  for (size_t i = 0; i < rows.size(); i++) {
    const RectangleType &rect = geometry[i].drawn;
    if (!rows[i].expandable || pointer.y < rect.y + rect.height * 0.25f ||
        pointer.y > rect.y + rect.height * 0.75f)
      continue;
    return tree_make_target(
        rows, view_config, source, rows[i].id,
        static_cast<int>(rows[i].node->children.size()), rows[i].depth + 1,
        static_cast<int>(i), rows[i].id);
  }

  int boundary = 0;
  for (size_t i = 0; i < rows.size(); i++)
    if (pointer.y >= geometry[i].drawn.y + geometry[i].drawn.height / 2.f)
      boundary = static_cast<int>(i) + 1;

  const int count = static_cast<int>(rows.size());
  int shallowest = 0;
  int deepest = 0;
  if (boundary == 0) {
    shallowest = deepest = rows.front().depth;
  } else if (boundary == count) {
    const auto &last = rows.back();
    deepest = last.depth + (last.expanded ? 1 : 0);
  } else {
    shallowest = rows[static_cast<size_t>(boundary)].depth;
    const auto &above = rows[static_cast<size_t>(boundary - 1)];
    deepest = std::max(shallowest, above.depth + (above.expanded &&
                                                           above.node->children.empty()
                                                       ? 1
                                                       : 0));
  }
  const float indent = std::max(1.f, view_config.indent_width);
  const int wanted = static_cast<int>(
      (pointer.x - view.x + indent / 2.f) / indent);
  const int depth = std::clamp(wanted, shallowest, deepest);

  if (depth == 0) {
    int index = 0;
    for (int i = 0; i < boundary; i++)
      if (rows[static_cast<size_t>(i)].depth == 0)
        index++;
    return tree_make_target(rows, view_config, source, std::nullopt, index,
                            depth, boundary, std::nullopt);
  }
  std::optional<std::string> parent_id;
  for (int i = boundary - 1; i >= 0; i--)
    if (rows[static_cast<size_t>(i)].depth == depth - 1) {
      parent_id = rows[static_cast<size_t>(i)].id;
      break;
    }
  if (!parent_id)
    return std::nullopt;
  int index = 0;
  for (int i = 0; i < boundary; i++)
    if (rows[static_cast<size_t>(i)].parent_id == parent_id)
      index++;
  return tree_make_target(rows, view_config, source, parent_id, index, depth,
                          boundary, std::nullopt);
}

} // namespace detail

template <typename T>
ElementResult tree_view(HasUIContext auto &ctx, EntityParent ep_pair,
                        const std::vector<TreeNode<T>> &roots,
                        const TreeViewConfig<T> &view_config,
                        ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  // Required callbacks; invoking empty ones throws bad_function_call.
  if (!view_config.get_id || !view_config.get_label) {
    static std::atomic_bool logged = false;
    if (!logged.exchange(true))
      log_error("tree_view: TreeViewConfig requires get_id and get_label; "
                "rendering nothing");
    return ElementResult{false, entity};
  }

  // Default size: expand to fill parent
  if (config.size.is_default) {
    config.with_size(ComponentSize{expand(), expand()});
  }

  config.with_flex_direction(FlexDirection::Column);
  init_component(ctx, ep_pair, config, ComponentType::Div, false, "tree_view");

  auto &state = init_state<HasTreeViewState>(entity, [&](auto &) {});

  // Scrollable container
  auto scroll_config = ComponentConfig::inherit_from(config, "tree_scroll")
                           .with_size(ComponentSize{percent(1.0f), expand()})
                           .with_overflow(Overflow::Scroll, Axis::Y)
                           .with_flex_direction(FlexDirection::Column)
                           .with_custom_background(colors::transparent());

  auto scroll_pair = mk(entity);
  auto [scroll_entity, scroll_parent] = deref(scroll_pair);
  div(ctx, scroll_pair, scroll_config);

  const bool multiple =
      view_config.selection_mode == TreeSelectionMode::Multiple;
  const bool input_allowed =
      !config.disabled && ctx.is_input_allowed(entity.id) &&
      !ctx.pointer_is_owned_externally();

  // One selection in Single mode whatever a previous mode left behind, and
  // a caller's lone selected_node_id seeds an empty multiple one.
  if (!multiple) {
    state.selected_node_ids =
        state.selected_node_id.empty()
            ? std::unordered_set<std::string>{}
            : std::unordered_set<std::string>{state.selected_node_id};
  } else if (state.selected_node_ids.empty() &&
             !state.selected_node_id.empty()) {
    state.selected_node_ids.insert(state.selected_node_id);
  }
  if (state.selection_anchor_id.empty())
    state.selection_anchor_id = state.selected_node_id;

  auto rows = tree_visible_rows(roots, view_config, state);

  // Tab may have put focus on a row the cursor knows nothing about, so the
  // focused entity wins over the remembered cursor. A control inside a
  // custom row isn't in the table and keeps its own keys.
  std::optional<std::string> focused_id;
  for (const auto &built : state.built_rows)
    if (built.entity == ctx.focus_id)
      focused_id = built.id;
  if (focused_id && detail::tree_row_index(rows, *focused_id) >= 0)
    state.cursor_node_id = *focused_id;
  if (detail::tree_row_index(rows, state.cursor_node_id) < 0)
    state.cursor_node_id =
        detail::tree_row_index(rows, state.selected_node_id) >= 0
            ? state.selected_node_id
            : rows.empty() ? std::string{} : rows.front().id;

  std::optional<FocusSource> refocus;

  // A drop's own release can also read as a click on the row it started
  // from, so that one click is dropped. Only the next build's, though:
  // holding the suppression any longer would eat an honest click later.
  const EntityID suppressed_click = state.suppress_click_entity;
  state.suppress_click_entity = -1;

  // Drag state, run off the last build's geometry because this build hasn't
  // laid anything out yet. Arming reads active_id rather than hit-testing
  // here, so ResolveHitTarget stays the one thing that decides which
  // element a press belonged to, overlays above the tree included.
  if (view_config.drag_and_drop && input_allowed && !rows.empty()) {
    using Action = std::remove_cvref_t<decltype(ctx.last_action)>;
    bool escape = false;
    if (state.drag || state.drag_armed)
      if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
        escape = ctx.pressed(Action::MenuBack);
    if (escape) {
      if (state.drag) {
        state.drag_armed = state.drag;
        state.drag_armed->target.reset();
        state.drag.reset();
      }
      state.drag_cancelled = true;
    }

    const auto retarget = [&] {
      const int source_at = detail::tree_row_index(rows, state.drag->id);
      if (source_at < 0) {
        state.drag_armed = state.drag;
        state.drag.reset();
        state.drag_cancelled = true;
        return false;
      }
      const auto geometry = detail::tree_row_geometry(
          scroll_entity, state, rows, view_config.row_height);
      state.drag->target = detail::tree_drop_target(
          scroll_entity, rows, geometry, view_config,
          rows[static_cast<size_t>(source_at)], ctx.mouse.pos);
      return true;
    };

    if (!ctx.mouse.left_down) {
      if (state.drag && retarget()) {
        if (state.drag->target) {
          const auto &source =
              rows[static_cast<size_t>(
                  detail::tree_row_index(rows, state.drag->id))];
          const auto &target = *state.drag->target;
          state.drop_events.push_back(TreeDropEvent{
              source.id, source.parent_id, source.sibling_index,
              target.parent_id, target.index, target.kind, target.into_id});
          state.changed_since = true;
        }
        // Even a refused or out-of-bounds release isn't a click.
        state.suppress_click_entity = state.drag->entity;
        state.drag.reset();
      }
      if (state.drag_cancelled && state.drag_armed)
        state.suppress_click_entity = state.drag_armed->entity;
      state.drag_armed.reset();
      state.drag_cancelled = false;
    } else if (!state.drag_cancelled) {
      if (!state.drag && !state.drag_armed) {
        for (const auto &built : state.built_rows) {
          if (built.entity != ctx.active_id ||
              detail::tree_row_index(rows, built.id) < 0)
            continue;
          state.drag_armed = HasTreeViewState::Drag{built.id, built.entity,
                                                    std::nullopt};
          state.cursor_node_id = built.id;
          refocus = FocusSource::Pointer;
          break;
        }
      }
      if (!state.drag && state.drag_armed && ctx.mouse.press_moved) {
        state.drag = state.drag_armed;
        state.drag_armed.reset();
        if (!state.is_selected(state.drag->id))
          state.select_only(state.drag->id);
        state.cursor_node_id = state.drag->id;
        refocus = FocusSource::Pointer;
      }
      if (state.drag) {
        // Holding the pointer near an edge scrolls the outline under it,
        // at the flat drag groups' pace, or a long tree can only be
        // rearranged within one screenful.
        if (ctx.dt > 0.f && scroll_entity.has<HasScrollView>()) {
          auto &scroll = scroll_entity.get<HasScrollView>();
          const RectangleType view =
              ui::detail::apply_ancestor_transform(
                  scroll_entity, scroll_entity.get<UIComponent>().rect());
          const float margin = DragGroupState::edge_scroll_margin_px;
          float delta = 0.f;
          if (ctx.mouse.pos.y < view.y + margin)
            delta = -DragGroupState::edge_scroll_speed_px_s * ctx.dt *
                    (1.f - std::max(0.f, ctx.mouse.pos.y - view.y) / margin);
          else if (ctx.mouse.pos.y > view.y + view.height - margin)
            delta = DragGroupState::edge_scroll_speed_px_s * ctx.dt *
                    (1.f - std::max(0.f, view.y + view.height -
                                             ctx.mouse.pos.y) /
                               margin);
          if (delta != 0.f) {
            scroll.scroll_to_axis(Axis::Y, scroll.scroll_offset.y + delta);
          }
        }
        retarget();
      }
    }
  } else {
    state.drag.reset();
    state.drag_armed.reset();
    state.drag_cancelled = false;
  }

  // Clicks recorded after last frame's layout, read before any row exists
  // this frame. That ordering is what lets the children of a node this
  // click expands appear now rather than a frame later. Modifiers are the
  // ones held at this build, the frame after the press; the click listener
  // doesn't carry its own, and a Shift released inside that frame reads as
  // a plain click.
  if (input_allowed && !state.drag) {
    for (const auto &built : state.built_rows) {
      auto opt = UICollectionHolder::getEntityForID(built.entity);
      if (!opt.valid() || !opt.asE().template has<HasClickListener>() ||
          !opt.asE().template get<HasClickListener>().down)
        continue;
      opt.asE().template get<HasClickListener>().down = false;
      if (built.entity == suppressed_click)
        continue;
      const int index = detail::tree_row_index(rows, built.id);
      if (index < 0)
        continue;
      const uint8_t modifiers = input::get_current_modifiers();
      const bool shift = modifiers & input::KeyChord::MOD_SHIFT;
      const bool primary = modifiers & detail::tree_primary_modifier();
      if (detail::tree_row_index(rows, state.selection_anchor_id) < 0)
        state.selection_anchor_id = state.cursor_node_id;
      state.cursor_node_id = built.id;
      if (multiple && primary && !shift) {
        // Toggling a row is not opening it, so expansion doesn't move.
        detail::tree_toggle_selected(state, rows, built.id);
      } else if (multiple && shift) {
        detail::tree_apply_selection(state, rows, multiple, modifiers, false);
      } else {
        if (rows[static_cast<size_t>(index)].expandable)
          state.toggle_expanded(built.id);
        state.select_only(built.id);
        rows = tree_visible_rows(roots, view_config, state);
      }
      state.changed_since = true;
      if (ctx.focus_id == built.entity)
        refocus = ctx.focus_modality;
      break;
    }
  }

  if (input_allowed && view_config.keyboard_navigation && focused_id &&
      !state.drag && !rows.empty()) {
    const detail::TreeKey key = detail::take_tree_key(ctx);
    if (key != detail::TreeKey::None) {
      const uint8_t modifiers = input::get_current_modifiers();
      const bool shift = modifiers & input::KeyChord::MOD_SHIFT;
      const bool primary = modifiers & detail::tree_primary_modifier();
      const std::string before_cursor = state.cursor_node_id;
      const auto before_selection = state.selected_node_ids;
      const auto before_expanded = state.expanded_nodes;
      if (detail::tree_row_index(rows, state.selection_anchor_id) < 0)
        state.selection_anchor_id = state.cursor_node_id;

      int index = detail::tree_row_index(rows, state.cursor_node_id);
      if (index < 0)
        index = 0;
      // A copy: expanding or collapsing replaces rows under it.
      const auto row = rows[static_cast<size_t>(index)];

      if (key == detail::TreeKey::Press) {
        if (multiple && primary && !shift) {
          detail::tree_toggle_selected(state, rows, row.id);
        } else if (multiple && shift) {
          detail::tree_apply_selection(state, rows, multiple, modifiers,
                                       false);
        } else {
          // The old plain-button outcome, a frame sooner: Enter on a
          // focused row fired its click, and the click toggled and
          // selected it.
          if (row.expandable)
            state.toggle_expanded(row.id);
          state.select_only(row.id);
          rows = tree_visible_rows(roots, view_config, state);
        }
        state.changed_since = true;
      } else {
        switch (key) {
        case detail::TreeKey::Up:
          index = std::max(0, index - 1);
          break;
        case detail::TreeKey::Down:
          index = std::min(static_cast<int>(rows.size()) - 1, index + 1);
          break;
        case detail::TreeKey::Home:
          index = 0;
          break;
        case detail::TreeKey::End:
          index = static_cast<int>(rows.size()) - 1;
          break;
        case detail::TreeKey::Right:
          // Open a closed node where it stands, then walk into it. Two
          // presses on purpose: expanding and leaving in one would make
          // the first child impossible to skip past.
          if (row.expandable && !row.expanded) {
            state.expanded_nodes.insert(row.id);
            rows = tree_visible_rows(roots, view_config, state);
            index = std::max(0, detail::tree_row_index(rows, row.id));
          } else if (row.expanded &&
                     index + 1 < static_cast<int>(rows.size()) &&
                     rows[static_cast<size_t>(index + 1)].parent_id == row.id) {
            index += 1;
          }
          break;
        case detail::TreeKey::Left:
          if (row.expanded) {
            state.expanded_nodes.erase(row.id);
            rows = tree_visible_rows(roots, view_config, state);
            index = std::max(0, detail::tree_row_index(rows, row.id));
          } else if (row.parent_id) {
            index = std::max(0, detail::tree_row_index(rows, *row.parent_id));
          }
          break;
        case detail::TreeKey::None:
        case detail::TreeKey::Press:
          break;
        }
        state.cursor_node_id = rows[static_cast<size_t>(index)].id;
        detail::tree_apply_selection(state, rows, multiple, modifiers, true);
      }

      // A key that clamped against the end isn't a change, a press always
      // is, matching what a click on the same leaf has always reported.
      if (state.cursor_node_id != before_cursor ||
          state.selected_node_ids != before_selection ||
          state.expanded_nodes != before_expanded)
        state.changed_since = true;
      detail::tree_reveal_cursor(scroll_entity, state, rows,
                                 view_config.row_height);
      refocus = FocusSource::Explicit;
    }
  }

  std::vector<HasTreeViewState::BuiltRow> built_now;
  built_now.reserve(rows.size());
  for (size_t child_index = 0; child_index < rows.size(); child_index++) {
    const auto &visible = rows[child_index];
    const auto &node = *visible.node;
    const std::string label = view_config.get_label(node.data);
    const bool is_selected = state.is_selected(visible.id);
    const bool is_dragging = state.drag && state.drag->id == visible.id;
    const bool is_drop_target = state.drag && state.drag->target &&
                                state.drag->target->into_id == visible.id;
    const float indent_px =
        static_cast<float>(visible.depth) * view_config.indent_width;

    std::string arrow =
        visible.expandable ? (visible.expanded ? "v " : "> ") : "  ";
    std::string row_label = arrow + label;

    auto row_config = ComponentConfig::inherit_from(config, "tree_row")
                          .with_size(ComponentSize{
                              percent(1.0f), pixels(view_config.row_height)})
                          .with_flex_direction(FlexDirection::Row)
                          .with_align_items(AlignItems::Center)
                          .with_no_wrap()
                          .with_padding(Padding::Left(pixels(indent_px)));

    if (view_config.drag_and_drop)
      row_config.with_click_activation(ClickActivationMode::Release);
    if (is_drop_target) {
      // The whole row, not a line: the node is going inside this one, and
      // a line at its edge would promise a sibling instead.
      row_config.with_custom_background(ctx.theme.secondary)
          .with_border(ctx.theme.accent, pixels(2.f));
    } else if (is_selected) {
      row_config.with_color_usage(Theme::Usage::Primary);
    } else {
      row_config.with_custom_background(colors::transparent());
    }
    // Dimmed where it still sits rather than removed. Taking the row out
    // would close the gap under the pointer and move every boundary the
    // drag is being aimed at.
    if (is_dragging)
      row_config.with_opacity(0.45f);

    auto [slot_it, inserted] =
        state.row_slots.try_emplace(visible.id, state.next_row_slot);
    if (inserted)
      state.next_row_slot++;
    auto row = button(
        ctx,
        mk_keyed(scroll_entity, slot_it->second,
                 std::hash<std::string>{}(visible.id) + 1),
        row_config);
    // The chevron turns on the row's own entity, which the node keeps
    // wherever the outline puts it.
    float chevron = visible.expanded ? 90.f : 0.f;
    if (view_config.animate_chevron && visible.expandable) {
      auto &cs =
          row.ent().template addComponentIfMissing<HasTreeChevronState>();
      if (!cs.primed) {
        cs.primed = true;
        cs.angle.snap(chevron);
      }
      cs.angle.set(chevron, motion::ease(std::max(view_config.chevron_seconds,
                                                  0.f),
                                         motion::ease_out_strong()));
      cs.angle.advance(std::isfinite(ctx.dt)
                           ? motion::scaled_dt(std::max(ctx.dt, 0.f))
                           : 0.f);
      chevron = cs.angle.value();
    }
    built_now.push_back({row.ent().id, visible.id});
    // Focus follows the cursor by node, so expanding a node above it can't
    // leave the ring on whichever row inherited the entity. That has to
    // hold on builds with no input in them too: a caller applying a queued
    // drop changes the outline between builds, and a focus left on the old
    // index would name a different node by the next one.
    if (visible.id == state.cursor_node_id &&
        (refocus || (focused_id && ctx.focus_id != row.ent().id)))
      // Grab when nothing happened: keeping focus on its node isn't an
      // interaction, and it mustn't cancel a pending semantic request.
      ctx.set_focus(row.ent().id, refocus.value_or(FocusSource::Grab));

    if (view_config.render_row) {
      view_config.render_row(
          row.ent(), node.data,
          TreeRowInfo{.depth = visible.depth,
                      .expandable = visible.expandable,
                      .expanded = visible.expanded,
                      .selected = is_selected,
                      .cursor = visible.id == state.cursor_node_id,
                      .visible_index = static_cast<int>(child_index),
                      .dragging = is_dragging,
                      .drop_target = is_drop_target,
                      .chevron_degrees = chevron});
    } else if (view_config.animate_chevron) {
      const Color ink = config.custom_text_color.value_or(ctx.theme.font);
      ComponentConfig chevron_cfg{};
      chevron_cfg.with_debug_name("tree_chevron")
          .with_size(ComponentSize{pixels(18.f), pixels(18.f)})
          .with_transparent_bg()
          .with_ignore_pointer_events(true)
          .with_skip_tabbing(true);
      if (visible.expandable)
        chevron_cfg.with_on_draw_fg([chevron, ink](RectangleType r) {
          const float inset = 4.f;
          auto pts = polyline::chevron_points_in_rect(
              {r.x + inset, r.y + inset, r.width - 2.f * inset,
               r.height - 2.f * inset},
              polyline::ChevronDirection::Right);
          const Vector2Type c{r.x + r.width / 2.f, r.y + r.height / 2.f};
          const float rad = chevron * std::numbers::pi_v<float> / 180.f;
          const float cs = std::cos(rad), sn = std::sin(rad);
          auto turn = [&](Vector2Type q) {
            return Vector2Type{c.x + (q.x - c.x) * cs - (q.y - c.y) * sn,
                               c.y + (q.x - c.x) * sn + (q.y - c.y) * cs};
          };
          polyline::draw_chevron(
              {turn(pts.first), turn(pts.tip), turn(pts.second)}, 2.f, ink);
        });
      div(ctx, mk(row.ent(), 0), chevron_cfg);
      div(ctx, mk(row.ent(), 1),
          ComponentConfig::inherit_from(config, "tree_row_label")
              .with_size(ComponentSize{expand(), percent(1.0f)})
              .with_label(label)
              .with_alignment(TextAlignment::Left)
              .with_align_items(AlignItems::Center)
              .with_color_usage(Theme::Usage::None)
              .with_skip_tabbing(true));
    } else {
      div(ctx, mk(row.ent(), 0),
          ComponentConfig::inherit_from(config, "tree_row_label")
              .with_size(ComponentSize{expand(), percent(1.0f)})
              .with_label(row_label)
              .with_alignment(TextAlignment::Left)
              .with_color_usage(Theme::Usage::None)
              .with_skip_tabbing(true));
    }
  }

  // The line and the ghost are ordinary divs, so both renderers paint them
  // and neither needs a drag case. The line lives inside the scroll
  // content and gets its clip and offset for free; the ghost hangs off the
  // tree itself, because a pointer near an edge shouldn't have its row
  // scissored away by the viewport it's about to scroll.
  if (state.drag) {
    const auto geometry = detail::tree_row_geometry(
        scroll_entity, state, rows, view_config.row_height);
    const RectangleType view = scroll_entity.get<UIComponent>().rect();
    if (state.drag->target && !state.drag->target->into_id &&
        !geometry.empty()) {
      const auto &target = *state.drag->target;
      const float boundary_y =
          target.boundary < static_cast<int>(geometry.size())
              ? geometry[static_cast<size_t>(target.boundary)].layout.y
              : geometry.back().layout.y + geometry.back().layout.height;
      const float y = boundary_y - view.y;
      // Indented to the depth it means. A line spanning the full width
      // wouldn't say whether the node becomes a root or a child.
      const float x =
          static_cast<float>(target.depth) * view_config.indent_width;
      div(ctx, mk(scroll_entity, 0),
          ComponentConfig{}
              .with_debug_name("tree_drop_line")
              .with_size(ComponentSize{
                  pixels(std::max(0.f, view.width - x - 2.f)), pixels(3.f)})
              .with_absolute_position(x, y - 1.5f)
              .with_custom_background(ctx.theme.accent)
              .disable_rounded_corners()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer + 10));
      div(ctx, mk(scroll_entity, 1),
          ComponentConfig{}
              .with_debug_name("tree_drop_knob")
              .with_size(ComponentSize{pixels(9.f), pixels(9.f)})
              .with_absolute_position(std::max(0.f, x - 1.f), y - 4.5f)
              .with_custom_background(ctx.theme.accent)
              .with_pill()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer + 10));
    }

    const int source_at = detail::tree_row_index(rows, state.drag->id);
    if (source_at >= 0) {
      const RectangleType tree_drawn = ui::detail::apply_ancestor_transform(
          entity, entity.get<UIComponent>().rect());
      div(ctx, mk(entity, 0),
          ComponentConfig::inherit_from(config, "tree_drag_ghost")
              .with_size(ComponentSize{
                  pixels(std::clamp(view.width - 24.f, 120.f, 280.f)),
                  pixels(view_config.row_height)})
              .with_absolute_position(ctx.mouse.pos.x - tree_drawn.x + 14.f,
                                      ctx.mouse.pos.y - tree_drawn.y + 12.f)
              .with_label(view_config.get_label(
                  rows[static_cast<size_t>(source_at)].node->data))
              .with_alignment(TextAlignment::Left)
              .with_text_inset(10.f, 0.f)
              .with_custom_background(ctx.theme.primary)
              .with_border(ctx.theme.accent, pixels(1.f))
              .with_opacity(0.92f)
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer + overlay::OVERLAY_BASE));
    }
  }
  state.built_rows = std::move(built_now);

  bool changed = state.changed_since;
  state.changed_since = false;
  return ElementResult{changed, entity};
}

/// One node of a flattened tree, in preorder, collapsed branches included.
/// The caller owns what the tree means (sections, compact directories, sort
/// order); depth alone tells the widget who the ancestors are, which is what
/// lets reveal expand a branch that is not on screen. Ids must be unique and
/// non-empty, and they, not entities or indices, are the focus identity.
struct VirtualTreeRow {
  std::string id;
  std::string label;
  int depth = 0;
  bool expandable = false;
  bool selectable = true;
};

/// Caller-owned tree state, so expansion can be the set an app already
/// persists and selection can follow a document rather than a widget.
struct VirtualTreeState {
  std::set<std::string, std::less<>> collapsed;
  std::string focused_id;
  std::string selected_id;
  std::string pending_reveal_id;
  bool pending_reveal_takes_focus = false;
  std::string type_prefix;
  std::chrono::steady_clock::time_point type_last{};
  std::vector<size_t> visible_scratch;

  [[nodiscard]] bool is_expanded(std::string_view id) const {
    return !collapsed.contains(id);
  }

  void request_reveal(std::string id, bool take_focus = false) {
    pending_reveal_id = std::move(id);
    pending_reveal_takes_focus = take_focus;
  }
};

struct VirtualTreeConfig {
  float indent_width = 20.0f;
  float row_height = 28.0f;
  bool keyboard_enabled = true;
  std::chrono::milliseconds type_timeout{700};
  std::function<void(Entity &row, size_t row_index, const VirtualTreeRow &,
                     const TreeRowInfo &)>
      render_row = nullptr;
};

struct VirtualTreeResult {
  Entity &element;
  bool focus_changed = false;
  bool expansion_changed = false;
  std::string activated_id;
  size_t visible_count = 0;

  operator bool() const {
    return focus_changed || expansion_changed || !activated_id.empty();
  }

  Entity &ent() const { return element; }
};

namespace detail {

inline void virtual_tree_visible(std::span<const VirtualTreeRow> rows,
                                 const std::set<std::string, std::less<>> &collapsed,
                                 std::vector<size_t> &visible) {
  visible.clear();
  int hidden_below = -1;
  for (size_t i = 0; i < rows.size(); i++) {
    const int depth = std::max(0, rows[i].depth);
    if (hidden_below >= 0 && depth > hidden_below)
      continue;
    hidden_below = -1;
    visible.push_back(i);
    if (rows[i].expandable && collapsed.contains(rows[i].id))
      hidden_below = depth;
  }
}

inline std::optional<size_t>
virtual_tree_find(std::span<const VirtualTreeRow> rows, std::string_view id) {
  for (size_t i = 0; i < rows.size(); i++)
    if (rows[i].id == id)
      return i;
  return std::nullopt;
}

inline std::optional<size_t>
virtual_tree_visible_pos(std::span<const VirtualTreeRow> rows,
                         const std::vector<size_t> &visible,
                         std::string_view id) {
  for (size_t i = 0; i < visible.size(); i++)
    if (rows[visible[i]].id == id)
      return i;
  return std::nullopt;
}

inline std::vector<size_t>
virtual_tree_ancestors(std::span<const VirtualTreeRow> rows, size_t index) {
  std::vector<size_t> ancestors;
  int depth = std::max(0, rows[index].depth);
  for (size_t i = index; i > 0 && depth > 0; i--) {
    const int candidate = std::max(0, rows[i - 1].depth);
    if (candidate < depth) {
      ancestors.push_back(i - 1);
      depth = candidate;
    }
  }
  return ancestors;
}

inline std::optional<size_t>
virtual_tree_step(std::span<const VirtualTreeRow> rows,
                  const std::vector<size_t> &visible, size_t from, int dir) {
  for (long i = static_cast<long>(from) + dir;
       i >= 0 && i < static_cast<long>(visible.size()); i += dir)
    if (rows[visible[static_cast<size_t>(i)]].selectable)
      return static_cast<size_t>(i);
  return std::nullopt;
}

inline std::string virtual_tree_fold(std::string_view value) {
  std::string result(value);
  for (auto &c : result)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c + ('a' - 'A'));
  return result;
}

inline std::optional<size_t> virtual_tree_type_select(
    std::span<const VirtualTreeRow> rows, const std::vector<size_t> &visible,
    VirtualTreeState &state, std::string_view input,
    std::chrono::steady_clock::time_point now,
    std::chrono::milliseconds timeout) {
  if (input.empty() || visible.empty())
    return std::nullopt;
  const std::string folded = virtual_tree_fold(input);
  if (now < state.type_last || now - state.type_last >= timeout)
    state.type_prefix.clear();
  // Repeating one letter cycles through its matches; anything else extends
  // the prefix, which is the distinction every file browser makes.
  const bool cycle = state.type_prefix.empty() || state.type_prefix == folded;
  state.type_prefix = cycle ? folded : state.type_prefix + folded;
  state.type_last = now;
  const auto current = virtual_tree_visible_pos(rows, visible, state.focused_id);
  const size_t start =
      current ? (*current + (cycle ? 1 : 0)) % visible.size() : 0;
  for (size_t offset = 0; offset < visible.size(); offset++) {
    const size_t pos = (start + offset) % visible.size();
    const auto &row = rows[visible[pos]];
    if (row.selectable &&
        virtual_tree_fold(row.label).starts_with(state.type_prefix))
      return pos;
  }
  return std::nullopt;
}

} // namespace detail

/// A virtualized tree over `virtual_list`: only the window is built, however
/// large the tree, while arrows, type-to-select and reveal work in terms of
/// row ids. The list is the one tab stop and rows are not, because focus on a
/// recycled row entity would name a position rather than a node.
///
/// Keyboard movement moves selection with focus, and the result says so, so a
/// caller that previews the focused leaf does not have to diff ids each frame.
/// Enter toggles a branch or activates a leaf. Revealing a row expands its
/// ancestors first and scrolls the smallest distance that shows it in full,
/// in the same build; an id that has not loaded yet stays pending.
VirtualTreeResult virtual_tree(HasUIContext auto &ctx, EntityParent ep_pair,
             std::span<const VirtualTreeRow> rows, VirtualTreeState &state,
             const VirtualTreeConfig &tree_config = VirtualTreeConfig{},
             ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  (void)parent;
  VirtualTreeResult result{entity};
  auto &visible = state.visible_scratch;
  const auto recompute = [&] {
    detail::virtual_tree_visible(rows, state.collapsed, visible);
    result.visible_count = visible.size();
  };
  const auto move_to = [&](size_t pos) {
    const std::string &id = rows[visible[pos]].id;
    result.focus_changed = result.focus_changed || state.focused_id != id;
    state.focused_id = state.selected_id = id;
    reveal_virtual_row(entity, pos);
  };
  recompute();

  if (!state.pending_reveal_id.empty()) {
    if (const auto index =
            detail::virtual_tree_find(rows, state.pending_reveal_id)) {
      for (const size_t ancestor : detail::virtual_tree_ancestors(rows, *index))
        if (rows[ancestor].expandable)
          result.expansion_changed =
              state.collapsed.erase(rows[ancestor].id) != 0 ||
              result.expansion_changed;
      if (result.expansion_changed)
        recompute();
      if (const auto pos =
              detail::virtual_tree_visible_pos(rows, visible, rows[*index].id))
        move_to(*pos);
      state.pending_reveal_id.clear();
      if (state.pending_reveal_takes_focus)
        ctx.set_focus(entity.id);
      state.pending_reveal_takes_focus = false;
    }
  }

  bool keyboard = tree_config.keyboard_enabled && !visible.empty() &&
                  ctx.focus_in_subtree(entity.id);
#if !defined(AFTER_HOURS_BACKEND_NONE) && !defined(AFTER_HOURS_BACKEND_PSX)
  if (keyboard &&
      (input::get_current_modifiers() &
       (input::KeyChord::MOD_CTRL | input::KeyChord::MOD_ALT |
        input::KeyChord::MOD_SUPER)))
    keyboard = false;
#endif
  if (keyboard) {
    using Action = typename std::remove_cvref_t<decltype(ctx)>::value_type;
    bool up = false, down = false, left = false, right = false;
    if constexpr (magic_enum::enum_contains<Action>("WidgetUp"))
      up = ctx.pressed_or_repeat(Action::WidgetUp);
    if constexpr (magic_enum::enum_contains<Action>("WidgetDown"))
      down = ctx.pressed_or_repeat(Action::WidgetDown);
    if constexpr (magic_enum::enum_contains<Action>("WidgetLeft"))
      left = ctx.pressed_or_repeat(Action::WidgetLeft);
    if constexpr (magic_enum::enum_contains<Action>("WidgetRight"))
      right = ctx.pressed_or_repeat(Action::WidgetRight);
    const auto current =
        detail::virtual_tree_visible_pos(rows, visible, state.focused_id);
    const auto first_or_last = [&](bool last) -> std::optional<size_t> {
      if (last) {
        for (size_t i = visible.size(); i > 0; i--)
          if (rows[visible[i - 1]].selectable)
            return i - 1;
      } else {
        for (size_t i = 0; i < visible.size(); i++)
          if (rows[visible[i]].selectable)
            return i;
      }
      return std::nullopt;
    };
    const auto focus_tree = [&] { ctx.set_focus(entity.id); };

    if (up || down || left || right) {
      state.type_prefix.clear();
      focus_tree();
      if (!current) {
        if (const auto pos = first_or_last(up))
          move_to(*pos);
      } else if (up || down) {
        if (const auto pos =
                detail::virtual_tree_step(rows, visible, *current, up ? -1 : 1))
          move_to(*pos);
      } else {
        const size_t index = visible[*current];
        const auto &row = rows[index];
        const bool expanded = row.expandable && state.is_expanded(row.id);
        if (left && expanded) {
          state.collapsed.insert(row.id);
          result.expansion_changed = true;
          recompute();
        } else if (right && row.expandable && !expanded) {
          state.collapsed.erase(row.id);
          result.expansion_changed = true;
          recompute();
        } else if (left) {
          for (const size_t ancestor :
               detail::virtual_tree_ancestors(rows, index))
            if (rows[ancestor].selectable) {
              if (const auto pos = detail::virtual_tree_visible_pos(
                      rows, visible, rows[ancestor].id))
                move_to(*pos);
              break;
            }
        } else if (right && expanded) {
          for (size_t pos = *current + 1;
               pos < visible.size() &&
               rows[visible[pos]].depth > row.depth;
               pos++)
            if (rows[visible[pos]].selectable) {
              move_to(pos);
              break;
            }
        }
      }
      if (result.expansion_changed)
        if (const auto pos = detail::virtual_tree_visible_pos(
                rows, visible, state.focused_id))
          reveal_virtual_row(entity, *pos);
    } else {
      std::string typed;
#if !defined(AFTER_HOURS_BACKEND_NONE) && !defined(AFTER_HOURS_BACKEND_PSX)
      for (int cp = input::get_char_pressed(); cp > 0;
           cp = input::get_char_pressed())
        if (cp >= 32 && cp != 127 && !(cp >= 0xd800 && cp <= 0xdfff))
          typed += codepoint_to_utf8(cp);
#endif
      const bool typing =
          !typed.empty() &&
          (typed != " " || !state.type_prefix.empty());
      if (typing) {
        if constexpr (magic_enum::enum_contains<Action>("WidgetPress"))
          (void)ctx.pressed(Action::WidgetPress);
        focus_tree();
        // One codepoint at a time, so a pasted or fast pair of letters
        // cycles and extends exactly as two keypresses would.
        for (size_t at = 0; at < typed.size();) {
          const size_t len = std::max<size_t>(utf8_char_length(typed, at), 1);
          if (const auto pos = detail::virtual_tree_type_select(
                  rows, visible, state,
                  std::string_view(typed).substr(at, len),
                  std::chrono::steady_clock::now(), tree_config.type_timeout))
            move_to(*pos);
          at += len;
        }
      } else {
        bool press = false;
        if constexpr (magic_enum::enum_contains<Action>("WidgetPress"))
          press = ctx.pressed(Action::WidgetPress);
        if (press) {
          state.type_prefix.clear();
          focus_tree();
          if (!current) {
            if (const auto pos = first_or_last(false))
              move_to(*pos);
          } else {
            const auto &row = rows[visible[*current]];
            if (row.expandable) {
              if (state.is_expanded(row.id))
                state.collapsed.insert(row.id);
              else
                state.collapsed.erase(row.id);
              result.expansion_changed = true;
              recompute();
            } else if (row.selectable) {
              result.activated_id = row.id;
            }
          }
        }
      }
    }
  }

  entity.template addComponentIfMissing<HasClickListener>([](Entity &) {});
  config.with_consumes_directional_input(true);
  if (config.debug_name.empty())
    config.with_debug_name("virtual_tree");
  virtual_list(
      ctx, ep_pair, visible.size(), tree_config.row_height,
      [&](size_t pos, Entity &row_entity) {
        const size_t index = visible[pos];
        const auto &row = rows[index];
        row_entity.template get<UIComponent>().skip_when_tabbing = true;
        row_entity.template addComponentIfMissing<SkipWhenTabbing>();
        row_entity.template addComponentIfMissing<DoesNotTakeFocus>();
        bool clicked = false;
        if (row.selectable) {
          auto &listener =
              row_entity.template addComponentIfMissing<HasClickListener>(
                  [](Entity &) {});
          clicked = listener.down;
        } else {
          row_entity.template removeComponentIfExists<HasClickListener>();
        }
        if (clicked) {
          result.focus_changed =
              result.focus_changed || state.focused_id != row.id;
          state.focused_id = state.selected_id = row.id;
          state.type_prefix.clear();
          ctx.set_focus(entity.id, FocusSource::Pointer);
          if (row.expandable) {
            if (state.is_expanded(row.id))
              state.collapsed.insert(row.id);
            else
              state.collapsed.erase(row.id);
            result.expansion_changed = true;
          } else {
            result.activated_id = row.id;
          }
        }
        // Same row story as tree_view: the list holds real focus, so the
        // row the arrows are on is its cursor, not a focused entity.
        const TreeRowInfo info{.depth = row.depth,
                               .expandable = row.expandable,
                               .expanded = row.expandable &&
                                           state.is_expanded(row.id),
                               .selected = state.selected_id == row.id,
                               .cursor = state.focused_id == row.id,
                               .visible_index = static_cast<int>(pos),
                               .chevron_degrees =
                                   row.expandable && state.is_expanded(row.id)
                                       ? 90.f
                                       : 0.f};
        if (tree_config.render_row) {
          tree_config.render_row(row_entity, index, row, info);
          return;
        }
        auto row_config =
            ComponentConfig::inherit_from(config, "virtual_tree_row")
                .with_size(ComponentSize{percent(1.0f), percent(1.0f)})
                .with_label(fmt::format(
                    "{} {}", row.expandable ? (info.expanded ? "v" : ">") : " ",
                    row.label))
                .with_alignment(TextAlignment::Left)
                .with_text_inset(static_cast<float>(std::max(0, row.depth)) *
                                     tree_config.indent_width,
                                 0.f)
                .with_skip_tabbing(true)
                .with_ignore_pointer_events(true);
        if (info.selected)
          row_config.with_color_usage(Theme::Usage::Primary);
        else
          row_config.with_custom_background(colors::transparent());
        div(ctx, mk(row_entity, 0), row_config);
      },
      config);
  return result;
}

} // namespace imm

} // namespace ui

} // namespace afterhours
