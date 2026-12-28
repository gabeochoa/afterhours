#pragma once

#include <atomic>
#include <cmath>
#include <numbers>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../../logging.h"
#include "../polyline.h"
#include "component_init.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"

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
};

struct TreeRowInfo {
  int depth = 0;
  bool expandable = false;
  bool expanded = false;
  bool selected = false;
  float chevron_degrees = 0.f; // 0 right, 90 down; in between while turning
};

struct HasTreeChevronState : BaseComponent {
  motion::AnimatedValue<float> angle;
  bool primed = false;
};

template <typename T> struct TreeViewConfig {
  float indent_width = 20.0f;
  float row_height = 28.0f;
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

namespace detail {

template <typename T>
void render_tree_node(HasUIContext auto &ctx, Entity &scroll_entity,
                      const TreeNode<T> &node, HasTreeViewState &state,
                      const TreeViewConfig<T> &view_config,
                      const ComponentConfig &base_config, int depth) {
  std::string node_id = view_config.get_id(node.data);
  std::string label = view_config.get_label(node.data);
  bool expandable = view_config.is_expandable
                        ? view_config.is_expandable(node.data)
                        : !node.children.empty();
  bool expanded = state.is_expanded(node_id);
  bool is_selected = (state.selected_node_id == node_id);

  float indent_px = static_cast<float>(depth) * view_config.indent_width;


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

  auto [slot_it, inserted] =
      state.row_slots.try_emplace(node_id, state.next_row_slot);
  if (inserted)
    state.next_row_slot++;
  auto row = button(
      ctx,
      mk_keyed(scroll_entity, slot_it->second,
               std::hash<std::string>{}(node_id) + 1),
      row_config);
  if (row) {
    if (expandable) {
      state.toggle_expanded(node_id);
    }
    state.selected_node_id = node_id;
    state.changed_since = true;
  }
  // Everything below reads the tree as it is now, not as it was before the
  // click this build just delivered.
  expanded = state.is_expanded(node_id);
  float chevron = expanded ? 90.f : 0.f;
  if (view_config.animate_chevron && expandable) {
    auto &cs = row.ent().template addComponentIfMissing<HasTreeChevronState>();
    if (!cs.primed) {
      cs.primed = true;
      cs.angle.snap(chevron);
    }
    cs.angle.set(chevron,
                 motion::ease(std::max(view_config.chevron_seconds, 0.f),
                              motion::ease_out_strong()));
    cs.angle.advance(std::isfinite(ctx.dt)
                         ? motion::scaled_dt(std::max(ctx.dt, 0.f))
                         : 0.f);
    chevron = cs.angle.value();
  }

  if (view_config.render_row) {
    view_config.render_row(
        row.ent(), node.data,
        TreeRowInfo{depth, expandable, expanded, is_selected, chevron});
  } else if (view_config.animate_chevron) {
    const Color ink = base_config.custom_text_color.value_or(ctx.theme.font);
    ComponentConfig chevron_cfg{};
    chevron_cfg.with_debug_name("tree_chevron")
        .with_size(ComponentSize{pixels(18.f), pixels(18.f)})
        .with_transparent_bg()
        .with_ignore_pointer_events(true)
        .with_skip_tabbing(true);
    if (expandable)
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
        polyline::draw_chevron({turn(pts.first), turn(pts.tip), turn(pts.second)},
                               2.f, ink);
      });
    div(ctx, mk(row.ent(), 0), chevron_cfg);
    div(ctx, mk(row.ent(), 1),
        ComponentConfig::inherit_from(base_config, "tree_row_label")
            .with_size(ComponentSize{expand(), percent(1.0f)})
            .with_label(label)
            .with_alignment(TextAlignment::Left)
            .with_align_items(AlignItems::Center)
            .with_color_usage(Theme::Usage::None)
            .with_skip_tabbing(true));
  } else {
    const std::string row_label =
        (expandable ? (expanded ? "v " : "> ") : "  ") + label;
    div(ctx, mk(row.ent(), 0),
        ComponentConfig::inherit_from(base_config, "tree_row_label")
            .with_size(ComponentSize{expand(), percent(1.0f)})
            .with_label(row_label)
            .with_alignment(TextAlignment::Left)
            .with_color_usage(Theme::Usage::None)
            .with_skip_tabbing(true));
  }

  // Render children if expanded
  if (expanded && expandable) {
    for (const auto &child : node.children) {
      render_tree_node(ctx, scroll_entity, child, state, view_config,
                       base_config, depth + 1);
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
  for (const auto &root : roots) {
    detail::render_tree_node(ctx, scroll_entity, root, state, view_config,
                             config, 0);
  }

  bool changed = state.changed_since;
  state.changed_since = false;
  return ElementResult{changed, entity};
}

} // namespace imm

} // namespace ui

} // namespace afterhours
