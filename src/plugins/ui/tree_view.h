#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#include "../../logging.h"
#include "component_init.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"
#include "text_selection.h"

namespace afterhours {

namespace ui {

namespace imm {

template <typename T> struct TreeNode {
  T data;
  std::vector<TreeNode<T>> children;
  bool is_leaf = false;
};

struct HasTreeViewState : BaseComponent {
  std::unordered_set<std::string> expanded_nodes;
  std::string selected_node_id;
  bool changed_since = false;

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
};

struct TreeRowInfo {
  int depth = 0;
  bool expandable = false;
  bool expanded = false;
  bool selected = false;
  bool focused = false;
};

template <typename T> struct TreeViewConfig {
  float indent_width = 20.0f;
  float row_height = 28.0f;
  std::function<std::string(const T &)> get_label = nullptr;
  std::function<std::string(const T &)> get_id = nullptr;
  std::function<bool(const T &)> is_expandable = nullptr;
  std::function<void(Entity &row, const T &, const TreeRowInfo &)> render_row =
      nullptr;
};

namespace detail {

template <typename T>
void render_tree_node(HasUIContext auto &ctx, Entity &scroll_entity,
                      const TreeNode<T> &node, HasTreeViewState &state,
                      const TreeViewConfig<T> &view_config,
                      const ComponentConfig &base_config, int depth,
                      int &child_index) {
  std::string node_id = view_config.get_id(node.data);
  std::string label = view_config.get_label(node.data);
  bool expandable = view_config.is_expandable
                        ? view_config.is_expandable(node.data)
                        : !node.children.empty();
  bool expanded = state.is_expanded(node_id);
  bool is_selected = (state.selected_node_id == node_id);

  float indent_px = static_cast<float>(depth) * view_config.indent_width;

  // Row button for this node
  std::string arrow = expandable ? (expanded ? "v " : "> ") : "  ";
  std::string row_label = arrow + label;

  auto row_config = ComponentConfig::inherit_from(base_config, "tree_row")
                        .with_size(ComponentSize{
                            percent(1.0f), pixels(view_config.row_height)})
                        .with_flex_direction(FlexDirection::Row)
                        .with_align_items(AlignItems::Center)
                        .with_no_wrap()
                        .with_padding(Padding::Left(pixels(indent_px)));

  if (is_selected) {
    row_config.with_color_usage(Theme::Usage::Primary);
  } else {
    row_config.with_custom_background(colors::transparent());
  }

  auto row = button(ctx, mk(scroll_entity, child_index), row_config);
  if (row) {
    if (expandable) {
      state.toggle_expanded(node_id);
    }
    state.selected_node_id = node_id;
    state.changed_since = true;
  }

  if (view_config.render_row) {
    view_config.render_row(
        row.ent(), node.data,
        TreeRowInfo{depth, expandable, expanded, is_selected});
  } else {
    div(ctx, mk(row.ent(), 0),
        ComponentConfig::inherit_from(base_config, "tree_row_label")
            .with_size(ComponentSize{expand(), percent(1.0f)})
            .with_label(row_label)
            .with_alignment(TextAlignment::Left)
            .with_color_usage(Theme::Usage::None)
            .with_skip_tabbing(true));
  }
  child_index++;

  // Render children if expanded
  if (expanded && expandable) {
    for (const auto &child : node.children) {
      render_tree_node(ctx, scroll_entity, child, state, view_config,
                       base_config, depth + 1, child_index);
    }
  }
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

  // Render all root nodes
  int child_index = 0;
  for (const auto &root : roots) {
    detail::render_tree_node(ctx, scroll_entity, root, state, view_config,
                             config, 0, child_index);
  }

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
        const TreeRowInfo info{row.depth, row.expandable,
                               row.expandable && state.is_expanded(row.id),
                               state.selected_id == row.id,
                               state.focused_id == row.id};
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
