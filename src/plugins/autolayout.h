#pragma once

#include <algorithm>

// Re-export layout types and core components for backwards compatibility
#include "ui/components.h"
#include "ui/layout_types.h"
#include "ui/text_selection.h"
#include "ui/ui_collection.h"
#include "ui/ui_core_components.h"

#include "../bitwise.h"
#include "ui/text_cache.h"
#include "../developer.h"
#include "../warn_once.h"
#include "fmt/format.h"
#include "window_manager.h"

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
             const std::vector<Entity *> &mapping_ = {})
      : resolution(rez), mapping(mapping_) {}

  void build_cmp_cache() {
    cmp_cache_.resize(mapping.size(), nullptr);
    for (size_t i = 0; i < mapping.size(); ++i) {
      if (mapping[i] && mapping[i]->has<UIComponent>()) {
        cmp_cache_[i] = &mapping[i]->get<UIComponent>();
      }
    }
  }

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
  void prune_stale_children(UIComponent &widget) {
    std::erase_if(widget.children,
                  [this](EntityID id) { return !has_cmp(id); });
    sort_children_by_order(widget);
    for (EntityID child : widget.children) {
      prune_stale_children(cmp(child));
    }
  }

  // ComponentConfig::with_order(), applied to the child list itself rather
  // than taught to every consumer. Layout is only the first reader: paint,
  // hit resolution, tab order, the inspector and the semantics tree all walk
  // children, and a layout-only sort would leave a button clickable where it
  // used to be and tabbed to in source order. Stable, so ties and the
  // all-default case keep build order exactly, and skipped entirely when the
  // list is already in order -- which is nearly every container, every frame.
  void sort_children_by_order(UIComponent &widget) {
    const auto order_of = [this](EntityID id) { return cmp(id).order; };
    if (std::is_sorted(widget.children.begin(), widget.children.end(),
                       [&](EntityID a, EntityID b) {
                         return order_of(a) < order_of(b);
                       }))
      return;
    std::stable_sort(widget.children.begin(), widget.children.end(),
                     [&](EntityID a, EntityID b) {
                       return order_of(a) < order_of(b);
                     });
  }

  float resolve_pixels(float value, const UIComponent &widget) const {
    if (widget.resolved_scaling_mode == ScalingMode::Adaptive) {
      return value * ui_scale;
    }
    return value;
  }

  // Every size this pass resolves goes through here, so design units get
  // both screen axes and the component's own scaling mode wherever they
  // turn up -- box, padding, margin, gap, constraint, font. A second copy
  // of that arithmetic is what makes snapping, hit testing and on_draw
  // disagree later.
  float resolve_size(const Size &size, Axis axis,
                     const UIComponent &widget) {
    return resolve_to_pixels(size, fetch_screen_value_(axis),
                             widget.resolved_scaling_mode, ui_scale,
                             fetch_screen_value_(Axis::Y),
                             fetch_screen_value_(Axis::X));
  }

  float resolve_font(const Size &size, const UIComponent &widget) {
    return resolve_font_size(size, fetch_screen_value_(Axis::Y),
                             widget.resolved_scaling_mode, ui_scale,
                             text_scale, fetch_screen_value_(Axis::Y),
                             fetch_screen_value_(Axis::X));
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
    return resolve_size(gap, axis, widget);
  }

  void resolve_absolute_rel(UIComponent &child, float container_w,
                            float container_h) {
    const auto offset = [&](Axis axis, float container) {
      if (!child.absolute_offset_is_size)
        return axis == Axis::X ? child.absolute_pos_x : child.absolute_pos_y;
      const Size &exp = axis == Axis::X ? child.absolute_offset_x
                                        : child.absolute_offset_y;
      return exp.dim == Dim::Percent
                 ? exp.value * container
                 : resolve_size(exp, axis, child);
    };
    const float ox = offset(Axis::X, container_w);
    const float oy = offset(Axis::Y, container_h);
    // One decomposition for all nine anchors, so a corner, an edge and the
    // center can't drift into three different ideas of what an offset means.
    enum struct Place { Start, Center, End };
    Place place_x = Place::Start;
    Place place_y = Place::Start;
    switch (child.absolute_anchor) {
    case AbsoluteAnchor::LeadingTop:
      break;
    case AbsoluteAnchor::TrailingTop:
      place_x = Place::End;
      break;
    case AbsoluteAnchor::LeadingBottom:
      place_y = Place::End;
      break;
    case AbsoluteAnchor::TrailingBottom:
      place_x = place_y = Place::End;
      break;
    case AbsoluteAnchor::CenterTop:
      place_x = Place::Center;
      break;
    case AbsoluteAnchor::LeadingCenter:
      place_y = Place::Center;
      break;
    case AbsoluteAnchor::Center:
      place_x = place_y = Place::Center;
      break;
    case AbsoluteAnchor::TrailingCenter:
      place_x = Place::End;
      place_y = Place::Center;
      break;
    case AbsoluteAnchor::CenterBottom:
      place_x = Place::Center;
      place_y = Place::End;
      break;
    }
    const auto place = [](float container, float off, float extent,
                          Place where) {
      switch (where) {
      case Place::Start:
        return off;
      case Place::Center:
        return (container - extent) * 0.5f + off;
      case Place::End:
        return container - off - extent;
      }
      return off;
    };
    const float extent_x = snapped_extent(child, Axis::X);
    child.computed_rel[Axis::X] = place(container_w, ox, extent_x, place_x);
    child.computed_rel[Axis::Y] =
        place(container_h, oy, snapped_extent(child, Axis::Y), place_y);
    // RTL mirroring follows the corners, which is where the rule already
    // lived: a leading anchor moves to the other side because the start side
    // is the right, while a trailing one keeps counting back from the far
    // edge and doesn't move. The center is the same place in either
    // direction, offset included, so it's exempt rather than mirrored into a
    // shift the other way.
    if (child.rtl_mirrored && place_x == Place::Start)
      child.computed_rel[Axis::X] =
          container_w - child.computed_rel[Axis::X] - extent_x;
  }

  auto &set_grid_snapping(bool enabled) {
    enable_grid_snapping = enabled;
    return *this;
  }

  Entity &to_ent(EntityID id) {
    if (id < 0 || static_cast<size_t>(id) >= mapping.size() ||
        mapping[id] == nullptr) {
      log_error("during autolayout, we looked for an entity with id {} but it "
                "wasnt in the mapping provided",
                id);
    }
    return *mapping[id];
  }

  virtual UIComponent &to_cmp(EntityID id) {
    if (!cmp_cache_.empty())
      return cmp(id);
    return to_ent(id).get<UIComponent>();
  }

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

  std::optional<float> baseline_offset(UIComponent &child) {
    if (child.id < 0 || static_cast<size_t>(child.id) >= mapping.size() ||
        !mapping[static_cast<size_t>(child.id)])
      return std::nullopt;
    const Entity &ent = *mapping[static_cast<size_t>(child.id)];
    if (ent.is_missing<HasLabel>() || ent.get<HasLabel>().label.empty())
      return std::nullopt;
    const HasLabel &label = ent.get<HasLabel>();
    std::string font_name = child.font_name;
    if (font_name != UIComponent::UNSET_FONT)
      if (auto *fm = EntityHelper::get_singleton_cmp<FontManager>())
        font_name = fm->resolve_weighted(font_name, child.font_weight);
    const float font_size = resolve_font(child.font_size, child);
    if (font_size <= 0.f)
      return std::nullopt;
    const float spacing =
        label.advance.spacing(font_size, label.letter_spacing);
    const std::string first_line =
        label.label.substr(0, label.label.find('\n'));
    Vector2Type measured;
    if (external_measure_text)
      measured = external_measure_text(font_name, first_line, font_size, spacing);
    else if (auto *tc = EntityHelper::get_singleton_cmp<ui::TextMeasureCache>())
      measured = tc->measure(first_line, font_name, font_size, spacing);
    else if (auto *fm2 = EntityHelper::get_singleton_cmp<FontManager>())
      measured = measure_text(fm2->get_font(font_name), first_line.c_str(),
                              font_size, spacing);
    else
      measured = Vector2Type{0.f, font_size};
    float ascent = 0.8f * font_size;
    if (external_baseline)
      ascent = external_baseline(font_name, font_size);
    else if (auto *fm3 = EntityHelper::get_singleton_cmp<FontManager>())
      ascent = text_ascent(fm3->get_font(font_name), font_size);
    float line_box = child.computed[Axis::Y];
    if (label.line_height.has_value()) {
      const float lh = resolve_font(*label.line_height, child);
      if (lh > 0.f)
        line_box = lh;
    } else if (label.label.find('\n') != std::string::npos) {
      line_box = measured.y;
    }
    const float inset = inset_for(ent);
    return inset + fmaxf(0.f, (line_box - 2.f * inset - measured.y) * 0.5f) +
           ascent + label.text_y_offset;
  }

  std::optional<float> row_baseline_target(UIComponent &widget) {
    float target = 0.f;
    bool any = false;
    for (EntityID child_id : widget.children) {
      UIComponent &child = cmp(child_id);
      if (child.absolute || child.should_hide || !wants_baseline(widget, child))
        continue;
      any = true;
      target = fmaxf(target, child.computed_margin[Axis::top] +
                                 baseline_offset(child).value_or(0.f));
    }
    return any ? std::optional<float>(target) : std::nullopt;
  }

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

  float get_text_size_for_axis(UIComponent &widget, Axis axis) {
    std::string font_name = widget.font_name;
    if (font_name != UIComponent::UNSET_FONT)
      if (auto *fm = EntityHelper::get_singleton_cmp<FontManager>())
        font_name = fm->resolve_weighted(font_name, widget.font_weight);

    const Entity &ent = to_ent(widget.id);

    if (ent.is_missing<HasLabel>()) {
      log_warn("Trying to size a component by Text but component doesnt have "
               "any text attached (add HasLabel)");
      return 0;
    }
    const HasLabel &label = ent.get<HasLabel>();
    const std::string &content = label.label;
    float font_size = resolve_font(widget.font_size, widget);
    const auto measure_at = [&](const std::string &s,
                                float size) -> Vector2Type {
      // Tracking follows the size being measured: a script's ems are its
      // own, while a pixel amount stays pixels.
      const float at_spacing = label.advance.spacing(size, label.letter_spacing);
      const auto face = [&](const std::string &one) -> Vector2Type {
        if (external_measure_text)
          return external_measure_text(font_name, one, size, at_spacing);
        if (auto *text_cache =
                EntityHelper::get_singleton_cmp<ui::TextMeasureCache>())
          return text_cache->measure(one, font_name, size, at_spacing);
        auto font_manager = EntityHelper::get_singleton_cmp<FontManager>();
        auto font = font_manager->get_font(font_name);
        return measure_text(font, one.c_str(), size, at_spacing);
      };
      Vector2Type measured = ui::detail::measure_with_tabular(
          s, label.advance.tabular_numbers, face);
      // The squeeze is measurement, applied here so wrapping, the box and
      // every constraint built on them see the same advance the renderer
      // draws. The cache underneath stays unsqueezed and shared.
      measured.x *= label.text_effects.scale_x();
      return measured;
    };
    const auto measure_one = [&](const std::string &s) {
      return measure_at(s, font_size);
    };

    // A multi-line label is not the size of its joined string: it is as wide
    // as its widest line and as tall as all of them. Wrapping is only measured
    // when the renderer would also wrap -- it needs a pinned font size and a
    // width to wrap against -- so the two never disagree about line count.
    // Both sides come off, matching what draw_text_in_rect reserves.
    const float inset_both = 2.f * inset_for(ent);
    const bool wraps = label.text_overflow == TextOverflow::Wrap &&
                       widget.font_size_explicitly_set &&
                       widget.computed[Axis::X] > inset_both;

    // Wrap without a pinned size silently does nothing, which reads as Wrap
    // being broken. The requirement is real: auto-fit sizes from the measured
    // text and wrapping changes the measurement.
    if (label.text_overflow == TextOverflow::Wrap &&
        !widget.font_size_explicitly_set) {
      warn_once(widget.id,
                "'{}' asks for TextOverflow::Wrap but has no explicit font "
                "size, so it will not wrap. Add with_font_size(...) -- "
                "wrapping needs a pinned size to measure against.",
                ent.has<UIComponentDebug>()
                    ? ent.get<UIComponentDebug>().name()
                    : fmt::format("entity_{}", widget.id));
    }
    // Runs only when something in them isn't ordinary text at the label's
    // size. Plain and styled labels keep the string path they've always
    // measured through, which also means this still measures a bold span
    // in the component's face; a script at least gets its own size, since
    // a box sized for H2O at full size is visibly too wide, and a run bigger
    // than the label gets a line tall enough to hold it.
    const bool has_objects = std::any_of(
        label.spans.begin(), label.spans.end(), [](const TextSpan &s) {
          return s.object.has_value() || !text_span_sits_on_line(s);
        });
    const auto measure_runs = [&](float max_w) {
      if (!has_objects)
        return ui::detail::measure_wrapped(content, max_w, measure_one);
      const float measured_h = measure_one("Ag").y;
      const float line_h = measured_h > 0.f ? measured_h : font_size;
      // The same ascent baseline_offset asks for, so a box and a row of
      // baseline-aligned children can't disagree about the face.
      const auto ascent_at = [&](float size) {
        if (external_baseline)
          return external_baseline(font_name, size);
        if (auto *fm = EntityHelper::get_singleton_cmp<FontManager>())
          return text_ascent(fm->get_font(font_name), size);
        return 0.8f * size;
      };
      return ui::detail::measure_wrapped_runs(
          label.spans, max_w,
          [&](const std::string &t, const TextSpan &run) {
            return measure_at(t, text_span_font_size(run, font_size)).x;
          },
          font_size, line_h, [&](const TextSpan &run) {
            const float run_size = text_span_font_size(run, font_size);
            const float run_h = measure_at("Ag", run_size).y;
            return ui::detail::text_run_geometry(
                run, font_size, line_h, line_h, ascent_at(font_size),
                run_h > 0.f ? run_h : run_size, ascent_at(run_size));
          });
    };
    Vector2Type result;
    int line_count = 1;
    if (wraps || content.find('\n') != std::string::npos) {
      // max_width gets applied after this, so wrap against the capped width
      // or we count lines for a width the box never has.
      float wrap_w = widget.computed[Axis::X];
      const float cap =
          resolve_constraint(widget, widget.max_size[Axis::X], Axis::X);
      if (cap >= 0.f && wrap_w > cap)
        wrap_w = cap;
      const float max_w = wraps ? wrap_w - inset_both : 1e9f;
      const auto m = measure_runs(max_w);
      line_count = m.line_count;
      result = Vector2Type{m.width, m.height};
    } else if (has_objects) {
      const auto m = measure_runs(1e9f);
      result = Vector2Type{m.width, m.height};
    } else {
      result = measure_one(content);
    }
    // Charge the inset the renderer will reserve. Without this a Dim::Text box
    // is sized to the bare glyphs and then drawn into with both sides taken
    // off, so the text it was measured from no longer fits.
    result.x += inset_both;
    // A pinned line height replaces the measured one, so the box is the
    // number of rows the renderer will stack at that height.
    if (label.line_height.has_value()) {
      const float lh = resolve_font(*label.line_height, widget);
      if (lh > 0.f)
        result.y = lh * static_cast<float>(std::max(1, line_count));
    }

    switch (axis) {
    case Axis::X:
      return result.x;
    case Axis::Y:
      return result.y;
    case Axis::left:
    case Axis::top:
    case Axis::right:
    case Axis::bottom:
      log_error("Text size not supported for axis {}",
                static_cast<int>(axis));
      break;
    }
    return 0.f;
  }

  float compute_size_for_standalone_expectation(UIComponent &widget,
                                                Axis axis) {
    const Size &exp = widget.desired[axis];
    switch (exp.dim) {
    case Dim::Pixels:
      return resolve_pixels(exp.value, widget);
    case Dim::ScreenPercent:
    case Dim::Design:
    case Dim::NativePixels:
      return resolve_size(exp, axis, widget);
    case Dim::Text:
      return get_text_size_for_axis(widget, axis);
    case Dim::Percent:
    case Dim::None:
    case Dim::Children:
    case Dim::Expand:
      return widget.computed[axis];
    }
    return widget.computed[axis];
  }

  float scrollbar_gutter_px(UIComponent &widget, Axis axis) {
    if (widget.id < 0 || static_cast<size_t>(widget.id) >= mapping.size() ||
        mapping[static_cast<size_t>(widget.id)] == nullptr)
      return 0.f;
    Entity &ent = *mapping[static_cast<size_t>(widget.id)];
    if (!ent.has<HasScrollView>())
      return 0.f;
    const HasScrollView &sv = ent.get<HasScrollView>();
    if (!sv.scrollbar_gutter)
      return 0.f;
    const bool trailing =
        ((axis == Axis::right || axis == Axis::X) && sv.vertical_enabled) ||
        ((axis == Axis::bottom || axis == Axis::Y) && sv.horizontal_enabled);
    if (!trailing)
      return 0.f;
    // The edge inset is part of what the bar takes: reserving the thickness
    // alone lets content under a bar that stands in from the edge.
    return resolve_size(sv.scrollbar_thickness, Axis::Y, widget) +
           std::max(0.f, resolve_size(sv.scrollbar_track_inset_edge, Axis::Y,
                                      widget));
  }
  float compute_padding_for_standalone_expectation(UIComponent &widget,
                                                   Axis axis) {
    const float no_change = widget.computed_padd[axis];

    const auto compute = [&](const Size &exp) {
      switch (exp.dim) {
      case Dim::Pixels:
        return resolve_pixels(exp.value, widget);
      case Dim::ScreenPercent:
      case Dim::Design:
      case Dim::NativePixels:
        return resolve_size(exp, axis, widget);
      case Dim::Text:
        log_error("Padding by dimension text not supported");
        return no_change;
      case Dim::Children:
        log_error("Padding by children not supported");
        return no_change;
      case Dim::Percent:
      case Dim::None:
      case Dim::Expand:
        return no_change;
      }
      return no_change;
    };

    const auto &padd = widget.desired_padding;
    switch (axis) {
    case Axis::X:
      return compute(padd[Axis::left]) + compute(padd[Axis::right]) +
             scrollbar_gutter_px(widget, axis);
    case Axis::Y:
      return compute(padd[Axis::top]) + compute(padd[Axis::bottom]) +
             scrollbar_gutter_px(widget, axis);
    case Axis::top:
    case Axis::left:
    case Axis::right:
    case Axis::bottom:
      return compute(padd[axis]) + scrollbar_gutter_px(widget, axis);
    }
    return no_change;
  }

  float compute_margin_for_standalone_expectation(UIComponent &widget,
                                                  Axis axis) {
    const float no_change = widget.computed_margin[axis];

    const auto compute = [&](const Size &exp) {
      switch (exp.dim) {
      case Dim::Pixels:
        return resolve_pixels(exp.value, widget);
      case Dim::Text:
        // Text falls through to the raw-value resolution below.
        log_error("Margin by dimension text not supported");
      case Dim::ScreenPercent:
      case Dim::Design:
      case Dim::NativePixels:
        return resolve_size(exp, axis, widget);
      case Dim::Children:
        log_error("Margin by dimension children not supported");
      case Dim::Percent:
      case Dim::None:
      case Dim::Expand:
        return no_change;
      }
      return no_change;
    };

    const auto &margin = widget.desired_margin;
    switch (axis) {
    case Axis::X:
      return compute(margin[Axis::left]) + compute(margin[Axis::right]);
    case Axis::Y:
      return compute(margin[Axis::top]) + compute(margin[Axis::bottom]);
    case Axis::top:
    case Axis::left:
    case Axis::right:
    case Axis::bottom:
      return compute(margin[axis]);
    }
    return no_change;
  }

  // Percent sizes use the parent's content area, computed minus padding.
  float compute_size_for_parent_expectation(UIComponent &widget, Axis axis) {
    const Size &exp = widget.desired[axis];
    const float no_change = widget.computed[axis];

    // Expand resolves in tax_refund and must not keep the -1 sentinel.
    if (exp.dim == Dim::Expand)
      return 0.f;
    if (widget.parent == -1) {
      if (exp.dim == Dim::Percent)
        log_error("Trying to compute percent expectation for {}, but never "
                  "set parent",
                  widget.id);
      return no_change;
    }
    UIComponent &parent = cmp(widget.parent);
    if (parent.computed[axis] == -1) {
      if (is_dimension_percent_based(widget.desired_padding, axis))
        log_error("Trying to compute expectation for {}, but parent {} size "
                  "hasnt been calculated yet",
                  widget.id, widget.parent);
      return no_change;
    }
    return exp.dim == Dim::Percent
               ? fmaxf(0.f,
                       exp.value * (parent.computed[axis] -
                                    parent.computed_padd[axis]) -
                           widget.computed_margin[axis])
               : no_change;
  }

  float compute_padding_for_parent_expectation(UIComponent &widget, Axis axis) {
    const float no_change = widget.computed_padd[axis];

    if (widget.parent == -1) {
      if (widget.desired_padding[axis].dim == Dim::Percent)
        log_error("Trying to compute padding percent expectation for {}, "
                  "but never set parent",
                  widget.id);
      return no_change;
    }
    UIComponent &parent = cmp(widget.parent);
    if (parent.computed[axis] == -1) {
      if (is_dimension_percent_based(widget.desired_padding, axis))
        log_error("Trying to compute padding percent expectation for {}, "
                  "but parent {} size not calculated yet",
                  widget.id, widget.parent);
      return no_change;
    }

    const auto compute = [&](const Size &exp, float parent_value,
                              float gutter) {
      switch (exp.dim) {
      // Unsupported kinds fall through into Percent.
      case Dim::Children:
        log_error("Padding by children not supported");
      case Dim::Text:
        log_error("Padding by dimension text not supported");
      case Dim::Expand:
        log_error("Padding by expand not supported");
      case Dim::Percent:
        return exp.value * parent_value + gutter;
      case Dim::ScreenPercent:
      case Dim::Design:
      case Dim::NativePixels:
      case Dim::None:
      case Dim::Pixels:
        return no_change;
      }
      return no_change;
    };

    const auto &padd = widget.desired_padding;
    switch (axis) {
    case Axis::X:
      return compute(padd[Axis::left], parent.computed[Axis::X], 0.f) +
             compute(padd[Axis::right], parent.computed[Axis::X],
                      scrollbar_gutter_px(widget, Axis::right));
    case Axis::Y:
      return compute(padd[Axis::top], parent.computed[Axis::Y], 0.f) +
             compute(padd[Axis::bottom], parent.computed[Axis::Y],
                      scrollbar_gutter_px(widget, Axis::bottom));
    case Axis::left:
    case Axis::right:
      return compute(padd[axis], parent.computed[Axis::X],
                      scrollbar_gutter_px(widget, axis));
    case Axis::top:
    case Axis::bottom:
      return compute(padd[axis], parent.computed[Axis::Y],
                      scrollbar_gutter_px(widget, axis));
    }
    return no_change;
  }

  float compute_margin_for_parent_expectation(UIComponent &widget, Axis axis) {
    const float no_change = widget.computed_margin[axis];

    if (widget.parent == -1) {
      if (is_dimension_percent_based(widget.desired_padding, axis))
        log_error("Trying to compute margin percent expectation for {}, "
                  "but no parent",
                  widget.id);
      return no_change;
    }
    UIComponent &parent = cmp(widget.parent);
    if (parent.computed[axis] == -1) {
      if (is_dimension_percent_based(widget.desired_padding, axis))
        log_error("Trying to compute margin percent expectation for {}, "
                  "but parent {} size not calculated yet",
                  widget.id, widget.parent);
      return no_change;
    }

    const auto compute = [&](const Size &exp, float parent_value) {
      return exp.dim == Dim::Percent ? exp.value * parent_value : no_change;
    };

    const auto &margin = widget.desired_margin;
    switch (axis) {
    case Axis::X:
      return compute(margin[Axis::left], parent.computed[Axis::X]) +
             compute(margin[Axis::right], parent.computed[Axis::X]);
    case Axis::Y:
      return compute(margin[Axis::top], parent.computed[Axis::Y]) +
             compute(margin[Axis::bottom], parent.computed[Axis::Y]);
    case Axis::left:
    case Axis::right:
      return compute(margin[axis], parent.computed[Axis::X]);
    case Axis::top:
    case Axis::bottom:
      return compute(margin[axis], parent.computed[Axis::Y]);
    }
    return no_change;
  }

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
  // Design and native sizes are exact in a space the screen grid knows
  // nothing about, so the grid may not move them or where they land.
  // pixels() keeps its older bargain -- exact size, snapped running total --
  // because changing that would move every screen already built on it.
  static bool placed_exactly(const UIComponent &child, Axis axis) {
    const Dim dim = child.desired[axis].dim;
    return dim == Dim::Design || dim == Dim::NativePixels;
  }

  float snapped_extent(const UIComponent &child, Axis axis) {
    if (!enable_grid_snapping || child.skip_grid_snap ||
        is_exact_size(child.desired[axis].dim))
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
                         SnapDir dir = SnapDir::Nearest) {
    (void)axis;
    const float grid_unit = this->grid_unit();
    const float units = value / grid_unit;
    float snapped = (dir == SnapDir::Down    ? std::floor(units)
                     : dir == SnapDir::Up    ? std::ceil(units)
                                             : std::round(units)) *
                    grid_unit;
    // Never snap a positive value to zero — this caused pixels(1) dividers
    // to compute as height 0.
    if (value > 0.f && snapped == 0.f)
      snapped = grid_unit;
    return snapped;
  }

  void calculate_standalone_values(UIComponent &widget) {
    widget.computed[Axis::X] =
        compute_size_for_standalone_expectation(widget, Axis::X);
    widget.computed[Axis::Y] =
        compute_size_for_standalone_expectation(widget, Axis::Y);

    write_each_spacing(widget, widget.computed_padd,
                       [&](UIComponent &w, Axis a) {
                         return compute_padding_for_standalone_expectation(w,
                                                                           a);
                       });

    write_each_spacing(widget, widget.computed_margin,
                       [&](UIComponent &w, Axis a) {
                         return compute_margin_for_standalone_expectation(w,
                                                                          a);
                       });
  }

  void calculate_standalone(UIComponent &widget) {
    calculate_standalone_values(widget);

    for (EntityID child_id : widget.children) {
      calculate_standalone(cmp(child_id));
    }
  }

  void calculate_those_with_parents(UIComponent &widget) {
    widget.computed[Axis::X] =
        compute_size_for_parent_expectation(widget, Axis::X);
    widget.computed[Axis::Y] =
        compute_size_for_parent_expectation(widget, Axis::Y);

    write_each_spacing(widget, widget.computed_padd,
                       [&](UIComponent &w, Axis a) {
                         return compute_padding_for_parent_expectation(w, a);
                       });

    write_each_spacing(widget, widget.computed_margin,
                       [&](UIComponent &w, Axis a) {
                         return compute_margin_for_parent_expectation(w, a);
                       });

    for (EntityID child_id : widget.children) {
      calculate_those_with_parents(cmp(child_id));
    }
  }

  float _sum_children_axis_for_child_exp(UIComponent &widget, Axis axis) {
    const bool is_main_axis =
        (widget.flex_direction == FlexDirection::Row && axis == Axis::X) ||
        (widget.flex_direction == FlexDirection::Column && axis == Axis::Y);
    const float gap = is_main_axis && widget.desired_gap.value > 0.f
                          ? resolve_gap(widget.desired_gap, widget, axis)
                          : 0.f;
    const bool snaps = is_main_axis && enable_grid_snapping &&
                       !widget.skip_grid_snap;
    float offset = 0.f;
    float end = 0.f;
    for (EntityID entityID : widget.children) {
      const UIComponent &child = cmp(entityID);
      // Dont worry about any children that are absolutely positioned
      if (child.absolute)
        continue;
      // Ignore anything that should be hidden
      if (child.should_hide)
        continue;

      // Include child margins so Dim::Children parents are sized to fit
      // children including their external spacing.
      float cs = is_stretch_child(widget, child, axis)
                     ? child.computed_margin[axis]
                     : snapped_extent(child, axis) +
                           child.computed_margin[axis];

      if ( //
          child.desired[axis].dim == Dim::Percent &&
          widget.desired[axis].dim == Dim::Children
          //
      ) {
        log_error("Parents sized with mode 'children' cannot have "
                  "children sized with mode 'percent'. Failed when checking "
                  "children for {} axis {}",
                  widget.id, static_cast<int>(axis));
      }

      //  no computed value yet
      if (cs == -1) {
        // Instead of silently ignoring this, check the cases above
        log_error("expect that all children have been solved by now child {} "
                  "parent {}",
                  entityID, widget.id);
      }
      end = offset + cs;
      offset = end + gap;
      if (snaps && !child.skip_grid_snap && !placed_exactly(child, axis))
        offset = snap_to_8pt_grid(offset, axis);
    }
    return end;
  }
  float _max_child_size(UIComponent &widget, Axis axis) {
    if (axis == Axis::Y &&
        static_cast<bool>(widget.flex_direction & FlexDirection::Row)) {
      if (auto target = row_baseline_target(widget)) {
        float need = 0.f;
        for (EntityID child_id : widget.children) {
          UIComponent &child = cmp(child_id);
          if (child.absolute || child.should_hide)
            continue;
          float bottom = child.computed[axis] + child.computed_margin[axis];
          if (wants_baseline(widget, child)) {
            const float b = baseline_offset(child).value_or(0.f);
            bottom = *target - b + child.computed[axis] +
                     child.computed_margin[Axis::bottom];
          }
          need = fmaxf(need, bottom);
        }
        return need;
      }
    }
    float max_child_size = 0.f;
    for (EntityID child_id : widget.children) {
      UIComponent &child = cmp(child_id);
      // Dont worry about any children that are absolutely positioned
      if (child.absolute)
        continue;
      // Ignore anything that should be hidden
      if (child.should_hide)
        continue;

      float cs = is_stretch_child(widget, child, axis)
                     ? 0.f
                     : child.computed[axis];
      if (cs == -1) {
        if (child.desired[axis].dim == Dim::Percent &&
            widget.desired[axis].dim == Dim::Children) {
          VALIDATE(false, "Parents sized with mode 'children' cannot have "
                          "children sized with mode 'percent'.");
        }
        // Instead of silently ignoring this, check the cases above
        VALIDATE(false, "expect that all children have been solved by now");
      }
      max_child_size = fmaxf(max_child_size,
                             cs + child.computed_margin[axis]);
    }

    return max_child_size;
  }

  float compute_size_for_child_expectation(UIComponent &widget, Axis axis) {
    float no_change = widget.computed[axis];

    Size exp = widget.desired[axis];
    if (exp.dim != Dim::Children)
      return no_change;

    // Include padding so that computed[axis] for Children-sized widgets
    // consistently represents the full box (content + padding), matching
    // the semantics of Pixels/ScreenPercent/Percent sizing modes. This
    // lets solve_violations and compute_relative_positions uniformly use
    // (computed - padding) as the content area for all sizing modes.
    float pad = widget.computed_padd[axis];

    float existing_desire = exp.value;
    if (widget.children.empty()) {
      // For leaf elements with a text label (e.g. buttons using children()
      // sizing), fall back to text measurement so the element is sized to
      // fit its label content rather than collapsing to padding-only.
      float text_size = 0.f;
      if (widget.id >= 0 &&
          static_cast<size_t>(widget.id) < mapping.size() &&
          mapping[widget.id] != nullptr) {
        const Entity &ent = *mapping[widget.id];
        if (!ent.is_missing<HasLabel>()) {
          text_size = get_text_size_for_axis(widget, axis);
        }
      }

      // Make sure we arent setting -1 in this case
      return std::max(0.f,
                      // if the component has no children, but the
                      // expected size was set, use that instead
                      // TODO does this need to be a setting? is this
                      // generally a decent choice
                      std::max({no_change, existing_desire, text_size})) +
             pad;
    }

    float expectation = _sum_children_axis_for_child_exp(widget, axis);

    // the min non-flex side of the box, should be whatever the largest
    // child is for example, when flexing down, the box should be as wide as
    // the widest child
    if ((widget.flex_direction & FlexDirection::Column) && axis == Axis::X) {
      expectation = _max_child_size(widget, axis);
      expectation = std::max(expectation, existing_desire);
    }

    if ((widget.flex_direction & FlexDirection::Row) && axis == Axis::Y) {
      expectation = _max_child_size(widget, axis);
      expectation = std::max(expectation, existing_desire);
    }

    return expectation + pad;
  }

  void calculate_those_with_children(UIComponent &widget) {
    // Note, we dont early return when empty, because
    // there is some min_height/width logic in the compute
    // size and so we need run those
    // (specifically this is for dropdown but anything with changing
    // children probably needs this)

    for (EntityID child : widget.children) {
      calculate_those_with_children(cmp(child));
    }

    auto size_x = compute_size_for_child_expectation(widget, Axis::X);
    auto size_y = compute_size_for_child_expectation(widget, Axis::Y);

    widget.computed[Axis::X] = size_x;
    widget.computed[Axis::Y] = size_y;
  }

  /// Resolve a constraint Size to pixels for min/max application.
  /// Returns -1 if the constraint is not applicable (Dim::None).
  float resolve_constraint(UIComponent &widget, Size constraint, Axis axis) {
    switch (constraint.dim) {
    case Dim::None:
      return -1.f; // No constraint
    case Dim::Pixels:
      return resolve_pixels(constraint.value, widget);
    case Dim::ScreenPercent:
    case Dim::Design:
    case Dim::NativePixels:
      return resolve_size(constraint, axis, widget);
    case Dim::Percent: {
      // Percent of parent's content area (computed minus padding only;
      // margins are external spacing and not included in computed).
      if (widget.parent == -1)
        return -1.f;
      UIComponent &parent = cmp(widget.parent);
      float parent_size = parent.computed[axis] - parent.computed_padd[axis];
      return constraint.value * parent_size;
    }
    case Dim::Text:
      // Min/max by text size: resolve to the measured label extent on this
      // axis. Enables e.g. a tab with expand() width and min_width(text()) so
      // it fills its fair share but never shrinks below its own label.
      return get_text_size_for_axis(widget, axis);
    case Dim::Children:
    case Dim::Expand:
      // These don't make sense as min/max constraints
      return -1.f;
    }
    return -1.f;
  }

  // A content floor (min_width(text())) on a label that ellipsizes is a
  // preference, not a guarantee: the text itself declared it can truncate,
  // so under pressure the box may go below the floor. Pixel floors are hard.
  bool soft_text_floor(UIComponent &child, Axis axis) {
    if (axis != Axis::X || child.min_size[axis].dim != Dim::Text)
      return false;
    const Entity &ent = to_ent(child.id);
    return ent.has<HasLabel>() &&
           ent.get<HasLabel>().text_overflow == TextOverflow::Ellipsis;
  }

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
      SmallVector<float, 16> &targets) {
    const size_t n = expanders.size();
    const auto weight = [&](size_t i) {
      return expanders[i]->desired[axis].value;
    };
    const auto share_of = [&](size_t i, float pool, float active_weight,
                              size_t active_count) {
      return active_weight > 0.f
                 ? pool * (weight(i) / active_weight)
                 : pool / static_cast<float>(active_count);
    };

    SmallVector<char, 16> frozen;
    for (size_t i = 0; i < n; ++i)
      frozen.push_back(0);
    float remaining = available;
    for (size_t i = 0; i < n; ++i) {
      if (floors[i] > 0.f && !soft_floor[i]) {
        targets[i] = floors[i];
        frozen[i] = 1;
        remaining -= floors[i];
      }
    }
    if (remaining <= 0.f)
      return;

    float soft_total = 0.f;
    for (size_t i = 0; i < n; ++i)
      if (!frozen[i])
        soft_total += floors[i];
    if (soft_total > remaining) {
      for (size_t i = 0; i < n; ++i)
        if (!frozen[i])
          targets[i] = remaining * (floors[i] / soft_total);
      return;
    }

    while (true) {
      float active_weight = 0.f;
      size_t active_count = 0;
      for (size_t i = 0; i < n; ++i)
        if (!frozen[i]) {
          active_weight += weight(i);
          ++active_count;
        }
      if (active_count == 0)
        return;
      bool froze = false;
      for (size_t i = 0; i < n; ++i) {
        if (frozen[i] || floors[i] <= 0.f)
          continue;
        if (share_of(i, remaining, active_weight, active_count) <
            floors[i] - 0.01f) {
          targets[i] = floors[i];
          remaining -= floors[i];
          frozen[i] = 1;
          froze = true;
        }
      }
      if (froze)
        continue;
      for (size_t i = 0; i < n; ++i)
        if (!frozen[i])
          targets[i] = share_of(i, remaining, active_weight, active_count);
      return;
    }
  }

  /// Apply min/max constraints to a widget's computed size.
  void apply_size_constraints(UIComponent &widget) {
    for (Axis axis : {Axis::X, Axis::Y}) {
      float min_val = resolve_constraint(widget, widget.min_size[axis], axis);
      float max_val = resolve_constraint(widget, widget.max_size[axis], axis);

      // Soft text floors on expand children were settled by the split,
      // possibly below the floor so the row fits; raising them again here
      // would push the row back out of the container.
      const bool floor_settled_by_split =
          widget.desired[axis].dim == Dim::Expand &&
          soft_text_floor(widget, axis);
      if (!floor_settled_by_split && min_val >= 0.f &&
          widget.computed[axis] < min_val) {
        widget.computed[axis] = min_val;
      }
      if (max_val >= 0.f && widget.computed[axis] > max_val) {
        widget.computed[axis] = max_val;
      }
    }
  }

  // `layout_children` is the caller's already-filtered child list, reused here
  // so we don't re-walk and re-filter widget.children on each axis.
  void tax_refund(UIComponent &widget, Axis axis, float error,
                  const SmallVector<UIComponent *, 16> &layout_children) {
    (void)widget;

    // First, check for Expand children and distribute to them
    float total_expand_weight = 0.f;
    for (UIComponent *child : layout_children) {
      if (child->desired[axis].dim == Dim::Expand) {
        total_expand_weight += child->desired[axis].value;
      }
    }

    if (total_expand_weight > 0.f) {
      float available_space = std::abs(error);

      SmallVector<UIComponent *, 16> expanders;
      bool all_snappable = enable_grid_snapping;
      for (UIComponent *child : layout_children) {
        if (child->desired[axis].dim != Dim::Expand)
          continue;
        expanders.push_back(child);
        if (child->skip_grid_snap)
          all_snappable = false;
      }

      // Floors take part in the split: a child frozen at its floor is paid
      // for by the others (see expand_targets_with_floors). Splitting first
      // and raising to the floor afterwards always overshot the container
      // by however much the longest tab needed.
      const size_t n = expanders.size();
      SmallVector<float, 16> floors;
      SmallVector<char, 16> soft_floor;
      float total_floor = 0.f;
      for (UIComponent *child : expanders) {
        const float m =
            resolve_constraint(*child, child->min_size[axis], axis);
        const float fv = m > 0.f ? m : 0.f;
        floors.push_back(fv);
        total_floor += fv;
        soft_floor.push_back(soft_text_floor(*child, axis) ? 1 : 0);
      }
      if (total_floor > 0.f && n > 0) {
        SmallVector<float, 16> targets;
        for (size_t i = 0; i < n; ++i)
          targets.push_back(0.f);
        expand_targets_with_floors(expanders, floors, soft_floor, axis,
                                   available_space, targets);
        if (all_snappable) {
          const float unit = grid_unit();
          const int total_units =
              static_cast<int>(std::floor(available_space / unit));
          SmallVector<int, 16> units;
          int used = 0;
          for (size_t i = 0; i < n; ++i) {
            // A target sitting on its floor rounds up, so snapping does not
            // shrink a tab back under its own label.
            const bool at_floor =
                floors[i] > 0.f &&
                std::abs(targets[i] - floors[i]) <= 0.01f;
            units.push_back(at_floor
                                ? static_cast<int>(std::ceil(floors[i] / unit))
                                : static_cast<int>(
                                      std::floor(targets[i] / unit)));
            used += units[i];
          }
          if (used > total_units) {
            // Rounding every floor up overshot the row; plain floors it
            // is (a floor can lose one grid unit in that squeeze).
            used = 0;
            for (size_t i = 0; i < n; ++i) {
              units[i] = static_cast<int>(std::floor(targets[i] / unit));
              used += units[i];
            }
          }
          SmallVector<size_t, 16> order;
          for (size_t i = 0; i < n; ++i)
            order.push_back(i);
          std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return (targets[a] / unit - static_cast<float>(units[a])) >
                   (targets[b] / unit - static_cast<float>(units[b]));
          });
          for (int k = 0; k < total_units - used; ++k)
            units[order[static_cast<size_t>(k) % n]]++;
          for (size_t i = 0; i < n; ++i)
            expanders[i]->computed[axis] =
                static_cast<float>(units[i]) * unit;
        } else {
          for (size_t i = 0; i < n; ++i)
            expanders[i]->computed[axis] = targets[i];
        }
        return;
      }

      // Each share is snapped down later, on its own, so a plain proportional
      // split loses up to a grid unit per child. Eight cards in a row came to
      // 47px short and the slack all piled up on the right. Hand out whole
      // units and give the remainder to the largest fractions instead, which
      // fills the row and leaves siblings at most one unit apart.
      if (all_snappable && !expanders.empty()) {
        const float unit = grid_unit();
        const int total_units =
            static_cast<int>(std::floor(available_space / unit));
        SmallVector<std::pair<float, UIComponent *>, 16> fractions;
        int assigned = 0;
        for (UIComponent *child : expanders) {
          const float ideal =
              static_cast<float>(total_units) *
              (child->desired[axis].value / total_expand_weight);
          const int whole = static_cast<int>(std::floor(ideal));
          child->computed[axis] = static_cast<float>(whole) * unit;
          assigned += whole;
          fractions.push_back({ideal - static_cast<float>(whole), child});
        }
        std::sort(
            fractions.begin(), fractions.end(),
            [](const auto &a, const auto &b) { return a.first > b.first; });
        for (int i = 0;
             i < total_units - assigned && i < static_cast<int>(fractions.size());
             i++)
          fractions[static_cast<size_t>(i)].second->computed[axis] += unit;
        return;
      }

      for (UIComponent *child : expanders)
        child->computed[axis] =
            available_space *
            (child->desired[axis].value / total_expand_weight);
      return;
    }

    // No Expand children - fall back to original strictness=0 distribution
    int num_eligible_children = 0;
    for (UIComponent *child : layout_children) {
      if (child->desired[axis].strictness == 0.f) {
        num_eligible_children++;
      }
    }

    if (num_eligible_children == 0) {
      log_trace("I have all this money to return, but no one wants it :(");
      return;
    }

    float indiv_refund = error / num_eligible_children;
    for (UIComponent *child : layout_children) {
      if (child->desired[axis].strictness == 0.f) {
        child->computed[axis] += abs(indiv_refund);
        log_trace("Just gave back, time for trickle down");
        tax_refund(*child, axis, indiv_refund);
      }
      // TODO idk if we should do this for all non 1.f children?
      // if (exp.strictness == 1.f || child->ignore_size) {
      // continue;
      // }
    }
  }

  void tax_refund(UIComponent &widget, Axis axis, float error) {
    SmallVector<UIComponent *, 16> layout_children;
    for (EntityID child_id : widget.children) {
      UIComponent &child = cmp(child_id);
      // Dont worry about any children that are absolutely positioned
      // Ignore anything that should be hidden
      if (child.absolute || child.should_hide)
        continue;
      layout_children.push_back(&child);
    }
    tax_refund(widget, axis, error, layout_children);
  }

  void solve_violations(UIComponent &widget) {
    const float ACCEPTABLE_ERROR = 1.f;

    SmallVector<UIComponent *, 16> layout_children;
    // Absolute children take no part in this widget's size budget, but their
    // own subtrees still have to be solved -- see the recursion at the bottom.
    SmallVector<UIComponent *, 16> absolute_children;
    for (EntityID child_id : widget.children) {
      UIComponent &child_cmp = cmp(child_id);
      // Ignore anything that should be hidden
      if (child_cmp.should_hide)
        continue;
      if (child_cmp.absolute)
        absolute_children.push_back(&child_cmp);
      else
        layout_children.push_back(&child_cmp);
    }

    const size_t num_children = layout_children.size();
    if (num_children == 0) {
      solve_absolute_children(absolute_children);
      return;
    }

    // Re-resolve Percent children against our now-final size. Percent is first
    // computed in the parent-expectation pass, but a parent sized by Expand
    // isn't final until here, so its percent children were left at 0.
    // solve_violations is top-down (parent solved before child), so
    // widget.computed is final now. Skip Children-sized axes: a percent child
    // of a shrink-to-fit parent is contradictory and stays 0.
    for (UIComponent *child : layout_children) {
      for (Axis axis : {Axis::X, Axis::Y}) {
        if (child->desired[axis].dim != Dim::Percent)
          continue;
        if (widget.desired[axis].dim == Dim::Children)
          continue;
        const float avail = widget.computed[axis] - widget.computed_padd[axis];
        if (avail <= 0.f)
          continue;
        child->computed[axis] =
            fmaxf(0.f, child->desired[axis].value * avail -
                           child->computed_margin[axis]);
      }
      // Wrapped text only knows its height once that width is final.
      if (child->desired[Axis::Y].dim == Dim::Text)
        child->computed[Axis::Y] = get_text_size_for_axis(*child, Axis::Y);
    }

    // me -> left -> right

    // snapped_extent, not computed: placement rounds each child up to the grid
    // and the solver has to budget for the size it will actually get. Summing
    // the raw one hands an expand() sibling slack that is already spent, and
    // the last child lands outside the row.
    const auto _total_child = [this, &layout_children](Axis axis) {
      float sum = 0.f;
      for (UIComponent *child : layout_children) {
        // Include child margins: positioning uses extent + margin for
        // layout spacing, so the solver must account for the same total.
        sum += snapped_extent(*child, axis) + child->computed_margin[axis];
      }
      return sum;
    };

    const auto _max_child = [this, &layout_children](Axis axis) {
      float max_val = 0.f;
      for (UIComponent *child : layout_children) {
        max_val = fmaxf(max_val, snapped_extent(*child, axis) +
                                     child->computed_margin[axis]);
      }
      return max_val;
    };

    // Determine main vs cross axis for flex layout.
    // Main axis: children stack (sizes sum). Cross axis: children overlap
    // (only the largest matters). Using sum for the cross axis would
    // incorrectly shrink all children to fit a budget N times too small.
    bool is_col =
        static_cast<bool>(widget.flex_direction & FlexDirection::Column);
    bool is_rw = static_cast<bool>(widget.flex_direction & FlexDirection::Row);

    // Cross-axis expand() is stretch: children overlap there, so it takes the
    // whole content box rather than the slack tax_refund splits on the main one.
    if (is_col != is_rw) {
      const Axis cross = is_col ? Axis::X : Axis::Y;
      const float content =
          fmaxf(0.f, widget.computed[cross] - widget.computed_padd[cross]);
      for (UIComponent *child : layout_children) {
        if (child->desired[cross].dim == Dim::Expand) {
          child->computed[cross] =
              fmaxf(0.f, content - child->computed_margin[cross]);
        } else if (is_stretch_child(widget, *child, cross)) {
          child->computed[cross] =
              fmaxf(0.f, content - child->computed_margin[cross]);
        }
      }
    }

    const auto _solve_error_optional = [&layout_children](Axis axis,
                                                          float *error) {
      int num_optional_children = 0;
      for (UIComponent *child : layout_children) {
        if (child->desired[axis].strictness == 0.f) {
          num_optional_children++;
        }
      }
      // were there any children who dont care about their size?
      if (num_optional_children != 0) {
        float approx_epc = *error / num_optional_children;
        for (UIComponent *child : layout_children) {
          Size exp = child->desired[axis];
          if (exp.strictness == 0.f) {
            float cur_size = child->computed[axis];
            child->computed[axis] = fmaxf(0, cur_size - approx_epc);
            if (cur_size > approx_epc)
              *error -= approx_epc;
          }
        }
      }
    };

    const auto shrink_floor = [this](UIComponent *child, Axis axis) {
      float floor = 0.f;
      const float mn = resolve_constraint(*child, child->min_size[axis], axis);
      // An explicit minimum is the caller's answer for a composite whose
      // children resize with it. Summing those children at their current
      // size would make a percent-sized slider track look rigid.
      if (mn > 0.f)
        return mn;
      bool has_flow_child = false;
      for (EntityID cid : child->children) {
        UIComponent &gc = cmp(cid);
        if (!gc.absolute && !gc.should_hide)
          has_flow_child = true;
      }
      if (has_flow_child) {
        const bool child_main =
            (child->flex_direction == FlexDirection::Row && axis == Axis::X) ||
            (child->flex_direction == FlexDirection::Column &&
             axis == Axis::Y);
        const float content =
            child_main ? _sum_children_axis_for_child_exp(*child, axis)
                       : _max_child_size(*child, axis);
        floor = fmaxf(floor, content + child->computed_padd[axis]);
      } else {
        Entity &ent = to_ent(child->id);
        if (ent.has<HasLabel>() && !soft_text_floor(*child, axis))
          floor = fmaxf(floor, get_text_size_for_axis(*child, axis) +
                                   child->computed_padd[axis]);
      }
      return floor;
    };

    const auto fix_violating_children =
        [num_children, &layout_children, &shrink_floor](Axis axis,
                                                        float error) {
          VALIDATE(num_children != 0, "Should never have zero children");

          size_t num_strict_children = 0;
          for (UIComponent *child : layout_children) {
            if (child->desired[axis].strictness == 1.f) {
              num_strict_children++;
            }
          }

          // If there is any error left,
          // we have to take away from the allowed children;
          // Note: num_ignorable_children is 0 since layout_children already
          // excludes absolute and should_hide

          size_t num_resizeable_children = num_children - num_strict_children;

          /* support flex flags
          // TODO we cannot enforce the assert below in the case of wrapping
          // because the positioning happens after error correction
          if (error > ACCEPTABLE_ERROR && num_resizeable_children == 0 &&
              //
              !((widget->flexflags & GrowFlags::Column) ||
                (widget->flexflags & GrowFlags::Row))
              //
          ) {
              widget->print_tree();
              log_warn("Error was {}", error);
              VALIDATE(
                  num_resizeable_children > 0,
                  "Cannot fit all children inside parent and unable to resize
          any of " "the children");
          }
          */

          // Distribute the whole error in one pass, weighted by each child's
          // shrink capacity (1 - strictness), instead of taking only a
          // (1 - strictness) fraction of an even split. The old form
          // under-corrected geometrically: with one child at strictness 0.9 it
          // removed 10% of the remaining error per pass, so the 10-iteration
          // cap left 0.9^11 of it behind (432 -> 333.19 instead of 288).
          float total_shrink_weight = 0.f;
          for (UIComponent *child : layout_children) {
            if (child->computed[axis] > shrink_floor(child, axis))
              total_shrink_weight += 1.f - child->desired[axis].strictness;
          }
          if (total_shrink_weight <= 0.f) {
            return;
          }
          for (UIComponent *child : layout_children) {
            const Size &exp = child->desired[axis];
            if (exp.strictness == 1.f) {
              continue;
            }
            float portion_of_error =
                error * ((1.f - exp.strictness) / total_shrink_weight);
            float cur_size = child->computed[axis];
            child->computed[axis] =
                fmaxf(shrink_floor(child, axis), cur_size - portion_of_error);
            // NOTE: do NOT decay child->desired strictness here. desired is
            // persistent user intent and is not reset between passes, so
            // writing it back corrupts strictness every frame. The loop still
            // converges: error is recomputed each iteration.
          }
        };

    const auto scrolls_on = [this, &widget](Axis axis) {
      Entity &ent = to_ent(widget.id);
      if (!ent.has<HasScrollView>())
        return false;
      const HasScrollView &sv = ent.get<HasScrollView>();
      return axis == Axis::X ? sv.horizontal_enabled : sv.vertical_enabled;
    };

    // Resolve explicit gap for this widget
    float resolved_gap = 0.f;
    if (widget.desired_gap.value > 0.f) {
      resolved_gap = resolve_gap(widget.desired_gap, widget, main_axis(widget));
      widget.gap = resolved_gap;
    }

    const auto compute_error =
        [ACCEPTABLE_ERROR, &_total_child, &_max_child, &_solve_error_optional,
         &fix_violating_children, &widget, num_children, resolved_gap,
         &layout_children, &scrolls_on](Axis axis, bool is_main_axis) -> float {
      // Use content area (computed minus padding) as the available space
      // for children. Padding reserves visual inset space and should not
      // be available for child layout. This matches compute_rect_bounds
      // which offsets children by padding_left/top.
      float my_size =
          fmaxf(0.f, widget.computed[axis] - widget.computed_padd[axis]);
      // Subtract gap space from available area on main axis
      if (is_main_axis && resolved_gap > 0.f && num_children > 1) {
        my_size -= resolved_gap * static_cast<float>(num_children - 1);
        my_size = fmaxf(0.f, my_size);
      }
      // Main axis: children stack, so their sizes sum up.
      // Cross axis: children overlap, so only the largest matters.
      float all_children = is_main_axis ? _total_child(axis) : _max_child(axis);
      float error = all_children - my_size;
      log_trace("starting error {} {}", static_cast<int>(axis), error);

      // Only run error correction on the main axis. Cross-axis children
      // overlap so shrinking them to fit a "sum" budget is incorrect.
      if (!is_main_axis) {
        return error;
      }

      // Overflowing the axis it scrolls is what a scroll view is for, so
      // shrinking its children to fit the viewport just squashes the list.
      if (scrolls_on(axis)) {
        return error;
      }

      // Check if any children can actually be resized before looping
      bool has_resizable = false;
      for (UIComponent *child : layout_children) {
        if (child->desired[axis].strictness < 1.f) {
          has_resizable = true;
          break;
        }
      }

      if (has_resizable) {
        int i_x = 0;
        while (error > ACCEPTABLE_ERROR) {
          _solve_error_optional(axis, &error);
          i_x++;

          fix_violating_children(axis, error);
          all_children = _total_child(axis);
          error = all_children - my_size;
          if (i_x > 10) {
            log_trace("Hit {} iteration limit trying to solve violations {}",
                      static_cast<int>(axis), error);
            break;
          }
        }
      }
      return error;
    };

    // Main axis: Row→X, Column→Y. Cross axis uses max (overlap).
    float error_x = compute_error(Axis::X, is_rw);
    if (error_x < 0) {
      tax_refund(widget, Axis::X, error_x, layout_children);
    }

    float error_y = compute_error(Axis::Y, is_col);
    if (error_y < 0) {
      tax_refund(widget, Axis::Y, error_y, layout_children);
    }

    // Diagnostic: an Expand child collapses to 0 when this parent has no
    // definite size to distribute (Children/None) — a common "forgot to size
    // the container" mistake that was previously silent. Warn once per widget.
    for (UIComponent *child : layout_children) {
      for (Axis axis : {Axis::X, Axis::Y}) {
        if (child->desired[axis].dim != Dim::Expand)
          continue;
        if (child->computed[axis] > 1.f)
          continue;
        const Dim pdim = widget.desired[axis].dim;
        if (pdim != Dim::Children && pdim != Dim::None)
          continue;
        auto dbg = [this](EntityID id) -> std::string {
          Entity &e = this->to_ent(id);
          return e.has<UIComponentDebug>() ? e.get<UIComponentDebug>().name()
                                           : fmt::format("entity_{}", id);
        };
        warn_once(child->id,
                  "Expand child '{}' collapsed to 0: parent '{}' is {}-sized "
                  "so there is no free space to fill. Give the parent a "
                  "definite size (pixels/percent/expand) on that axis.",
                  dbg(child->id), dbg(widget.id),
                  pdim == Dim::Children ? "content" : "unset");
      }
    }

    // Apply min/max constraints after size computation and error distribution
    apply_size_constraints(widget);

    // Solve for children - apply constraints first, then recurse
    for (UIComponent *child : layout_children) {
      apply_size_constraints(*child);
      solve_violations(*child);
    }
    solve_absolute_children(absolute_children);
    // A child may only learn its final height down there, as wrapped text in
    // an expand column does. Content-sized parents have to hear about it.
    for (Axis axis : {Axis::X, Axis::Y})
      if (widget.desired[axis].dim == Dim::Children)
        widget.computed[axis] =
            compute_size_for_child_expectation(widget, axis);
    apply_size_constraints(widget);
  }

  // An absolutely-positioned element is skipped everywhere its size would feed
  // into its parent's, which used to mean its whole subtree was skipped by
  // solve_violations too. Expand is only ever resolved in there, so every
  // expand() under an absolutely-positioned element collapsed to 0.
  void solve_absolute_children(
      const SmallVector<UIComponent *, 16> &absolute_children) {
    for (UIComponent *child : absolute_children) {
      apply_size_constraints(*child);
      solve_violations(*child);
    }
  }

  void compute_relative_positions(UIComponent &widget) {
    if (widget.parent == -1) {
      // This already happens by default, but lets be explicit about it
      widget.computed_rel[Axis::X] = 0.f;
      widget.computed_rel[Axis::Y] = 0.f;
    }

    if (enable_grid_snapping && !widget.skip_grid_snap) {
      // Skip grid snapping for exact dimensions. When a developer
      // specifies pixels(150) they expect exactly 150px, and design_px(850)
      // is the same promise in design space -- snapping it to 852 is what
      // sent screens back to hand-written scale arithmetic. Only snap shares
      // of something (percents, screen_pct, expand, children), where grid
      // alignment improves consistency.
      // Expand fills what is left, so it may only round down; Children holds
      // its content, so it may only round up. Rounding either to nearest
      // breaks the very thing the dimension is for.
      if (!is_exact_size(widget.desired[Axis::X].dim)) {
        widget.computed[Axis::X] =
            snap_to_8pt_grid(widget.computed[Axis::X], Axis::X,
                             snap_dir_for(widget.desired[Axis::X].dim));
      }
      if (!is_exact_size(widget.desired[Axis::Y].dim)) {
        widget.computed[Axis::Y] =
            snap_to_8pt_grid(widget.computed[Axis::Y], Axis::Y,
                             snap_dir_for(widget.desired[Axis::Y].dim));
      }
    }

    // Content area for child layout: subtract padding from the full box.
    // Children are later offset by padding_left/top in compute_rect_bounds,
    // so the layout space available to children is the content area only.
    // Clamp to 0 to handle cases where padding exceeds the widget size.
    float container_w =
        fmaxf(0.f, widget.computed[Axis::X] - widget.computed_padd[Axis::X]);
    float container_h =
        fmaxf(0.f, widget.computed[Axis::Y] - widget.computed_padd[Axis::Y]);

    // Padding wider than the box leaves nowhere to put anything, and the clamp
    // above turns that into silence rather than a negative number. Nearly
    // always the same mistake: a fixed-pixel box whose padding is a theme size
    // that scales with the screen. Correct at 720p, inverted above it.
    //
    // Only worth saying when something has to be placed in that space. A
    // button's label is drawn, not laid out, so buttons routinely carry more
    // padding than height and are none the worse for it.
    const bool places_children =
        std::any_of(widget.children.begin(), widget.children.end(),
                    [this](EntityID cid) {
                      const UIComponent &c = cmp(cid);
                      return !c.absolute && !c.should_hide;
                    });
    for (Axis ax : {Axis::X, Axis::Y}) {
      if (!places_children || widget.computed[ax] <= 0.f ||
          widget.computed_padd[ax] <= widget.computed[ax])
        continue;
      Entity &pe = this->to_ent(widget.id);
      warn_once(widget.id,
                "'{}' has {:.0f}px of padding on {} but is only {:.0f}px "
                "there, so its content area is empty. A fixed-pixel size with "
                "theme padding does this above 720p; scale the size too.",
                pe.has<UIComponentDebug>()
                    ? pe.get<UIComponentDebug>().name()
                    : fmt::format("entity_{}", widget.id),
                widget.computed_padd[ax], ax == Axis::X ? "x" : "y",
                widget.computed[ax]);
    }

    // Wrap boundary = content area (children should wrap before exceeding it)
    float sx = container_w;
    float sy = container_h;

    // Grid snapping tolerance: when grid snapping is enabled, each child's
    // position is snapped to the grid, which can accumulate rounding errors
    // across multiple children. We use one grid unit as tolerance for the
    // actual wrap logic (prevents single-snap-induced wrapping), and a
    // larger accumulated tolerance for warning checks (proportional to
    // child count) for children()-sized containers.
    float grid_snap_tolerance_x = 0.f;
    float grid_snap_tolerance_y = 0.f;
    if (enable_grid_snapping) {
      constexpr float GST_GRID_UNIT_720P = 4.0f;
      // Use height-based grid unit for both axes (matching snap_to_8pt_grid).
      float grid_unit =
          GST_GRID_UNIT_720P * (fetch_screen_value_(Axis::Y) / 720.0f);
      grid_snap_tolerance_x = grid_unit;
      grid_snap_tolerance_y = grid_unit;
    }

    // Determine layout direction
    bool is_column =
        static_cast<bool>(widget.flex_direction & FlexDirection::Column);
    bool is_row = static_cast<bool>(widget.flex_direction & FlexDirection::Row);

    // Holding oversized children is a scroll view's job; skips the clamp below.
    bool is_scroll_view = to_ent(widget.id).has<HasScrollView>();

    // Count layout children and calculate total size along main axis
    size_t num_layout_children = 0;
    float total_main_size = 0.f;

    for (EntityID child_id : widget.children) {
      UIComponent &child = cmp(child_id);
      if (child.absolute || child.should_hide)
        continue;

      num_layout_children++;

      // Snapped, like the placement below: remaining_space is what FlexEnd
      // and Center offset by, so an under-count pushes the row off its end.
      float cx = snapped_extent(child, Axis::X) + child.computed_margin[Axis::X];
      float cy = snapped_extent(child, Axis::Y) + child.computed_margin[Axis::Y];

      if (is_column) {
        total_main_size += cy;
      } else if (is_row) {
        total_main_size += cx;
      }
    }

    // Calculate justify_content parameters
    float main_axis_size = is_column ? container_h : container_w;
    float cross_axis_size = is_column ? container_w : container_h;
    float remaining_space = main_axis_size - total_main_size;

    float start_offset = 0.f;
    float gap = 0.f;

    // Resolve explicit gap from desired_gap
    float explicit_gap = 0.f;
    if (widget.desired_gap.value > 0.f) {
      explicit_gap = resolve_gap(widget.desired_gap, widget, main_axis(widget));
      widget.gap = explicit_gap;
    }

    // Account for explicit gap in remaining space calculation
    float gap_total =
        (num_layout_children > 1)
            ? explicit_gap * static_cast<float>(num_layout_children - 1)
            : 0.f;
    remaining_space -= gap_total;
    if (remaining_space < 0.f)
      remaining_space = 0.f;

    if (remaining_space > 0.f && num_layout_children > 0) {
      switch (widget.justify_content) {
      case JustifyContent::FlexStart:
        break;
      case JustifyContent::FlexEnd:
        start_offset = remaining_space;
        break;
      case JustifyContent::Center:
        start_offset = remaining_space / 2.f;
        break;
      case JustifyContent::SpaceBetween:
        if (num_layout_children > 1) {
          gap = remaining_space / static_cast<float>(num_layout_children - 1);
        }
        break;
      case JustifyContent::SpaceAround:
        gap = remaining_space / static_cast<float>(num_layout_children);
        start_offset = gap / 2.f;
        break;
      }
    }

    // Add explicit gap on top of justify-content gap
    gap += explicit_gap;

    // Accumulated grid snap tolerance for warning checks:
    // Each child's position snap can introduce up to half a grid unit of
    // rounding error. For children()-sized containers, this accumulates
    // across all children, so we scale the warning tolerance accordingly.
    float accumulated_snap_tolerance_x = grid_snap_tolerance_x;
    float accumulated_snap_tolerance_y = grid_snap_tolerance_y;
    if (enable_grid_snapping && num_layout_children > 2) {
      if (widget.desired[Axis::X].dim == Dim::Children) {
        accumulated_snap_tolerance_x =
            std::max(grid_snap_tolerance_x,
                     num_layout_children * grid_snap_tolerance_x / 2.0f);
      }
      if (widget.desired[Axis::Y].dim == Dim::Children) {
        accumulated_snap_tolerance_y =
            std::max(grid_snap_tolerance_y,
                     num_layout_children * grid_snap_tolerance_y / 2.0f);
      }
    }

    const float row_baseline =
        is_row ? row_baseline_target(widget).value_or(0.f) : 0.f;

    // Position children
    float offx = is_row ? start_offset : 0.f;
    float offy = is_column ? start_offset : 0.f;
    float col_w = 0.f;
    float col_h = 0.f;

    const auto update_max_size = [&](float cx, float cy) {
      col_w = fmax(cx, col_w);
      col_h = fmax(cy, col_h);
    };

    // A reversed row places its flow children in reverse order; absolute
    // and hidden children position themselves and are unaffected by the
    // iteration order, and every size above was order-independent.
    const bool reverse_row = is_row && widget.flex_row_reversed;
    for (size_t ci = 0; ci < widget.children.size(); ci++) {
      const EntityID child_id =
          widget.children[reverse_row ? widget.children.size() - 1 - ci
                                      : ci];
      UIComponent &child = cmp(child_id);

      // Dont worry about any children that are absolutely positioned
      if (child.absolute) {
        // A button's absolute children measure from its box, not inside
        // its padding. Both resolves below must use this pair.
        const float absolute_w = widget.absolute_children_use_box
                                     ? widget.computed[Axis::X]
                                     : container_w;
        const float absolute_h = widget.absolute_children_use_box
                                     ? widget.computed[Axis::Y]
                                     : container_h;
        resolve_absolute_rel(child, absolute_w, absolute_h);
        compute_relative_positions(child);
        // Again, now that the child's size is really final. A wrapped
        // children()-sized box only learns its height while its own children
        // are being placed, and grid snapping rounds it in the same pass, so
        // a centered or trailing panel positioned from the earlier size ends
        // up off by half of whatever it grew. Descendants are still relative
        // to the child here -- compute_rect_bounds adds the parent offset
        // later -- so moving the child now moves the whole subtree with it.
        resolve_absolute_rel(child, absolute_w, absolute_h);
        continue;
      }

      // Ignore anything that should be hidden
      if (child.should_hide) {
        compute_relative_positions(child);
        continue;
      }

      float cx = snapped_extent(child, Axis::X) + child.computed_margin[Axis::X];
      float cy = snapped_extent(child, Axis::Y) + child.computed_margin[Axis::Y];

      bool will_hit_max_x = cx + offx > sx;
      bool will_hit_max_y = cy + offy > sy;

      bool no_flex = child.flex_direction == FlexDirection::None;
      // We cant flex and are going over the limit; every child past the edge
      // lands on the same spot, so an overflowing list collapses into a stack.
      if (no_flex && !is_scroll_view && (will_hit_max_x || will_hit_max_y)) {
        child.computed_rel[Axis::X] = sx;
        child.computed_rel[Axis::Y] = sy;
        continue;
      }

      // Helper to get child debug name
      auto get_child_debug_name = [this, child_id]() -> std::string {
        Entity &ent = this->to_ent(child_id);
        if (ent.has<UIComponentDebug>()) {
          return ent.get<UIComponentDebug>().name();
        }
        return fmt::format("entity_{}", child_id);
      };

      // Helper to get parent debug name
      auto get_parent_debug_name = [this, &widget]() -> std::string {
        Entity &ent = this->to_ent(widget.id);
        if (ent.has<UIComponentDebug>()) {
          return ent.get<UIComponentDebug>().name();
        }
        return fmt::format("entity_{}", widget.id);
      };

      // Wrap detection: use one-grid-unit tolerance to prevent wrapping
      // caused by grid snapping rounding errors (e.g., 3 buttons that fit
      // mathematically but wrap due to accumulated position snapping)
      bool will_wrap_column =
          is_column && cy + offy > sy + grid_snap_tolerance_y;
      bool will_wrap_row = is_row && cx + offx > sx + grid_snap_tolerance_x;

      // Warning checks use accumulated tolerance (scaled by child count
      // for children()-sized containers) to avoid false positives from
      // accumulated grid snapping across many children
      constexpr float BASE_WRAP_TOLERANCE = 4.0f;
      bool should_warn_wrap_column =
          is_column &&
          (cy + offy > sy + accumulated_snap_tolerance_y + BASE_WRAP_TOLERANCE);
      bool should_warn_wrap_row =
          is_row &&
          (cx + offx > sx + accumulated_snap_tolerance_x + BASE_WRAP_TOLERANCE);
      if ((should_warn_wrap_column || should_warn_wrap_row) &&
          !is_scroll_view) {
        bool should_warn = false;
        std::string warn_reason;

        // Condition 1: Parent has NoWrap set but would overflow
        if (widget.flex_wrap == FlexWrap::NoWrap) {
          should_warn = true;
          warn_reason = "NoWrap set but would overflow";
        }
        // Condition 1 also covers a child whose direction matches its parent's,
        // even though it does not look like it: the PARENT's flex_wrap decides
        // whether a child wraps, so there is nothing to check on the child.
        // Condition 4: Debug flag enabled
        else if (child.debug_wrap) {
          should_warn = true;
          warn_reason = "debug_wrap enabled";
        }

        if (should_warn) {
          // Record before warn_once, and every pass. The memo is there to
          // keep one mistake from printing thousands of lines; letting it
          // gate the record too would paint the stripe for one frame and
          // then hide a layout that is still wrong.
          child.layout_violation.wrap = true;
          warn_once_parts(((std::uint64_t)child.id, (std::uint64_t)widget.id,
                           std::string_view(warn_reason)),
                    "Layout wrap: '{}' in parent '{}' - {} "
                    "(child_size={:.1f}, "
                    "offset={:.1f}, container={:.1f})",
                    get_child_debug_name(), get_parent_debug_name(),
                    warn_reason, will_wrap_column ? cy : cx,
                    will_wrap_column ? offy : offx,
                    will_wrap_column ? sy : sx);
        }
      }

      // If parent has NoWrap set, skip the wrap entirely
      if (widget.flex_wrap == FlexWrap::NoWrap) {
        // Don't wrap - items will overflow/clip
      } else {
        // Execute wrap logic
        if (will_wrap_column) {
          offy = 0;
          offx += col_w;
          col_w = cx;
        }

        if (will_wrap_row) {
          offx = 0;
          offy += col_h;
          col_h = cy;
        }
      }

      // Calculate cross-axis offset (self_align overrides parent's align_items)
      float cross_offset = 0.f;
      float child_cross = is_column ? cx : cy;
      float cross_remaining = cross_axis_size - child_cross;

      // Negative is allowed on purpose. A child bigger than the cross axis
      // still has an alignment: centring it overflows both edges evenly, which
      // is what CSS does and what the caller asked for. Gating on > 0 dropped
      // back to FlexStart instead, so the overflow went entirely out one side
      // and the widget sat off-centre by half its excess.
      if (is_row && wants_baseline(widget, child)) {
        cross_offset = row_baseline - child.computed_margin[Axis::top] -
                       baseline_offset(child).value_or(0.f);
      } else if (cross_remaining != 0.f) {
        // Use child's self_align if set, otherwise fall back to parent's
        // align_items
        if (child.self_align != SelfAlign::Auto) {
          switch (child.self_align) {
          case SelfAlign::Auto:
            // Shouldn't reach here, but treat as FlexStart
            break;
          case SelfAlign::FlexStart:
            break;
          case SelfAlign::FlexEnd:
            cross_offset = cross_remaining;
            break;
          case SelfAlign::Center:
            cross_offset = cross_remaining / 2.f;
            break;
          case SelfAlign::Baseline:
            break;
          }
        } else {
          // Use parent's align_items
          switch (widget.align_items) {
          case AlignItems::FlexStart:
            break;
          case AlignItems::FlexEnd:
            cross_offset = cross_remaining;
            break;
          case AlignItems::Center:
            cross_offset = cross_remaining / 2.f;
            break;
          case AlignItems::Stretch:
            // Stretch is handled in size calculation, not positioning
            break;
          case AlignItems::Baseline:
            break;
          }
        }
      }

      // Apply positions
      float final_x = is_column ? (offx + cross_offset) : offx;
      float final_y = is_column ? offy : (offy + cross_offset);

      if (enable_grid_snapping && !widget.skip_grid_snap && !child.skip_grid_snap) {
        child.computed_rel[Axis::X] =
            placed_exactly(child, Axis::X)
                ? final_x
                : snap_to_8pt_grid(final_x, Axis::X);
        child.computed_rel[Axis::Y] =
            placed_exactly(child, Axis::Y)
                ? final_y
                : snap_to_8pt_grid(final_y, Axis::Y);
      } else {
        child.computed_rel[Axis::X] = final_x;
        child.computed_rel[Axis::Y] = final_y;
      }

      // Condition 3: Check if child overflows parent bounds after positioning
      // Skip warning for scroll containers - overflow is expected behavior
      // Use accumulated tolerance to handle grid snapping rounding errors
      // Base tolerance of 2px catches floating-point rounding from
      // screen_pct and percentage calculations while still flagging real
      // issues. For wrapping layouts, skip the wrap-direction axis: wrapped
      // children legitimately exceed the single-column/row content area.
      constexpr float BASE_OVERFLOW_TOLERANCE = 4.0f;
      float child_end_x = child.computed_rel[Axis::X] + cx;
      float child_end_y = child.computed_rel[Axis::Y] + cy;
      bool wraps = widget.flex_wrap == FlexWrap::Wrap;
      // Column wraps horizontally → X overflow from wrapping is expected
      // Row wraps vertically → Y overflow from wrapping is expected
      bool suppress_x = wraps && is_column;
      bool suppress_y = wraps && is_row;
      // A percent(1.0f) child plus margin overflows by exactly its margin under
      // the content-box model, so flagging that reports a documented idiom the
      // caller cannot act on. Trade-off: real overflow smaller than the child's
      // margin is missed, same spirit as BASE_OVERFLOW_TOLERANCE.
      float margin_x = child.computed_margin[Axis::X];
      float margin_y = child.computed_margin[Axis::Y];
      bool overflows_x =
          !suppress_x && child_end_x > sx + margin_x +
                                           accumulated_snap_tolerance_x +
                                           BASE_OVERFLOW_TOLERANCE;
      bool overflows_y =
          !suppress_y && child_end_y > sy + margin_y +
                                           accumulated_snap_tolerance_y +
                                           BASE_OVERFLOW_TOLERANCE;
      if ((overflows_x || overflows_y) && !is_scroll_view) {
        // How far past the parent's content box the child actually runs,
        // without the tolerance that decided whether to mention it. The
        // tolerance is about not crying wolf over grid snapping; the stripe
        // has to cover the pixels that are really outside, so it uses the
        // plain geometry the warning prints. Recorded before warn_once for
        // the same reason the wrap above is.
        child.layout_violation.overflow = true;
        if (overflows_x)
          child.layout_violation.past_right = child_end_x - sx;
        if (overflows_y)
          child.layout_violation.past_bottom = child_end_y - sy;
        warn_once_parts(((std::uint64_t)child.id, (std::uint64_t)widget.id),
                  "Layout overflow: '{}' extends outside parent '{}' bounds "
                  "(child_rel=[{:.1f},{:.1f}], child_size=[{:.1f},{:.1f}], "
                  "child_end=[{:.1f},{:.1f}], parent_size=[{:.1f},{:.1f}], "
                  "gap={:.1f}, start_offset={:.1f})",
                  get_child_debug_name(), get_parent_debug_name(),
                  child.computed_rel[Axis::X], child.computed_rel[Axis::Y], cx,
                  cy, child_end_x, child_end_y, sx, sy, gap, start_offset);
      }

      // Setup for next child placement (include gap for justify)
      if (is_column) {
        float next_y = offy + cy + gap;
        // Snapping the running total keeps rows evenly spaced when their own
        // size is off-grid. Dropping it honours each pixel size exactly and
        // makes the spacing alternate instead, which reads as banding.
        if (enable_grid_snapping && !widget.skip_grid_snap &&
            !child.skip_grid_snap && !placed_exactly(child, Axis::Y)) {
          next_y = snap_to_8pt_grid(next_y, Axis::Y);
        }
        offy = next_y;
      }
      if (is_row) {
        float next_x = offx + cx + gap;
        // See above: uniform spacing beats honouring each size exactly.
        if (enable_grid_snapping && !widget.skip_grid_snap &&
            !child.skip_grid_snap && !placed_exactly(child, Axis::X)) {
          next_x = snap_to_8pt_grid(next_x, Axis::X);
        }
        offx = next_x;
      }

      update_max_size(cx, cy);
      compute_relative_positions(child);
    }

    // Fix for wrapped containers with children() sizing:
    // If this widget was sized by children() and wrapping occurred,
    // update the computed size to reflect the actual wrapped dimensions.
    // After positioning, offy + col_h represents the total wrapped height,
    // and offx + col_w represents the total wrapped width.
    // Add padding back since computed[axis] is the full box (content +
    // padding).
    if (widget.desired[Axis::Y].dim == Dim::Children && is_row) {
      float wrapped_height = offy + col_h + widget.computed_padd[Axis::Y];
      if (wrapped_height > widget.computed[Axis::Y]) {
        widget.computed[Axis::Y] = wrapped_height;
      }
    }
    if (widget.desired[Axis::X].dim == Dim::Children && is_column) {
      float wrapped_width = offx + col_w + widget.computed_padd[Axis::X];
      if (wrapped_width > widget.computed[Axis::X]) {
        widget.computed[Axis::X] = wrapped_width;
      }
    }
  }

  void compute_rect_bounds(UIComponent &widget) {
    // log_trace("computing rect bounds for {}", widget);

    Vector2Type offset = Vector2Type{0.f, 0.f};
    if (widget.parent != -1) {
      UIComponent &parent = cmp(widget.parent);
      // Include parent's position, margin, AND padding to position child
      // within parent's content area (after padding)
      const bool from_box =
          widget.absolute && parent.absolute_children_use_box;
      offset = Vector2Type{
          parent.computed_rel[Axis::X] + parent.computed_margin[Axis::left] +
              (from_box ? 0.f : parent.computed_padd[Axis::left]),
          parent.computed_rel[Axis::Y] + parent.computed_margin[Axis::top] +
              (from_box ? 0.f : parent.computed_padd[Axis::top]),
      };
      widget.computed_rel[Axis::X] += offset.x;
      widget.computed_rel[Axis::Y] += offset.y;
    }

    // Note: Widget's own padding affects its children, not its own position.
    // The padding is included in the offset calculation above when children
    // compute their bounds.

    for (EntityID child : widget.children) {
      compute_rect_bounds(cmp(child));
    }
  }

  void reset_computed_values(UIComponent &widget) {
    widget.reset_computed_values();
    for (EntityID child : widget.children) {
      reset_computed_values(cmp(child));
    }
  }

  void reset_and_calculate_standalone(UIComponent &widget) {
    widget.reset_computed_values();
    calculate_standalone_values(widget);

    for (EntityID child_id : widget.children) {
      reset_and_calculate_standalone(cmp(child_id));
    }
  }

  static void autolayout(UIComponent &widget,
                         const window_manager::Resolution resolution,
                         const std::vector<Entity *> &map,
                         bool enable_grid_snapping = false,
                         float ui_scale = 1.0f, float text_inset_x = 0.f,
                         float text_scale = 1.0f) {
    AutoLayout al(resolution, map);
    al.set_grid_snapping(enable_grid_snapping);
    al.ui_scale = ui_scale;
    al.text_scale = text_scale;
    al.text_inset_x = text_inset_x;
    al.build_cmp_cache();
    al.prune_stale_children(widget);

    al.reset_and_calculate_standalone(widget);
    al.calculate_those_with_parents(widget);
    al.calculate_those_with_children(widget);
    al.solve_violations(widget);
    al.compute_relative_positions(widget);
    al.compute_rect_bounds(widget);
  }

  // Re-lay out one widget and its descendants against the parent's current
  // computed size. Only valid for absolute-position widgets: their size
  // cannot change ancestors or siblings, so the rest of the tree keeps its
  // computed values.
  static void autolayout_subtree(UIComponent &widget,
                                 const window_manager::Resolution resolution,
                                 const std::vector<Entity *> &map,
                                 bool enable_grid_snapping = false,
                                 float ui_scale = 1.0f, float text_inset_x = 0.f,
                                 float text_scale = 1.0f) {
    AutoLayout al(resolution, map);
    al.set_grid_snapping(enable_grid_snapping);
    al.ui_scale = ui_scale;
    al.text_scale = text_scale;
    al.text_inset_x = text_inset_x;
    al.build_cmp_cache();
    al.prune_stale_children(widget);

    if (widget.parent != -1) {
      for (Axis axis : {Axis::X, Axis::Y})
        if (widget.desired[axis].dim == Dim::Percent ||
            widget.desired[axis].dim == Dim::Expand)
          widget.computed[axis] =
              al.compute_size_for_parent_expectation(widget, axis);
    }
    al.reset_and_calculate_standalone(widget);
    al.calculate_those_with_parents(widget);
    al.calculate_those_with_children(widget);
    al.solve_violations(widget);
    const auto place_self = [&] {
      if (widget.absolute && widget.parent != -1) {
        UIComponent &parent = al.cmp(widget.parent);
        al.resolve_absolute_rel(
            widget,
            parent.absolute_children_use_box
                ? parent.computed[Axis::X]
                : fmaxf(0.f, parent.computed[Axis::X] -
                                  parent.computed_padd[Axis::X]),
            parent.absolute_children_use_box
                ? parent.computed[Axis::Y]
                : fmaxf(0.f, parent.computed[Axis::Y] -
                                  parent.computed_padd[Axis::Y]));
      } else if (widget.absolute) {
        widget.computed_rel[Axis::X] = widget.absolute_pos_x;
        widget.computed_rel[Axis::Y] = widget.absolute_pos_y;
      }
    };
    place_self();
    al.compute_relative_positions(widget);
    // Same second resolve as the full pass: wrapping and snapping finish
    // inside compute_relative_positions, and a parentless widget also has
    // its position zeroed in there, which quietly dropped the offset of a
    // rootless absolute subtree.
    place_self();
    al.compute_rect_bounds(widget);
  }

  static Entity &to_ent_static(EntityID id) {
    return ui::UICollectionHolder::getEntityForIDEnforce(id);
  }

  static UIComponent &to_cmp_static(EntityID id) {
    return to_ent_static(id).get<UIComponent>();
  }
};

} // namespace ui

} // namespace afterhours
