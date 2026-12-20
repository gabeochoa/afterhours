#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../config.h"

// Re-export layout types and core components for backwards compatibility
#include "ui/components.h"
#include "ui/layout_types.h"
#include "ui/text_selection.h"
#include "ui/ui_collection.h"
#include "ui/ui_core_components.h"

#include "../bitwise.h"
#include "../developer.h"
#include "window_manager.h"

// The solver is declared here and defined in autolayout_impl.h: inline in
// header-only mode, once in the static library in compiled mode (see
// docs/compiled_mode.md). What stays in this header is what a layout or
// render loop calls per widget and would otherwise trade an inlined load
// for a call without LTO -- cmp() and has_cmp(), the pixel, axis, stretch,
// gap, baseline and inset predicates, the screen and grid accessors, the
// three setters, and the static entity lookups validation walks trees
// with -- plus SmallVector and the two spacing templates, which have to
// stay. Everything that measures, solves or places is out of line, and
// fmt goes with it: the five fmt::format calls in this subsystem are all
// debug names inside those bodies. to_cmp() moves despite being short,
// because a virtual call was never inlined through the vtable and it
// gives AutoLayout a key function, so the vtable is emitted once.

namespace afterhours {

namespace ui {

template <typename T, size_t N>
struct SmallVector {
  std::array<T, N> stack_buf;
  size_t len = 0;
  std::vector<T> heap_buf;

  void push_back(T val) {
    if (len < N) {
      stack_buf[len++] = val;
    } else {
      if (heap_buf.empty())
        heap_buf.assign(stack_buf.begin(), stack_buf.begin() + len);
      heap_buf.push_back(val);
      len++;
    }
  }
  T *data() { return len <= N ? stack_buf.data() : heap_buf.data(); }
  const T *data() const { return len <= N ? stack_buf.data() : heap_buf.data(); }
  size_t size() const { return len; }
  bool empty() const { return len == 0; }
  T &operator[](size_t i) { return data()[i]; }
  const T &operator[](size_t i) const { return data()[i]; }
  T *begin() { return data(); }
  T *end() { return data() + len; }
  const T *begin() const { return data(); }
  const T *end() const { return data() + len; }
};

struct AutoLayout {
  window_manager::Resolution resolution;
  std::vector<Entity *> mapping;
  std::vector<UIComponent *> cmp_cache_;
  bool enable_grid_snapping = false;
  float ui_scale = 1.0f;
  float text_scale = 1.0f;
  // Theme::text_inset.x, already scaled. Sizing a box to its own text has to
  // charge the same inset the renderer will reserve inside it, or a Dim::Text
  // box comes out narrower than the text it is about to be handed.
  float text_inset_x = 0.f;

  AutoLayout(window_manager::Resolution rez = {},
             const std::vector<Entity *> &mapping_ = {});

  void build_cmp_cache();

  UIComponent &cmp(EntityID id) const {
    return *cmp_cache_[static_cast<size_t>(id)];
  }

  // Whether `id` resolves to a live component this pass. cmp() is an unchecked
  // deref on the hot path, so anything walking ids has to ask first.
  [[nodiscard]] bool has_cmp(EntityID id) const {
    return id >= 0 && static_cast<size_t>(id) < cmp_cache_.size() &&
           cmp_cache_[static_cast<size_t>(id)] != nullptr;
  }

  // A parent can outlive its children. The mapping is rebuilt every frame from
  // the live UI entities (see UIEntityMappingCache), so a child cleaned up
  // while its parent still lists it leaves a null hole that cmp() would
  // happily dereference. Drop those ids once, here, instead of guarding the
  // ten-odd `for (EntityID child : widget.children)` loops below -- every one
  // of them assumes children resolve, and the next one written would too.
  //
  // Dropping is the right answer rather than merely skipping: the id names an
  // entity that no longer exists, and in immediate mode the child list is
  // rebuilt from scratch next frame anyway.
  void prune_stale_children(UIComponent &widget);

  float resolve_pixels(float value, const UIComponent &widget) const {
    if (widget.resolved_scaling_mode == ScalingMode::Adaptive) {
      return value * ui_scale;
    }
    return value;
  }

  // The axis a gap runs along.
  static Axis main_axis(const UIComponent &widget) {
    return static_cast<bool>(widget.flex_direction & FlexDirection::Column)
               ? Axis::Y
               : Axis::X;
  }

  bool is_stretch_child(const UIComponent &widget,
                        const UIComponent &child, Axis axis) const {
    const bool is_cross =
        (widget.flex_direction == FlexDirection::Row && axis == Axis::Y) ||
        (widget.flex_direction == FlexDirection::Column && axis == Axis::X);
    return is_cross && widget.align_items == AlignItems::Stretch &&
           child.self_align == SelfAlign::Auto &&
           child.desired[axis].dim == Dim::None;
  }

  // Takes the Size, not its .value: for h720(20) that is the 20/720 fraction,
  // so the float overload above resolves the gap to 0.028px.
  float resolve_gap(const Size &gap, const UIComponent &widget, Axis axis) {
    return resolve_to_pixels(gap, fetch_screen_value_(axis),
                             widget.resolved_scaling_mode, ui_scale,
                             fetch_screen_value_(Axis::Y));
  }

  void resolve_absolute_rel(UIComponent &child, float container_w,
                            float container_h);

  auto &set_grid_snapping(bool enabled) {
    enable_grid_snapping = enabled;
    return *this;
  }

  Entity &to_ent(EntityID id);

  virtual UIComponent &to_cmp(EntityID id);

  template <typename Fn>
  std::array<float, 4> for_each_spacing(UIComponent &widget, Fn &&cb) {
    std::array<float, 4> data;
    data[0] = cb(widget, Axis::top);
    data[1] = cb(widget, Axis::left);
    data[2] = cb(widget, Axis::right);
    data[3] = cb(widget, Axis::bottom);
    return data;
  }

  template <typename Fn>
  void write_each_spacing(UIComponent &widget,
                          UIComponent::AxisArray<float, 6> &computed,
                          Fn &&cb) {
    auto [_top, _left, _right, _bottom] = for_each_spacing(widget, cb);
    computed[Axis::top] = _top;
    computed[Axis::left] = _left;
    computed[Axis::bottom] = _bottom;
    computed[Axis::right] = _right;

    computed[Axis::X] = _left + _right;
    computed[Axis::Y] = _top + _bottom;
  }

  using MeasureTextFn = std::function<Vector2Type(
      const std::string &, const std::string &, float, float)>;

  MeasureTextFn external_measure_text = nullptr;
  auto &set_measure_text_fn(const MeasureTextFn &fn) {
    external_measure_text = fn;
    return *this;
  }

  using BaselineFn = std::function<float(const std::string &, float)>;
  BaselineFn external_baseline = nullptr;
  auto &set_baseline_fn(const BaselineFn &fn) {
    external_baseline = fn;
    return *this;
  }

  static bool wants_baseline(const UIComponent &parent,
                             const UIComponent &child) {
    return child.self_align == SelfAlign::Baseline ||
           (child.self_align == SelfAlign::Auto &&
            parent.align_items == AlignItems::Baseline);
  }

  std::optional<float> baseline_offset(UIComponent &child);

  std::optional<float> row_baseline_target(UIComponent &widget);

  // Per-side inset for this entity: its own override if it set one, else the
  // theme's. The override is stored unscaled, so it scales here the way
  // text_inset_x already was.
  float inset_for(const Entity &ent) const {
    if (ent.has<HasLabel>()) {
      const auto &over = ent.get<HasLabel>().text_inset;
      if (over.has_value())
        return over->x * ui_scale;
    }
    return text_inset_x;
  }

  float get_text_size_for_axis(UIComponent &widget, Axis axis);

  float compute_size_for_standalone_expectation(UIComponent &widget,
                                                Axis axis);

  float scrollbar_gutter_px(UIComponent &widget, Axis axis);

  float compute_padding_for_standalone_expectation(UIComponent &widget,
                                                   Axis axis);

  float compute_margin_for_standalone_expectation(UIComponent &widget,
                                                  Axis axis);

  // Percent sizes use the parent's content area, computed minus padding.
  float compute_size_for_parent_expectation(UIComponent &widget, Axis axis);

  float compute_padding_for_parent_expectation(UIComponent &widget, Axis axis);

  float compute_margin_for_parent_expectation(UIComponent &widget, Axis axis);

  float fetch_screen_value_(Axis axis) {
    float screenValue = 0;
    switch (axis) {
    case Axis::X:
    case Axis::left:
    case Axis::right:
      screenValue = resolution.width;
      break;
    case Axis::Y:
    case Axis::top:
    case Axis::bottom:
      screenValue = resolution.height;
      break;
    }
    return screenValue;
  }

  // Which way a snap is allowed to move a value. Snapping is cosmetic
  // alignment, so it must never break a containment invariant: an expander
  // rounded up overflows the space it was measured into, and a children() box
  // rounded down ends up shorter than the child it exists to hold. Both were
  // filed as separate layout bugs before they turned out to be this.
  enum struct SnapDir { Nearest, Down, Up };

  // Expand fills what is left so it may only round down; Children and Text
  // hold their content so they may only round up. Text is a content size like
  // Children: nearest can land below it.
  static SnapDir snap_dir_for(Dim d) {
    return d == Dim::Expand                              ? SnapDir::Down
           : (d == Dim::Children || d == Dim::Text) ? SnapDir::Up
                                                    : SnapDir::Nearest;
  }

  // A child snaps its own size later in the pass, so a parent measuring or
  // placing one has to ask for the size it will end up with. Reading
  // computed directly is how a row came out 60 wide around content that
  // drew 74.
  float snapped_extent(const UIComponent &child, Axis axis) {
    if (!enable_grid_snapping || child.skip_grid_snap ||
        child.desired[axis].dim == Dim::Pixels)
      return child.computed[axis];
    return snap_to_8pt_grid(child.computed[axis], axis,
                            snap_dir_for(child.desired[axis].dim));
  }

  // Always derive the grid unit from screen HEIGHT (the 720p reference axis).
  // Using the per-axis screen dimension caused a grid_unit of 7 for the X axis
  // at 1280x720 (4.0 * 1280/720 = 7.111, rounded to 7). Since 1280 is not
  // divisible by 7, screen_pct(1.0) snapped to 1281 and similar errors
  // affected every screen_pct width. Height gives 4 for both axes at 720p, and
  // 1280 IS divisible by 4.
  float grid_unit() {
    constexpr float GRID_UNIT_720P = 4.0f;
    float screen_height = fetch_screen_value_(Axis::Y);
    return fmaxf(1.f, std::round(GRID_UNIT_720P * (screen_height / 720.0f)));
  }

  float snap_to_8pt_grid(float value, Axis axis,
                         SnapDir dir = SnapDir::Nearest);

  void calculate_standalone_values(UIComponent &widget);

  void calculate_standalone(UIComponent &widget);

  void calculate_those_with_parents(UIComponent &widget);

  float _sum_children_axis_for_child_exp(UIComponent &widget, Axis axis);

  float _max_child_size(UIComponent &widget, Axis axis);

  float compute_size_for_child_expectation(UIComponent &widget, Axis axis);

  void calculate_those_with_children(UIComponent &widget);

  /// Resolve a constraint Size to pixels for min/max application.
  /// Returns -1 if the constraint is not applicable (Dim::None).
  float resolve_constraint(UIComponent &widget, Size constraint, Axis axis);

  // A content floor (min_width(text())) on a label that ellipsizes is a
  // preference, not a guarantee: the text itself declared it can truncate,
  // so under pressure the box may go below the floor. Pixel floors are hard.
  bool soft_text_floor(UIComponent &child, Axis axis);

  // Split `available` among Expand children honouring their min-size
  // floors. Hard floors are paid first and always in full, even past the
  // edge of the container (min beats expand). Soft floors freeze while
  // they fit; when they cannot all fit they share what is left in
  // proportion to the floors they wanted, landing below them -- that is
  // where an ellipsizing label truncates instead of the row overflowing.
  // Whatever is not frozen splits the remainder by expand weight.
  void expand_targets_with_floors(
      const SmallVector<UIComponent *, 16> &expanders,
      const SmallVector<float, 16> &floors,
      const SmallVector<char, 16> &soft_floor, Axis axis, float available,
      SmallVector<float, 16> &targets);

  /// Apply min/max constraints to a widget's computed size.
  void apply_size_constraints(UIComponent &widget);

  // `layout_children` is the caller's already-filtered child list, reused here
  // so we don't re-walk and re-filter widget.children on each axis.
  void tax_refund(UIComponent &widget, Axis axis, float error,
                  const SmallVector<UIComponent *, 16> &layout_children);

  void tax_refund(UIComponent &widget, Axis axis, float error);

  void solve_violations(UIComponent &widget);

  // An absolutely-positioned element is skipped everywhere its size would feed
  // into its parent's, which used to mean its whole subtree was skipped by
  // solve_violations too. Expand is only ever resolved in there, so every
  // expand() under an absolutely-positioned element collapsed to 0.
  void solve_absolute_children(
      const SmallVector<UIComponent *, 16> &absolute_children);

  void compute_relative_positions(UIComponent &widget);

  void compute_rect_bounds(UIComponent &widget);

  void reset_computed_values(UIComponent &widget);

  void reset_and_calculate_standalone(UIComponent &widget);

  static void autolayout(UIComponent &widget,
                         const window_manager::Resolution resolution,
                         const std::vector<Entity *> &map,
                         bool enable_grid_snapping = false,
                         float ui_scale = 1.0f, float text_inset_x = 0.f,
                         float text_scale = 1.0f);

  // Re-lay out one widget and its descendants against the parent's current
  // computed size. Only valid for absolute-position widgets: their size
  // cannot change ancestors or siblings, so the rest of the tree keeps its
  // computed values.
  static void autolayout_subtree(UIComponent &widget,
                                 const window_manager::Resolution resolution,
                                 const std::vector<Entity *> &map,
                                 bool enable_grid_snapping = false,
                                 float ui_scale = 1.0f, float text_inset_x = 0.f,
                                 float text_scale = 1.0f);

  static Entity &to_ent_static(EntityID id) {
    return ui::UICollectionHolder::getEntityForIDEnforce(id);
  }

  static UIComponent &to_cmp_static(EntityID id) {
    return to_ent_static(id).get<UIComponent>();
  }
};

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "autolayout_impl.h"
#endif
