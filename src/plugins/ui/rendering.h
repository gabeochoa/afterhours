#pragma once

#include <set>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "../../drawing_helpers.h"
#include "../../ecs.h"
#include "../../font_helper.h"
#include "../../logging.h"
#include "inline_objects.h"
#include "text_effects.h"
#include "text_selection.h"
#include "text_stroke.h"
#include "text_units.h"
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "../e2e_testing/test_input.h"
#include "../e2e_testing/visible_text.h"
#include "selectable_text.h"
#include "text_measure.h"
#endif
#include "../../memory/arena.h"
#include "../input_system.h"
#include "../texture_manager.h"
#include "components.h"
#include "context.h"
#include "fmt/format.h"
#include "render_primitives.h"
#include "systems.h"
#include "theme.h"

namespace afterhours {

namespace ui {


namespace detail {

static inline RectangleType snap_origin(RectangleType rect,
                                        ScalingMode mode, float ui_scale) {
  const float scale = mode == ScalingMode::Adaptive ? ui_scale : 1.0f;
  if (scale <= 0.f)
    return rect;
  rect.x = std::round(rect.x * scale) / scale;
  rect.y = std::round(rect.y * scale) / scale;
  return rect;
}

static inline RectangleType apply_text_offset(RectangleType rect,
                                              TextAlignment alignment,
                                              float dx, float dy) {
  rect.y += dy;
  if (alignment == TextAlignment::Right) {
    rect.width = std::max(0.f, rect.width + dx);
  } else if (alignment == TextAlignment::Center) {
    rect.x += dx;
  } else {
    rect.x += dx;
    rect.width = std::max(0.f, rect.width - dx);
  }
  return rect;
}

static inline float compute_effective_opacity(const Entity &entity);

static inline const Theme &theme_for(const Entity &entity,
                                     const Theme &fallback) {
  return entity.has<HasThemeSnapshot>()
             ? entity.get<HasThemeSnapshot>().theme
             : fallback;
}

static inline Color resolve_image_tint(const Entity &entity, float opacity) {
  const Color tint = entity.has<HasImageTint>()
                         ? entity.get<HasImageTint>().color
                         : Color{255, 255, 255, 255};
  return colors::opacity_pct(tint, opacity);
}

// Dotted and mixed-side borders use the per-side renderer below.
static inline std::optional<std::pair<BorderEdge, BorderSide>> border_stroke(
    const Border &border, float roundness, std::bitset<4> corners) {
  if (border.is_uniform() && border.top.style == BorderStyle::Solid)
    return std::pair{BorderEdge::All, border.top};
  if (roundness <= 0.f || corners.none()) return {};
  std::optional<std::pair<BorderEdge, BorderSide>> edge;
  const std::array sides{border.top, border.right, border.bottom, border.left};
  for (size_t i = 0; i < sides.size(); ++i) {
    if (!sides[i].has_border()) continue;
    if (edge || sides[i].style != BorderStyle::Solid) return {};
    edge.emplace(static_cast<BorderEdge>(i), sides[i]);
  }
  return edge;
}

static inline RectangleType fill_rect_for(const Entity &entity,
                                          const RectangleType &draw_rect) {
  if (!entity.has<HasColor>())
    return draw_rect;
  const auto &inset = entity.get<HasColor>().bg_inset;
  if (!inset.has_value())
    return draw_rect;
  const float w = std::max(0.f, draw_rect.width - 2.f * inset->x);
  const float h = std::max(0.f, draw_rect.height - 2.f * inset->y);
  return {draw_rect.x + inset->x, draw_rect.y + inset->y, w, h};
}

// The gradient a widget paints this frame, hover and opacity already in it,
// resolved once so the two renderers can't disagree about either. Hover
// follows the flat fill's rules exactly: Split highlighting only, because
// in FollowsMostRecentInput the ring is the only highlight, and
// skip_hover_override turns it off. An explicit hover colour is a background
// override, so it replaces the stops outright the way it replaces a flat
// fill; without one, every stop takes the flat fill's own tint, which keeps
// the gradient a gradient. Nothing paints when every stop ended up
// transparent, as with a transparent flat fill.
template <typename InputAction>
static inline std::optional<GradientFill>
gradient_fill_for(const UIContext<InputAction> &context, const Entity &entity,
                  float effective_opacity) {
  if (!entity.has<HasGradient>())
    return {};
  GradientFill fill = entity.get<HasGradient>();
  // A gradient used to ignore disabled outright, so a disabled primary
  // button with a gradient was the brightest thing on the card.
  if (entity.has<IsDisabled>()) {
    const Theme &theme = theme_for(entity, context.theme);
    fill.from = theme.disabled_variant(fill.from);
    fill.to = theme.disabled_variant(fill.to);
    for (auto &stop : fill.inner_stops)
      stop.color = theme.disabled_variant(stop.color);
    if (effective_opacity < 1.0f) {
      fill.from = colors::opacity_pct(fill.from, effective_opacity);
      fill.to = colors::opacity_pct(fill.to, effective_opacity);
      for (auto &stop : fill.inner_stops)
        stop.color = colors::opacity_pct(stop.color, effective_opacity);
    }
    return fill.any_visible_stop() ? std::optional<GradientFill>(fill)
                                   : std::nullopt;
  }
  const bool skip_hover = entity.has<HasColor>() &&
                          entity.get<HasColor>().skip_hover_override;
  if (context.theme.highlight_mode == HighlightMode::Split &&
      context.is_hot(entity.id) && !skip_hover) {
    const std::optional<Color> hover_color =
        entity.has<HasColor>() ? entity.get<HasColor>().hover_color
                               : std::nullopt;
    if (hover_color) {
      fill.from = fill.to = *hover_color;
      fill.inner_stops.clear();
    } else {
      fill.from = colors::hover_variant(fill.from);
      fill.to = colors::hover_variant(fill.to);
      for (auto &stop : fill.inner_stops)
        stop.color = colors::hover_variant(stop.color);
    }
  }
  if (effective_opacity < 1.0f) {
    fill.from = colors::opacity_pct(fill.from, effective_opacity);
    fill.to = colors::opacity_pct(fill.to, effective_opacity);
    for (auto &stop : fill.inner_stops)
      stop.color = colors::opacity_pct(stop.color, effective_opacity);
  }
  if (!fill.any_visible_stop())
    return {};
  return fill;
}

// Every visible line on a widget, in the order it was given them. Callers
// only choose the sink, so opacity and the alpha/thickness gate can't drift
// between the renderers.
template <typename Fn>
void for_each_line(const Entity &entity, const RectangleType &draw_rect,
                   float effective_opacity, Fn &&fn) {
  if (!entity.has<HasLine>())
    return;
  for (const LineStroke &line : entity.get<HasLine>().lines) {
    Color color = line.color;
    if (effective_opacity < 1.0f)
      color = colors::opacity_pct(color, effective_opacity);
    if (color.a > 0 && line.thickness > 0.f)
      fn(line_point(draw_rect, line.from), line_point(draw_rect, line.to),
         line.thickness, color);
  }
}

static inline bool is_hidden_for_render(const Entity &entity) {
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<ShouldHide>()) return true;
    if (!current->has<UIComponent>()) return false;
    const auto &cmp = current->get<UIComponent>();
    if (cmp.should_hide) return true;
    if (cmp.parent < 0 || cmp.parent == current->id) return false;
    auto parent = UICollectionHolder::getEntityForID(cmp.parent);
    if (!parent) return false;
    current = &parent.asE();
  }
  return false;
}

template <typename Draw>
void draw_drag_preview(Entity &overlay, Draw draw) {
  auto source = UICollectionHolder::getEntityForID(overlay.get<HasDragPreview>().source);
  if (!source || !source.asE().has<UIComponent>()) return;
  auto &root = source.asE().get<UIComponent>();
  const auto from = root.rect();
  const auto to = overlay.get<UIComponent>().rect();
  const Vector2Type offset{to.x - from.x, to.y - from.y};
  const EntityID parent = root.parent;
  const bool had_opacity = source.asE().has<HasOpacity>();
  const float original_opacity = had_opacity ? source.asE().get<HasOpacity>().value : 1.f;
  const float opacity = compute_effective_opacity(source.asE());
  source.asE().addComponentIfMissing<HasOpacity>().value = opacity;
  root.parent = -1;
  const auto visit = [&](auto &&self, Entity &entity, bool first) -> void {
    auto &cmp = entity.get<UIComponent>();
    if (entity.has<ShouldHide>() || (!first && cmp.should_hide)) return;
    const auto position = cmp.computed_rel;
    const bool hidden = cmp.should_hide;
    cmp.should_hide = false;
    cmp.computed_rel[Axis::X] += offset.x;
    cmp.computed_rel[Axis::Y] += offset.y;
    draw(entity);
    for (auto id : cmp.children) {
      auto child = UICollectionHolder::getEntityForID(id);
      if (child && child.asE().has<UIComponent>()) self(self, child.asE(), false);
    }
    cmp.computed_rel = position;
    cmp.should_hide = hidden;
  };
  visit(visit, source.asE(), true);
  root.parent = parent;
  if (had_opacity) source.asE().get<HasOpacity>().value = original_opacity;
  else source.asE().removeComponent<HasOpacity>();
}

static inline float compute_effective_opacity(const Entity &entity) {
  float result = 1.0f;
  EntityID current_id = entity.id;
  int guard = 0;
  while (current_id >= 0 && guard < 64) {
    OptEntity opt_cur = UICollectionHolder::getEntityForID(current_id);
    if (!opt_cur.valid())
      break;
    const Entity &cur = opt_cur.asE();
    if (cur.has<HasOpacity>()) {
      result *= std::clamp(cur.get<HasOpacity>().value, 0.0f, 1.0f);
    }
    if (!cur.has<UIComponent>())
      break;
    EntityID pid = cur.get<UIComponent>().parent;
    if (pid < 0 || pid == current_id)
      break;
    current_id = pid;
    ++guard;
  }
  return std::clamp(result, 0.0f, 1.0f);
}

// Find the nearest ancestor with HasScrollView or HasClipChildren
// Returns invalid OptEntity if no clipping ancestor exists
static inline OptEntity find_clip_ancestor(const Entity &entity) {
  if (!entity.has<UIComponent>())
    return {};

  const UIComponent &cmp = entity.get<UIComponent>();
  EntityID pid = cmp.parent;

  int guard = 0;
  while (pid >= 0 && guard < 64) {
    OptEntity opt_parent = UICollectionHolder::getEntityForID(pid);
    if (!opt_parent.valid()) {
      break;
    }
    Entity &parent = opt_parent.asE();

    if (parent.has_any<HasScrollView, HasClipChildren>()) {
      return opt_parent;
    }
    if (!parent.has<UIComponent>())
      break;
    pid = parent.get<UIComponent>().parent;
    ++guard;
  }
  return {};
}

// Legacy alias for backwards compatibility
static inline OptEntity find_scroll_view_ancestor(const Entity &entity) {
  return find_clip_ancestor(entity);
}

// compute_intersected_clip_rect moved to systems.h (detail namespace) so both
// the render scissor here and hit-testing in HandleClicks share one definition.

// Get scroll offset from ancestor scroll view, returns {0,0} if none
static inline Vector2Type get_scroll_offset(const Entity &entity) {
  OptEntity scroll_ancestor = find_scroll_view_ancestor(entity);
  if (scroll_ancestor.valid() && scroll_ancestor->has<HasScrollView>()) {
    return scroll_ancestor->get<HasScrollView>().scroll_offset;
  }
  return {0.0f, 0.0f};
}

// Get the scissor rect from a scroll view ancestor (viewport bounds)
static inline RectangleType get_scroll_scissor_rect(const Entity &entity) {
  OptEntity scroll_ancestor = find_scroll_view_ancestor(entity);
  if (scroll_ancestor.valid() && scroll_ancestor->has<UIComponent>()) {
    return scroll_ancestor->get<UIComponent>().rect();
  }
  return {0, 0, 0, 0};
}

// Content size for a scroll view: sum of its children, not their screen span.
static inline void update_scroll_view_content_size(Entity &entity) {
  if (!entity.has<HasScrollView>() || !entity.has<UIComponent>()) return;
  auto &scroll = entity.get<HasScrollView>();
  const auto &cmp = entity.get<UIComponent>();
  scroll.content_size = measure_scroll_content(cmp, scroll);
  scroll.clamp_scroll();
}

// Everything the focus ring needs, resolved in one place. Both renderers ask
// this and differ only in how they submit the rects.
struct FocusRing {
  RectangleType rect;      // the innermost ring rect; thickness grows outward
  Color color;             // Theme::Usage::Focus
  Color contrast;          // hairline edge drawn just outside AND just inside
  float thickness = 0.f;
  float roundness = 0.f;
  int segments = 8;
  std::bitset<4> corners;
  bool contrast_edges = true;

  // Outward expansion `t` of the main ring.
  // TODO: downstream apps keep re-implementing this (puzzle has
  // rect::Rect::expand/pad). A rect expander belongs in the library so nobody
  // writes a fifth one.
  [[nodiscard]] RectangleType expanded(float t) const {
    return {rect.x - t, rect.y - t, rect.width + t * 2.f,
            rect.height + t * 2.f};
  }
  // The contrast edges: one ring outside the whole stack, one inside it. The
  // inner one is what makes the ring survive on a widget whose fill is the
  // same colour as the ring (a selected/active item).
  [[nodiscard]] RectangleType outer_contrast() const {
    return expanded(thickness);
  }
  [[nodiscard]] RectangleType inner_contrast() const { return expanded(-1.f); }

  // roundness is a FRACTION of the shorter side, so reusing it on an expanded
  // rect grows the radius with the rect and the outer rings bow away from the
  // inner ones -- the bracket marks hanging off each corner. Offsetting a
  // rounded rect outward by t keeps concentric corners only if the radius grows
  // by exactly t, so convert back to the fraction that yields r0 + t here.
  [[nodiscard]] float roundness_at(float t) const {
    const RectangleType r = expanded(t);
    const float shorter = std::min(r.width, r.height);
    if (shorter <= 0.f)
      return 0.f;
    const float r0 = roundness * 0.5f * std::min(rect.width, rect.height);
    return std::clamp(2.f * std::max(0.f, r0 + t) / shorter, 0.f, 1.f);
  }
};

template <typename InputAction>
static inline std::optional<FocusRing>
focus_ring_for(const UIContext<InputAction> &context, const Entity &entity,
               const UIComponent &cmp) {
  if (context.visual_focus_id != entity.id)
    return {};

  // thickness 0 means "no ring". It has to be checked before anything is
  // emitted: the contrast edges are not gated on it, so an app that set 0 to
  // opt out still got lines painted into its widgets.
  FocusRing ring;
  ring.thickness =
      cmp.focus_ring_thickness.value_or(context.theme.focus_ring_thickness);
  if (ring.thickness <= 0.f)
    return {};

  const float ring_offset =
      cmp.focus_ring_offset.value_or(context.theme.focus_ring_offset);
  ring.rect = detail::snap_origin(cmp.focus_rect(ring_offset),
                                   cmp.resolved_scaling_mode,
                                   context.theme.ui_scale);
  if (entity.has<HasUIModifiers>())
    ring.rect = entity.get<HasUIModifiers>().apply_modifier(ring.rect);
  ring.rect = detail::apply_ancestor_transform(entity, ring.rect);

  // No HasRoundedCorners means square, the same reading the fill uses. Falling
  // back to the theme here instead drew a rounded ring inside a square border
  // on anything that called disable_rounded_corners().
  const bool custom = entity.has<HasRoundedCorners>();
  ring.corners = custom ? entity.get<HasRoundedCorners>().rounded_corners
                        : std::bitset<4>().reset();
  if (custom) {
    const auto &corners = entity.get<HasRoundedCorners>();
    const auto rect = cmp.rect();
    const float radius = resolve_roundness(corners.radius_px, corners.roundness, rect) *
                         std::min(rect.width, rect.height) * .5f;
    const float inset = std::min(ring_offset,
                                std::max(0.f, (std::min(rect.width, rect.height) - 1.f) * .5f));
    const float scale = entity.has<HasUIModifiers>() ? entity.get<HasUIModifiers>().scale : 1.f;
    const float shorter = std::min(ring.rect.width, ring.rect.height);
    ring.roundness = shorter > 0.f ? std::clamp(2.f * std::max(0.f, radius - inset) * scale / shorter, 0.f, 1.f) : 0.f;
  }
  ring.segments =
      custom ? entity.get<HasRoundedCorners>().segments : context.theme.segments;

  ring.contrast_edges = context.theme.focus_ring_contrast;
  ring.color = context.theme.from_usage(Theme::Usage::Focus);
  const float lum = colors::luminance(ring.color);
  ring.contrast = lum > 0.5f ? Color{0, 0, 0, 180} : Color{255, 255, 255, 180};
  const float opacity = compute_effective_opacity(entity);
  if (opacity < 1.0f) {
    ring.color = colors::opacity_pct(ring.color, opacity);
    ring.contrast = colors::opacity_pct(ring.contrast, opacity);
  }
  return ring;
}

struct FocusPaint {
  FocusRing ring;
  EntityID entity_id;
  size_t after_command;
  int layer;
  float rotation;
  Vector2Type rotation_pivot{0.f, 0.f};
  std::optional<RectangleType> clip;
};

template <typename InputAction>
std::optional<FocusPaint> prepare_focus_paint(const UIContext<InputAction> &context) {
  auto opt = UICollectionHolder::getEntityForID(context.visual_focus_id);
  if (!opt.valid() || !opt->template has<UIComponent>()) return {};
  const Entity &entity = opt.asE();
  const auto &cmp = entity.get<UIComponent>();
  if (is_hidden_for_render(entity)) return {};
  auto ring = detail::focus_ring_for(context, entity, cmp);
  if (!ring) return {};
  std::set<EntityID> descendants{entity.id};
  std::vector<EntityID> pending{entity.id};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    auto child = UICollectionHolder::getEntityForID(id);
    if (!child.valid() || !child->template has<UIComponent>()) continue;
    for (auto next : child->template get<UIComponent>().children)
      if (descendants.insert(next).second) pending.push_back(next);
  }
  for (size_t i = context.render_cmds.size(); i > 0; --i) {
    const auto &cmd = context.render_cmds[i - 1];
    if (!descendants.contains(cmd.id)) continue;
    const auto [has_clip, clip] =
        compute_intersected_clip_rect(entity, /*include_self=*/false);
    RectangleType widget = cmp.rect();
    Vector2Type pivot;
    if (entity.has<HasUIModifiers>()) {
      const auto &mods = entity.get<HasUIModifiers>();
      widget = detail::apply_ancestor_transform(entity, mods.apply_modifier(widget));
      pivot = mods.rotation_center(widget);
    } else {
      widget = detail::apply_ancestor_transform(entity, widget);
      pivot = {widget.x + widget.width * .5f, widget.y + widget.height * .5f};
    }
    RectangleType base = cmp.rect();
    if (entity.has<HasUIModifiers>())
      base = entity.get<HasUIModifiers>().apply_modifier(base);
    const auto world = detail::resolve_world_transform(entity, base);
    if (world.ancestor_rotated) {
      FocusRing adjusted = *ring;
      adjusted.rect.x += world.rot_center.x - (widget.x + widget.width * .5f);
      adjusted.rect.y += world.rot_center.y - (widget.y + widget.height * .5f);
      return FocusPaint{adjusted, entity.id, i - 1, cmd.layer, world.rotation,
                        world.rot_center,
                        has_clip ? clip : std::optional<RectangleType>{}};
    }
    return FocusPaint{*ring, entity.id, i - 1, cmd.layer,
                      entity.has<HasUIModifiers>() ? entity.get<HasUIModifiers>().rotation : 0.f,
                      pivot,
                      has_clip ? clip : std::optional<RectangleType>{}};
  }
  return {};
}

inline void draw_focus_paint(const FocusPaint &paint) {
  const auto &ring = paint.ring;
  if (paint.clip) {
    const auto &r = *paint.clip;
    begin_scissor_mode(static_cast<int>(r.x), static_cast<int>(r.y),
                       static_cast<int>(r.width), static_cast<int>(r.height));
  }
  capture::Scope attribute(paint.entity_id, paint.layer);
  push_rotation(paint.rotation_pivot.x, paint.rotation_pivot.y, paint.rotation);
  if (ring.contrast_edges)
    draw_rectangle_rounded_lines(ring.outer_contrast(), ring.roundness_at(ring.thickness),
                                 ring.segments, ring.contrast, ring.corners);
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    draw_rectangle_rounded_lines(ring.inner_contrast(), ring.roundness_at(-1.f),
                                 ring.segments, ring.contrast, ring.corners);
  for (float t = 0; t < ring.thickness; t += 1.f)
    draw_rectangle_rounded_lines(ring.expanded(t), ring.roundness_at(t),
                                 ring.segments, ring.color, ring.corners);
  pop_rotation();
  if (paint.clip) end_scissor_mode();
}

inline void collect_focus_paint(RenderCommandBuffer &buffer, const FocusPaint &paint) {
  const auto &ring = paint.ring;
  if (paint.clip) {
    const auto &r = *paint.clip;
    buffer.add_scissor_start(static_cast<int>(r.x), static_cast<int>(r.y),
                              static_cast<int>(r.width), static_cast<int>(r.height),
                              paint.layer, paint.entity_id);
  }
  if (ring.contrast_edges)
    buffer.add_rounded_rectangle_outline(ring.outer_contrast(), ring.contrast,
        ring.roundness_at(ring.thickness), ring.segments, ring.corners,
        paint.layer, paint.entity_id, 0.f, paint.rotation,
        paint.rotation_pivot.x, paint.rotation_pivot.y);
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    buffer.add_rounded_rectangle_outline(ring.inner_contrast(), ring.contrast,
        ring.roundness_at(-1.f), ring.segments, ring.corners,
        paint.layer, paint.entity_id, 0.f, paint.rotation,
        paint.rotation_pivot.x, paint.rotation_pivot.y);
  buffer.add_rounded_rectangle_outline(ring.rect, ring.color, ring.roundness,
      ring.segments, ring.corners, paint.layer, paint.entity_id, ring.thickness, paint.rotation,
      paint.rotation_pivot.x, paint.rotation_pivot.y);
  if (paint.clip) buffer.add_scissor_end(paint.layer, paint.entity_id);
}

struct OverPaint {
  EntityID entity_id;
  size_t after_command;
  size_t command_index;
  int layer;
};

// One entry per entity with on_draw_over: fire after its last descendant
// command (same subtree search as the focus ring), innermost first.
template <typename InputAction>
inline std::vector<OverPaint> prepare_over_paints(
    const UIContext<InputAction> &context) {
  std::vector<OverPaint> out;
  for (size_t i = 0; i < context.render_cmds.size(); ++i) {
    auto opt = UICollectionHolder::getEntityForID(context.render_cmds[i].id);
    if (!opt.valid() || !opt->template has<HasOnDraw>() ||
        !opt->template get<HasOnDraw>().over || !opt->template has<UIComponent>())
      continue;
    const Entity &entity = opt.asE();
    if (is_hidden_for_render(entity)) continue;
    std::set<EntityID> descendants{entity.id};
    std::vector<EntityID> pending{entity.id};
    while (!pending.empty()) {
      const auto id = pending.back();
      pending.pop_back();
      auto child = UICollectionHolder::getEntityForID(id);
      if (!child.valid() || !child->template has<UIComponent>()) continue;
      for (auto next : child->template get<UIComponent>().children)
        if (descendants.insert(next).second) pending.push_back(next);
    }
    size_t after = i;
    for (size_t j = context.render_cmds.size(); j > 0; --j)
      if (descendants.contains(context.render_cmds[j - 1].id)) {
        after = j - 1;
        break;
      }
    out.push_back({entity.id, after, i, context.render_cmds[i].layer});
  }
  // Same after_command: inner (later in document order) paints first.
  std::stable_sort(out.begin(), out.end(), [](const OverPaint &a, const OverPaint &b) {
    if (a.after_command != b.after_command) return a.after_command < b.after_command;
    return a.command_index > b.command_index;
  });
  return out;
}

inline RectangleType on_draw_rect(const Entity &entity) {
  RectangleType r = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  return apply_ancestor_transform(entity, r);
}

inline WorldTransform on_draw_world(const Entity &entity) {
  RectangleType r = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  return resolve_world_transform(entity, r);
}

inline void draw_over_paint(const OverPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasOnDraw>() ||
      !opt->template get<HasOnDraw>().over)
    return;
  const Entity &entity = opt.asE();
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  const bool clipped = has_clip && !entity.has<HasScrollView>();
  if (clipped)
    begin_scissor_mode(static_cast<int>(clip.x), static_cast<int>(clip.y),
                       static_cast<int>(clip.width), static_cast<int>(clip.height));
  capture::Scope attribute(paint.entity_id, paint.layer);
  const WorldTransform world = on_draw_world(entity);
  push_rotation(world.rot_center.x, world.rot_center.y, world.rotation);
  entity.get<HasOnDraw>().over(world.rect);
  pop_rotation();
  if (clipped) end_scissor_mode();
}

inline void collect_over_paint(RenderCommandBuffer &buffer, const OverPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasOnDraw>() ||
      !opt->template get<HasOnDraw>().over)
    return;
  const Entity &entity = opt.asE();
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  const bool clipped = has_clip && !entity.has<HasScrollView>();
  if (clipped)
    buffer.add_scissor_start(static_cast<int>(clip.x), static_cast<int>(clip.y),
                             static_cast<int>(clip.width), static_cast<int>(clip.height),
                             paint.layer, paint.entity_id);
  const WorldTransform world = on_draw_world(entity);
  buffer.add_custom(world.rect, &entity.get<HasOnDraw>().over, paint.layer,
                    paint.entity_id, world.rotation, world.rot_center.x,
                    world.rot_center.y);
  if (clipped) buffer.add_scissor_end(paint.layer, paint.entity_id);
}

} // namespace detail

// The public focus-ring resolution: what both renderers draw for the
// visually focused widget, and what a custom widget asks for instead of
// hand-rolling its own ring.
using FocusRing = detail::FocusRing;

template <typename InputAction>
inline std::optional<FocusRing>
focus_ring_for(const UIContext<InputAction> &context, const Entity &entity,
               const UIComponent &cmp) {
  return detail::focus_ring_for(context, entity, cmp);
}

// Auto-fit's floor, matching TypographyScale::MIN_ACCESSIBLE_SIZE_720P.
#ifndef AFTERHOURS_MIN_FONT_SIZE
#define AFTERHOURS_MIN_FONT_SIZE 16.0f
#endif
constexpr float MIN_FONT_SIZE = AFTERHOURS_MIN_FONT_SIZE;
// Font size threshold for debug visualization - text is likely unreadable
constexpr float DEBUG_FONT_SIZE_THRESHOLD = 8.0f;

// Convert CursorType to backend mouse cursor ID
// Values match across raylib and sokol backends
inline int to_cursor_id(CursorType cursor) {
  switch (cursor) {
  case CursorType::Default:
    return 0; // MOUSE_CURSOR_DEFAULT
  case CursorType::Pointer:
    return 4; // MOUSE_CURSOR_POINTING_HAND
  case CursorType::Text:
    return 2; // MOUSE_CURSOR_IBEAM
  case CursorType::ResizeH:
    return 5; // MOUSE_CURSOR_RESIZE_EW
  case CursorType::ResizeV:
    return 6; // MOUSE_CURSOR_RESIZE_NS
  }
  return 0;
}

// Enable visual debug indicators for text that can't fit in containers
// Define AFTERHOURS_DEBUG_TEXT_OVERFLOW to show red corner indicators
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
constexpr bool SHOW_TEXT_OVERFLOW_DEBUG = true;
#else
constexpr bool SHOW_TEXT_OVERFLOW_DEBUG = false;
#endif

// Result struct for position_text that includes whether text fits properly
// Where a label sits inside its box. Device pixels, so it does not scale.
inline constexpr float kTextInset = 5.f;

// kTextInset, or less on a box too small to spend it.
inline Vector2Type text_inset_for(const RectangleType &rect) {
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return Vector2Type{0.0f, 0.0f};
  return Vector2Type{std::min(kTextInset, rect.width * 0.4f),
                     std::min(kTextInset, rect.height * 0.4f)};
}

// Padding on a label-only element does nothing. Honouring it would move every
// existing label, so say so instead.
inline void warn_ignored_label_padding(const Entity &entity,
                                      const UIComponent &cmp) {
  if (cmp.padding_is_default || !cmp.children.empty())
    return;
  // A children()-sized label is the exception: layout falls back to the
  // measured text and adds the padding, so it is the whole difference
  // between a button the size of its words and one with room in it. That is
  // also the spelling a caller is told to use now that buttons carry no
  // padding of their own, and warning about it would be arguing with the
  // changelog.
  if (cmp.desired[Axis::X].dim == Dim::Children ||
      cmp.desired[Axis::Y].dim == Dim::Children)
    return;
  const float padd = cmp.computed_padd[Axis::X] + cmp.computed_padd[Axis::Y];
  if (padd <= 0.f)
    return;
  // Once per run: wm alone has 541 of these.
  static bool warned = false;
  static int suppressed = 0;
  if (warned) {
    suppressed++;
    return;
  }
  warned = true;
  const std::string name = entity.has<UIComponentDebug>()
                               ? entity.get<UIComponentDebug>().name()
                               : std::string();
  log_warn("'{}' sets padding on a label with no children. That does nothing "
           "Use text_inset for text spacing, margin for external spacing, or "
           "padding on a wrapper. Further cases are not repeated.",
           name.empty() ? "<unnamed>" : name);
  (void)suppressed;
}

struct TextPositionResult {
  RectangleType rect;
  bool text_fits; // false if font was clamped to minimum (text won't fit)
};

static inline TextPositionResult
position_text_ex(const ui::FontManager &fm, const std::string &text,
                 RectangleType container, TextAlignment alignment,
                 Vector2Type margin_px, float explicit_font_size = 0.f,
                 float extra_spacing = 0.f,
                 TextOverflow text_overflow = TextOverflow::Clip,
                 // False for callers that clip on purpose (a text field) or
                 // that are only measuring. The overflow warning means "your
                 // text is being cut off and you may not have noticed"; for
                 // those callers it is neither news nor actionable.
                 bool report_overflow = true,
                 // The row height with_line_height() pinned, or 0 for the
                 // face's own. It decides what the text occupies when the
                 // font size is pinned too, which is the CSS line box a
                 // caller copies from a mock.
                 float line_height_px = 0.f,
                 const TextEffects &effects = {}) {
  // Early return for empty text - prevents infinite loop in font size
  // calculation
  if (text.empty()) {
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = MIN_FONT_SIZE,
                .height = MIN_FONT_SIZE,
            },
        .text_fits = true,
    };
  }

  Font font = fm.get_active_font();

  // Calculate the maximum text size based on the container size and margins
  Vector2Type max_text_size = Vector2Type{
      .x = container.width - 2 * margin_px.x,
      .y = container.height - 2 * margin_px.y,
  };

  // Check for invalid container (negative or zero usable space)
  if (max_text_size.x <= 0 || max_text_size.y <= 0) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    // Only warn when overflow persists across multiple frames. Elements with
    // percent/absolute sizing may have zero dimensions on their first layout
    // frame before the autolayout pass resolves them.
    static std::unordered_map<std::string, int> overflow_frame_count;
    overflow_frame_count[text]++;
    if (overflow_frame_count[text] == 3) {
      log_warn("Container too small for text: container={}x{}, margins={}x{}, "
               "text='{}'",
               container.width, container.height, margin_px.x, margin_px.y,
               text.length() > 20 ? text.substr(0, 20) + "..." : text);
    }
#endif
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = MIN_FONT_SIZE,
                .height = MIN_FONT_SIZE,
            },
        .text_fits = false,
    };
  }
  // TODO add some caching here?

  float font_size;
  bool text_fits;

  // "Does it fit" has to be asked of the layout the text will actually be
  // drawn as. A wrapping or hard-broken label measured as one long line is
  // always wider than its box, so every one of them reported as overflowing --
  // which is both wrong and loud, since the warning fires per frame per size
  // and a dragged box is a new size every frame.
  const bool measures_as_block = text_overflow == TextOverflow::Wrap ||
                                 text.find('\n') != std::string::npos;
  // `pinned` is set only where the font size is pinned as well. Auto-fit
  // still sizes the font against the face's own line, because a row height
  // on its own says nothing about how large the glyphs in it should be.
  const auto measure_laid_out = [&](float size, bool pinned = false) {
    const auto measured = [&](const std::string &s) {
      Vector2Type v = measure_text(font, s.c_str(), size, 1.f + extra_spacing);
      v.x *= effects.scale_x();
      return v;
    };
    if (!measures_as_block) {
      Vector2Type v = measured(text);
      if (pinned && line_height_px > 0.f)
        v.y = line_height_px;
      return v;
    }
    const auto m = detail::measure_wrapped(text, max_text_size.x, measured);
    return Vector2Type{m.width, pinned && line_height_px > 0.f
                                    ? line_height_px *
                                          static_cast<float>(std::max(1, m.line_count))
                                    : m.height};
  };

  if (explicit_font_size > 0.f) {
    // Exact-size mode: use the requested size directly (never downscale to fit).
    // Text may overflow; report that accurately via text_fits so the overflow
    // debug indicator + warning cover explicitly-sized text too (previously
    // hardcoded true, so an oversized explicit font silently clipped).
    // Report it, do not only resize it silently.
    if (const float warn_at =
            imm::ThemeDefaults::get().theme.min_font_size_warn_720p;
        warn_at > 0.f && explicit_font_size < warn_at) {
      warn_once(static_cast<int>(explicit_font_size * 100.f),
                "text asks for {}px, below this app's {}px readability floor",
                explicit_font_size, warn_at);
    }
    font_size = explicit_font_size;
    if (std::getenv("AH_TRACE_LBL") && !text.empty())
      log_warn("LBL '{}' fs={} box={}x{}", text.substr(0, 14), font_size,
               container.width, container.height);
    Vector2Type ts = measure_laid_out(font_size, true);
    // Height is judged against the box, not the box less the inset. The
    // inset cancels out of the centring below and the label is scissored to
    // its box, so charging it called an exactly-sized box clipped when
    // nothing was going to clip it. Auto-fit still reserves the inset,
    // because there the inset is what the font is being sized to leave.
    // Half a pixel, as the line-drawing loop allows: a pinned 30px row
    // twice over is a 60px box, whatever float rounding says.
    text_fits = ts.y <= container.height + 0.5f &&
                (text_overflow == TextOverflow::Ellipsis ||
                 ts.x <= max_text_size.x + 0.5f);
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    if (!text_fits && report_overflow) {
      // Keyed on the LAYOUT, not the string. Keying on text meant an editable
      // field logged a fresh line on every keystroke -- and grew this set
      // without bound for the life of the process. The container and font are
      // the actionable part anyway; the string is only there to locate it.
      //
      // Quantised, because a container being *dragged* is a new exact size
      // every frame, which brings back both the per-frame spam and the
      // unbounded set. A resize crosses a 25px bucket rarely enough to stay
      // readable while still reporting each distinct size it settles at. The
      // cap is the backstop for anything that defeats the bucketing.
      constexpr int kBucket = 25;
      constexpr size_t kMaxLogged = 64;
      static std::unordered_set<std::string> logged_explicit;
      const std::string key =
          fmt::format("{}x{}@{}", (int)container.width / kBucket,
                      (int)container.height / kBucket, (int)font_size);
      if (logged_explicit.size() < kMaxLogged &&
          logged_explicit.insert(key).second) {
        // Name the API: with_wrap() is flex wrap and does nothing here, and
        // that is the first thing people reach for.
        log_warn("Text '{}' at explicit font {} overflows container {}x{} "
                 "(margins {}x{}) - it will be clipped, not downscaled. To "
                 "wrap it use with_text_overflow(TextOverflow::Wrap); "
                 "with_wrap() is flex wrap and will not help",
                 text.length() > 20 ? text.substr(0, 20) + "..." : text,
                 font_size, container.width, container.height, margin_px.x,
                 margin_px.y);
        if (logged_explicit.size() == kMaxLogged)
          log_warn("... further text-overflow warnings suppressed");
      }
    }
#endif
  } else {
    // Use binary search to find largest font size that fits
    float low = MIN_FONT_SIZE;
    float high = std::min(max_text_size.y, 200.f); // Cap at reasonable max
    font_size = low;

    // When text_overflow is Ellipsis, text will be truncated to fit width,
    // so only constrain font size by height.
    const bool width_constrained = (text_overflow != TextOverflow::Ellipsis);

    while (high - low > 0.5f) {
      float mid = (low + high) / 2.f;
      Vector2Type ts = measure_laid_out(mid);
      bool fits = ts.y <= max_text_size.y &&
                  (!width_constrained || ts.x <= max_text_size.x);
      if (fits) {
        font_size = mid;
        low = mid;
      } else {
        high = mid;
      }
    }

    // The search starts at the floor and only ever raises, so asking whether
    // font_size landed below it is always false. Measure instead.
    const Vector2Type fitted = measure_laid_out(font_size);
    text_fits = fitted.y <= max_text_size.y &&
                (!width_constrained || fitted.x <= max_text_size.x);
    if (!text_fits) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
      // Only log once per unique text to avoid spamming
      static std::unordered_set<std::string> logged_texts;
      if (logged_texts.find(text) == logged_texts.end()) {
        logged_texts.insert(text);
        log_warn("Text '{}' cannot fit in container {}x{} with margins {}x{} "
                 "even at the {} floor - it will be clipped",
                 text.length() > 20 ? text.substr(0, 20) + "..." : text,
                 container.width, container.height, margin_px.x, margin_px.y,
                 MIN_FONT_SIZE);
      }
#endif
    }
  }

  // Measure with final font size for accurate positioning. The height
  // stays the face's own even under a pinned row: glyphs centre in the box
  // by where they actually are, while the row says what they occupy.
  Vector2Type text_size =
      measure_text(font, text.c_str(), font_size, 1.f + extra_spacing);
  text_size.x *= effects.scale_x();

  // Calculate the text position based on the alignment and margins
  Vector2Type position;
  switch (alignment) {
  default:
    log_warn("Unknown alignment: {}", static_cast<int>(alignment));
    [[fallthrough]];
  case TextAlignment::None: // None defaults to Left alignment
  case TextAlignment::Left:
    position = Vector2Type{
        // No first-glyph bearing: every backend's text draw already puts
        // the glyph at its own offset inside the advance, so adding it
        // here counted it twice -- and only on raylib, where the other
        // renderer didn't, which moved left-aligned labels by a bearing
        // when an app flipped use_batched.
        .x = container.x + margin_px.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  case TextAlignment::Center: {
    // Calculate centered position, but clamp to prevent starting before
    // container left edge
    float centered_offset =
        (container.width - 2 * margin_px.x - text_size.x) / 2;
    float text_x = container.x + margin_px.x + centered_offset;
    // Clamp so text never starts before container left edge
    text_x = std::max(container.x + margin_px.x, text_x);
    position = Vector2Type{
        .x = text_x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  }
  case TextAlignment::Right:
    position = Vector2Type{
        .x = container.x + container.width - margin_px.x - text_size.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  }

  return TextPositionResult{
      .rect =
          RectangleType{
              .x = position.x,
              .y = position.y,
              .width = font_size,
              .height = font_size,
          },
      .text_fits = text_fits,
  };
}

// Backwards-compatible wrapper that returns just the rectangle
static inline RectangleType position_text(const ui::FontManager &fm,
                                          const std::string &text,
                                          RectangleType container,
                                          TextAlignment alignment,
                                          Vector2Type margin_px) {
  return position_text_ex(fm, text, container, alignment, margin_px).rect;
}

namespace detail {

// TextRunLine, wrap_runs_to_width, wrap_text_to_width and measure_wrapped now
// live in text_selection.h, so selection geometry and autolayout can share
// them without pulling in a graphics backend.

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
inline void register_label_for_testing(const Entity &entity,
                                       const std::string &text,
                                       RectangleType bounds,
                                       float screen_width, float screen_height) {
  if (!testing::test_input::detail::test_mode) return;
  // A watermelon should read as one in a dump, not as U+FFFC.
  std::string readable = text;
  if (entity.has<HasLabel>() && has_inline_objects(entity.get<HasLabel>().spans))
    readable = inline_alt_text(entity.get<HasLabel>().spans);
  RectangleType viewport{0.f, 0.f, screen_width, screen_height};
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  if (has_clip) {
    const RectangleType scissor{
        static_cast<float>(static_cast<int>(clip.x)),
        static_cast<float>(static_cast<int>(clip.y)),
        static_cast<float>(static_cast<int>(clip.width)),
        static_cast<float>(static_cast<int>(clip.height))};
    viewport = intersect_rects(viewport, scissor);
  }
  testing::VisibleTextRegistry::instance().register_text_in_clip(
      readable, bounds.x, bounds.y, bounds.width, bounds.height,
      viewport.x, viewport.y, viewport.width, viewport.height);
}
#endif

// A stated disabled colour first, then explicit override, auto-contrast and
// theme font, with the theme's disabled text look applied once to whichever
// of those answered. Shared by RenderImm and RenderBatched, which had
// identical copies.
inline Color resolve_label_color(const HasLabel &hasLabel, const Theme &theme) {
  if (hasLabel.is_disabled && hasLabel.disabled_text_color.has_value())
    return hasLabel.disabled_text_color.value();
  const Color color = hasLabel.explicit_text_color.has_value()
                          ? hasLabel.explicit_text_color.value()
                      : hasLabel.background_hint.has_value()
                          ? colors::auto_text_color(
                                hasLabel.background_hint.value(), theme.font,
                                theme.darkfont)
                          : theme.font;
  return hasLabel.is_disabled ? theme.disabled_text_variant(color) : color;
}
} // namespace detail

// Public wrap-aware text measurement. Returns the {width, height, line_count}
// of `text` laid out within `max_width` (honoring hard newlines), using the
// shared TextMeasureCache for per-line sizing. Lets apps size a container to a
// wrapping paragraph instead of hand-rolling a height estimate.
using WrappedTextMetrics = detail::WrappedTextMetrics;
[[nodiscard]] inline WrappedTextMetrics
measure_text_wrapped(TextMeasureCache &cache, std::string_view text,
                     std::string_view font_name, float font_size,
                     float max_width, float spacing = 1.0f,
                     const TextEffects &effects = {}) {
  return detail::measure_wrapped(
      std::string(text), max_width, [&](const std::string &s) {
        Vector2Type v = cache.measure(s, font_name, font_size, spacing);
        v.x *= effects.scale_x();
        return v;
      });
}

// Space reserved between a label and its own box, per side. A widget's own
// override wins over the theme, and the result scales with ui_scale -- held as
// a device-pixel constant it slid every label toward its leading edge as the
// app zoomed in.
//
// Takes the theme rather than reaching for ThemeDefaults, because a screen is
// free to assign context.theme a whole preset and that is what the colour and
// focus-ring paths read. Resolving the inset from the other struct would let
// one label take its colour from one theme and its geometry from another.
static inline Vector2Type
resolve_text_inset(const Theme &theme,
                   const std::optional<Vector2Type> &override_ = std::nullopt) {
  const Vector2Type base = override_.value_or(theme.text_inset);
  return Vector2Type{base.x * theme.ui_scale, base.y * theme.ui_scale};
}

namespace detail {

// The pinned row height in pixels, or 0. One copy, because the two
// renderers and resolved_text_origin all have to agree about it.
inline float resolved_line_height(const HasLabel &label, const UIComponent &cmp,
                                  float screen_height) {
  if (!label.line_height.has_value())
    return 0.f;
  const auto &theme = imm::ThemeDefaults::get().theme;
  return resolve_font_size(*label.line_height, screen_height,
                           cmp.resolved_scaling_mode, theme.ui_scale,
                           theme.text_scale);
}

inline TextEffects effects_with_opacity(const HasLabel &label, float opacity) {
  TextEffects out = label.effects();
  if (opacity < 1.0f) {
    if (out.shadow)
      out.shadow->color = colors::opacity_pct(out.shadow->color, opacity);
    if (out.gradient) {
      out.gradient->from = colors::opacity_pct(out.gradient->from, opacity);
      out.gradient->to = colors::opacity_pct(out.gradient->to, opacity);
    }
    if (out.chromatic) {
      out.chromatic->first = colors::opacity_pct(out.chromatic->first, opacity);
      out.chromatic->second =
          colors::opacity_pct(out.chromatic->second, opacity);
    }
  }
  return out;
}

// A label clips to its own box, grown by whatever its decoration paints
// past that box. Without the growth a blur is sliced off exactly where it
// starts to read as one, and a stroke loses its outer half on every edge
// the text touches. An ancestor clip still wins, because callers intersect
// this with theirs.
inline RectangleType label_clip_rect(RectangleType rect,
                                     const TextEffects &effects,
                                     const std::optional<TextStroke> &stroke) {
  const TextPaintExtent e = effects.paint_extent(stroke);
  if (!e.any())
    return rect;
  return RectangleType{rect.x - e.left, rect.y - e.top,
                       rect.width + e.left + e.right,
                       rect.height + e.top + e.bottom};
}

// A run's effects, with the gradient cut to the part of the line that run
// occupies. Handing every run the whole gradient would restart it at each
// colour change, which is the one thing a gradient across a word mustn't do.
inline TextEffects effects_for_part(TextEffects effects, float begin,
                                    float end, float total) {
  if (effects.has_gradient() && total > 0.f)
    effects.gradient = effects.gradient->slice(begin / total, end / total);
  return effects;
}

inline void draw_text_overflow_debug(RectangleType rect) {
  const Color overlay{255, 50, 50, 60}, border{255, 50, 50, 200};
  const float t = 2.0f;
  draw_rectangle(rect, overlay);
  draw_rectangle(RectangleType{rect.x, rect.y, rect.width, t}, border);
  draw_rectangle(
      RectangleType{rect.x, rect.y + rect.height - t, rect.width, t}, border);
  draw_rectangle(RectangleType{rect.x, rect.y, t, rect.height}, border);
  draw_rectangle(
      RectangleType{rect.x + rect.width - t, rect.y, t, rect.height}, border);
}

} // namespace detail

struct ResolvedTextOrigin {
  Vector2Type origin{0.f, 0.f};
  float font_size = 0.f;
  Vector2Type inset{0.f, 0.f};
  RectangleType laid_out_rect{0.f, 0.f, 0.f, 0.f};
  bool text_fits = true;
};

static inline std::optional<ResolvedTextOrigin>
resolved_text_origin(const Entity &entity,
                     const ui::FontManager &fm, const Theme &theme,
                     float screen_height) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>())
    return std::nullopt;
  const HasLabel &hasLabel = entity.get<HasLabel>();
  const UIComponent &cmp = entity.get<UIComponent>();
  float explicit_fs = 0.f;
  if (cmp.font_size_explicitly_set) {
    const float uis = imm::ThemeDefaults::get().theme.ui_scale;
    explicit_fs = resolve_to_pixels(cmp.font_size, screen_height,
                                    cmp.resolved_scaling_mode, uis);
  }
  const Vector2Type inset = resolve_text_inset(theme, hasLabel.text_inset);
  RectangleType label_rect = detail::apply_text_offset(
      cmp.rect(), hasLabel.alignment, hasLabel.text_x_offset,
      hasLabel.text_y_offset);
  const TextPositionResult pos = position_text_ex(
      fm, hasLabel.label.c_str(), label_rect, hasLabel.alignment, inset,
      explicit_fs, hasLabel.letter_spacing, hasLabel.text_overflow, false,
      detail::resolved_line_height(hasLabel, cmp, screen_height),
      hasLabel.effects());
  return ResolvedTextOrigin{
      .origin = Vector2Type{pos.rect.x, pos.rect.y},
      .font_size = pos.rect.height,
      .inset = inset,
      .laid_out_rect = cmp.rect(),
      .text_fits = pos.text_fits,
  };
}

template <typename DrawLine>
void render_checkbox_mark(RectangleType rect, const HasLabel &style,
                          const Theme &theme, float opacity, DrawLine draw) {
  const auto inset = resolve_text_inset(theme, style.text_inset);
  const float size = std::max(0.f, std::min({rect.width * .5f, rect.height * .5f,
                                          rect.width - 2.f * inset.x,
                                          rect.height - 2.f * inset.y}));
  if (size <= 0.f) return;
  float x = rect.x + (rect.width - size) * .5f;
  if (style.alignment == TextAlignment::Left) x = rect.x + inset.x;
  if (style.alignment == TextAlignment::Right) x = rect.x + rect.width - inset.x - size;
  const float y = rect.y + (rect.height - size) * .5f;
  const auto color = colors::opacity_pct(detail::resolve_label_color(style, theme), opacity);
  const Vector2Type start{x + size * .20f, y + size * .50f};
  const Vector2Type joint{x + size * .43f, y + size * .73f};
  const Vector2Type end{x + size * .82f, y + size * .25f};
  draw(start, joint, size / 11.f, color);
  draw(joint, end, size / 11.f, color);
}

// For the free draw helpers, which are not handed a context. ThemeDefaults is
// what context.theme is seeded from each frame, so this agrees with the entity
// path for every screen that does not swap its theme.
static inline Vector2Type default_text_inset() {
  return resolve_text_inset(imm::ThemeDefaults::get().theme);
}

template <typename InputAction, typename DrawRect>
inline void paint_label_text_selection(UIContext<InputAction> &context,
                                       Entity &entity, const HasLabel &hasLabel,
                                       const UIComponent &cmp, float block_left,
                                       float block_top, float block_height,
                                       float avail_width, float wrap_width,
                                       float font_size, float line_height,
                                       DrawRect &&draw) {
  if (!entity.template has<HasSelectableText>() ||
      context.text_selection_entity != entity.id || !context.has_selection())
    return;
  auto &sel = entity.template get<HasSelectableText>();
  const std::string font_name = cmp.resolved_font_name();
  const float spacing = 1.f + hasLabel.letter_spacing;
  auto measure = [&](const auto &s) {
    return measure_text_line(std::string(s), font_name, font_size, spacing,
                             hasLabel.effects())
        .x;
  };
  selectable_text::refresh_layout(sel, hasLabel.label, wrap_width, font_size,
                                  line_height, hasLabel.text_effects.scale_x(),
                                  measure);
  const Vector2Type origin{
      block_left,
      block_top + std::max(0.f, (block_height - sel.layout.total_height()) *
                                    0.5f)};
  for (const RectangleType &r : selectable_text::selection_rects(
           sel.layout, hasLabel.label, context.selection_range(), origin,
           line_height, hasLabel.alignment, avail_width, measure))
    draw(r, context.theme.selection);
}

static inline bool draw_text_in_rect(
    const ui::FontManager &fm, const std::string &text, RectangleType rect,
    TextAlignment alignment, Color color, bool show_debug_indicator = false,
    const std::optional<TextStroke> &stroke = std::nullopt,
    const std::optional<TextShadow> &shadow = std::nullopt,
    float rotation = 0.0f, float rot_center_x = 0.0f, float rot_center_y = 0.0f,
    TextOverflow text_overflow = TextOverflow::Clip,
    float letter_spacing = 0.0f,
    float explicit_font_size = 0.0f,
    // False for the per-line calls this makes on itself. Each of those gets a
    // rect exactly one line tall, which can never contain that line once the
    // 5px margins come off -- so they would all report overflow. Whether the
    // block fits is the parent call's question, and it has already answered it.
    bool report_overflow = true,
    Vector2Type inset = default_text_inset(),
    bool register_text = true,
    // Pinned row height; 0 means the measured one. It stacks the multiline
    // split and, with a pinned font size, decides whether the text fits.
    float line_height_px = 0.0f, TextEffects effects = {}) {
  if (!effects.shadow.has_value())
    effects.shadow = shadow;
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
  // Register text for E2E testing assertions (only visible-in-viewport text)
  if (register_text && testing::test_input::detail::test_mode) {
    auto *pcr = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    float vw = pcr ? static_cast<float>(pcr->width()) : 1280.f;
    float vh = pcr ? static_cast<float>(pcr->height()) : 720.f;
    testing::VisibleTextRegistry::instance().register_text_if_visible(
        text, rect.x, rect.y, rect.width, rect.height, vw, vh);
  }
#endif

  (void)register_text;

  // Multi-line: split into lines and draw each stacked vertically. Two ways in
  // -- a hard '\n', which always breaks, or TextOverflow::Wrap with an explicit
  // font size (soft wrapping is only well-defined at a known size). Each line
  // is drawn with Clip and contains no '\n', so this never re-enters.
  //
  // Hard breaks are handled here rather than left to the backend: raylib's
  // DrawTextEx honours '\n' but sokol and the recording backend do not, so
  // without this the same label renders differently per backend.
  const bool has_hard_break = text.find('\n') != std::string::npos;
  const bool soft_wraps =
      text_overflow == TextOverflow::Wrap && explicit_font_size > 0.f;
  if ((has_hard_break || soft_wraps) && !text.empty() && rect.width > 0.f) {
    Font font = fm.get_active_font();
    float spacing = 1.f + letter_spacing;
    // No pinned size: auto-fit as the single-line path would, then shrink so
    // every line fits rather than just the first.
    float font_size = explicit_font_size;
    std::optional<TextPositionResult> parent;
    if (font_size <= 0.f) {
      parent = position_text_ex(fm, text, rect, alignment, inset,
                                explicit_font_size, letter_spacing,
                                text_overflow, report_overflow,
                                line_height_px, effects);
      font_size = parent->rect.height;
    }
    // Only soft-wrap when asked; otherwise break on '\n' alone.
    float max_width = soft_wraps ? rect.width - 2.f * inset.x : 1e9f;

    auto line_width = [&](const std::string &s) {
      return measure_text(font, s.c_str(), font_size, spacing).x *
             effects.scale_x();
    };

    // Greedy word wrap. Words wider than max_width break between graphemes.
    std::vector<std::string> lines =
        detail::wrap_text_to_width(text, max_width, line_width);

    if (lines.size() > 1) {
      float line_h = line_height_px > 0.f
                         ? line_height_px
                         : measure_text(font, "Ag", font_size, spacing).y;
      // A pinned row height is the caller's row, so the font is not shrunk
      // to fit it; lines past the bottom are dropped by the loop below.
      if (line_height_px <= 0.f && explicit_font_size <= 0.f &&
          rect.height > 0.f) {
        const float want = line_h * static_cast<float>(lines.size());
        if (want > rect.height) {
          font_size *= rect.height / want;
          line_h = measure_text(font, "Ag", font_size, spacing).y;
        }
      }
      float total_h = line_h * static_cast<float>(lines.size());
      // Whether the block fits is this call's question, asked once of the
      // whole block. The per-line calls below get a rect exactly one row
      // tall, so letting them answer it painted an indicator per line --
      // and under a pinned row tighter than the face, every line of a
      // block that fits perfectly well said it didn't.
      if (!parent)
        parent = position_text_ex(fm, text, rect, alignment, inset,
                                  explicit_font_size, letter_spacing,
                                  text_overflow, report_overflow,
                                  line_height_px, effects);
      if (show_debug_indicator && !parent->text_fits)
        detail::draw_text_overflow_debug(rect);
      // Vertically center the block within the rect.
      float y = rect.y + std::max(0.f, (rect.height - total_h) * 0.5f);
      bool truncated = !parent->text_fits;
      for (const auto &ln : lines) {
        // A line that does not fully fit is dropped, not drawn: the
        // own-box clip would otherwise slice it mid-glyph.
        if (y + line_h <= rect.y + rect.height + 0.5f) {
          RectangleType line_rect{rect.x, y, rect.width, line_h};
          draw_text_in_rect(fm, ln, line_rect, alignment, color,
                            /*show_debug_indicator=*/false, stroke, std::nullopt,
                            rotation, rot_center_x, rot_center_y,
                            TextOverflow::Clip, letter_spacing, font_size,
                            /*report_overflow=*/false, inset, false, line_h,
                            effects);
        } else {
          truncated = true;
        }
        y += line_h;
      }
      return truncated;
    }
    // Single line that fits: fall through to normal single-line rendering.
  }

  const TextPositionResult result = position_text_ex(
      fm, text, rect, alignment, inset, explicit_font_size, letter_spacing,
      text_overflow, report_overflow, line_height_px, effects);
  if (show_debug_indicator && !result.text_fits)
    detail::draw_text_overflow_debug(rect);

  // Effectively zero, as in nothing to rasterise. This used to test
  // MIN_FONT_SIZE, so any text below the floor was silently not drawn, and the
  // clamp above was the only thing keeping that from happening.
  if (result.rect.height < 1.f) {
    return !text.empty();
  }

  // Handle text overflow ellipsis truncation
  std::string truncated_text;
  const std::string &render_text = [&]() -> const std::string & {
    if (text_overflow != TextOverflow::Ellipsis || text.empty()) {
      return text;
    }
    Font font = fm.get_active_font();
    float font_size = result.rect.height;
    float spacing = 1.f + letter_spacing;
    float max_width = rect.width - 2.f * inset.x;
    if (max_width <= 0.f)
      return text;

    truncated_text =
        ellipsize_text(text, max_width, [&](const std::string &s) {
          return measure_text(font, s.c_str(), font_size, spacing).x *
                 effects.scale_x();
        });
    return truncated_text;
  }();
  const bool truncated = text_overflow == TextOverflow::Ellipsis
                             ? render_text != text
                             : !result.text_fits;

  const RectangleType sizing = result.rect;
  const float center_x = (rot_center_x != 0.f || rot_center_y != 0.f)
                             ? rot_center_x
                             : rect.x + rect.width / 2.f;
  const float center_y = (rot_center_x != 0.f || rot_center_y != 0.f)
                             ? rot_center_y
                             : rect.y + rect.height / 2.f;
  text_effect::draw_layers(fm.get_active_font(), render_text,
                           {sizing.x, sizing.y}, sizing.height,
                           1.f + letter_spacing, color, stroke, effects,
                           rotation, center_x, center_y);
  return truncated;
}

// Draw coloured runs through the same wrap primitive as the plain path.
// `joined` is the concatenated text, only used to derive a font size when none
// was set explicitly.
// Non-const fm: per-run weights are drawn by swapping the active font around
// each run, since draw_text_in_rect resolves the face itself. The active font
// is restored before returning.
static inline bool draw_runs_in_rect(
    ui::FontManager &fm, const std::vector<TextSpan> &runs,
    RectangleType rect, TextAlignment alignment,
    bool show_debug_indicator = false,
    const std::optional<TextStroke> &stroke = std::nullopt,
    const std::optional<TextShadow> &shadow = std::nullopt,
    float rotation = 0.0f, float rot_center_x = 0.0f, float rot_center_y = 0.0f,
    TextOverflow text_overflow = TextOverflow::Clip, float letter_spacing = 0.0f,
    float explicit_font_size = 0.0f, const std::string &joined = "",
    Vector2Type inset = default_text_inset(),
    bool register_text = true,
    // Pinned row height; 0 means the measured one.
    float line_height_px = 0.0f, TextEffects effects = {}) {
  if (runs.empty() || rect.width <= 0.f)
    return false;
  if (!effects.shadow.has_value())
    effects.shadow = shadow;

  Font font = fm.get_active_font();
  float font_size = explicit_font_size;
  // Asked of the joined text, as the batched path asks it, so both
  // renderers report the same overflow for the same styled label.
  const std::optional<TextPositionResult> parent =
      joined.empty() ? std::nullopt
                     : std::optional<TextPositionResult>(position_text_ex(
                           fm, joined, rect, alignment, inset,
                           explicit_font_size, letter_spacing, text_overflow,
                           true, line_height_px, effects));
  if (font_size <= 0.f)
    font_size = parent ? parent->rect.height : MIN_FONT_SIZE;
  if (show_debug_indicator && parent && !parent->text_fits)
    detail::draw_text_overflow_debug(rect);
  const float spacing = 1.f + letter_spacing;

  // Per-run weight resolves against the ACTIVE font's family. resolve_weighted
  // returns the base name when that variant was never loaded, so an app with
  // no bold face renders regular rather than throwing in get_font.
  const std::string base_font = fm.active_font;
  const auto font_for = [&](colors::FontWeight w) {
    return fm.get_font(fm.resolve_weighted(base_font, w));
  };
  const auto weighted_width = [&](const std::string &s, colors::FontWeight w) {
    return measure_text(font_for(w), s.c_str(), font_size, spacing).x *
           effects.scale_x();
  };

  std::vector<TextSpan> ellipsized;
  const std::vector<TextSpan> *runs_ptr = &runs;
  if (text_overflow == TextOverflow::Ellipsis) {
    const float max_width = rect.width - 2.f * inset.x;
    if (max_width > 0.f) {
      ellipsized = detail::ellipsize_runs(runs, max_width, weighted_width, font_size);
      runs_ptr = &ellipsized;
    }
  }

  // Only wrap when asked and a size is known, matching draw_text_in_rect.
  const bool wants_wrap =
      text_overflow == TextOverflow::Wrap && explicit_font_size > 0.f;
  const float wrap_width = wants_wrap ? (rect.width - 2.f * inset.x) : 1e9f;
  if (wrap_width <= 0.f)
    return false;

  // Memoised: this runs every frame, usually on text that hasn't changed.
  const std::uint64_t wrap_key = detail::wrap_memo::key_for(
      *runs_ptr, wrap_width, font_size, spacing, base_font,
      effects.scale_x());
  const std::vector<detail::TextRunLine> *cached =
      detail::wrap_memo::lookup(wrap_key);
  const std::vector<detail::TextRunLine> &lines =
      cached ? *cached
             : detail::wrap_memo::store(
                   wrap_key,
                   detail::wrap_runs_to_width(*runs_ptr, wrap_width,
                                              weighted_width, font_size));
  float line_h = line_height_px > 0.f
                     ? line_height_px
                     : measure_text(font, "Ag", font_size, spacing).y;
  bool truncated = parent && !parent->text_fits;
  // Auto-fit above sized the font against the joined text, i.e. for a single
  // line. Hard breaks still split it, so shrink to fit every line. A pinned
  // row height is not shrunk: lines past the bottom are dropped below.
  if (line_height_px <= 0.f && explicit_font_size <= 0.f && lines.size() > 1 &&
      rect.height > 0.f) {
    const float want = line_h * static_cast<float>(lines.size());
    if (want > rect.height) {
      font_size *= rect.height / want;
      line_h = measure_text(font, "Ag", font_size, spacing).y;
    }
  }
  const float total_h = line_h * static_cast<float>(lines.size());
  float y = rect.y + std::max(0.f, (rect.height - total_h) * 0.5f);

  for (const auto &line : lines) {
    if (line.empty()) {
      y += line_h; // blank line from a "\n\n"
      continue;
    }
    // A line that does not fully fit is dropped, not drawn: the
    // own-box clip would otherwise slice it mid-glyph.
    if (y + line_h > rect.y + rect.height + 0.5f) {
      truncated = true;
      y += line_h;
      continue;
    }
    float line_w = 0.f;
    const std::vector<float> offsets =
        detail::text_run_offsets(line, weighted_width, line_w, font_size);

    // Mirror position_text_ex's alignment maths so a label lands in the same
    // place whether it is drawn as plain text or as styled runs.
    float x = rect.x + inset.x;
    if (alignment == TextAlignment::Center)
      x = std::max(rect.x + inset.x,
                   rect.x + inset.x + (rect.width - 2.f * inset.x - line_w) / 2.f);
    else if (alignment == TextAlignment::Right)
      x = rect.x + rect.width - inset.x - line_w;

    for (size_t ri = 0; ri < line.size(); ri++) {
      const auto &run = line[ri];
      const float w = run.object ? run.object->width_em * font_size
                                 : weighted_width(run.text, run.weight);
      RectangleType run_rect{x + offsets[ri], y, w, line_h};
      if (run.object) {
        if (const auto tex = inline_object_texture(*run.object))
          // position_texture's convention: dest is the bottom-right,
          // because the origin passed along is the whole size.
          texture_manager::draw_texture_pro(
              tex->texture, tex->source,
              {run_rect.x + w,
               run_rect.y + (line_h + font_size) * 0.5f, w, font_size},
              Vector2Type{w, font_size}, 0.f, run.color);
        continue;
      }
      // draw_text_in_rect draws with the ACTIVE font, so the weight has to be
      // swapped in around the call and put back afterwards.
      const std::string want = fm.resolve_weighted(base_font, run.weight);
      const bool swap = want != fm.active_font;
      if (swap)
        fm.set_active(want);
      // Same as the per-line calls above: a run's rect is sized to that run,
      // so charging it margins would report overflow for every one of them.
      truncated =
          draw_text_in_rect(
              fm, run.text, run_rect, TextAlignment::Left, run.color,
              /*show_debug_indicator=*/false, stroke, std::nullopt, rotation,
              rot_center_x, rot_center_y, TextOverflow::Clip, letter_spacing,
              font_size, false, Vector2Type{0.f, 0.f}, register_text, line_h,
              detail::effects_for_part(effects, offsets[ri],
                                       offsets[ri] + w, line_w)) ||
          truncated;
      if (swap)
        fm.set_active(base_font);
    }
    y += line_h;
  }
  return truncated;
}

static inline Vector2Type
position_texture(texture_manager::Texture, Vector2Type size,
                 RectangleType container,
                 texture_manager::HasTexture::Alignment alignment,
                 Vector2Type margin_px = {0.f, 0.f}) {
  // Calculate the text position based on the alignment and margins
  Vector2Type position;

  switch (alignment) {
  case texture_manager::HasTexture::Alignment::Left:
    position = Vector2Type{
        .x = container.x + margin_px.x,
        .y = container.y + margin_px.y + size.x,
    };
    break;
  case texture_manager::HasTexture::Alignment::Center:
    position = Vector2Type{
        .x = container.x + margin_px.x + (container.width / 2) + (size.x / 2),
        .y = container.y + margin_px.y + (container.height / 2) + (size.y / 2),
    };
    break;
  case texture_manager::HasTexture::Alignment::Right:
    position = Vector2Type{
        .x = container.x + container.width - margin_px.x + size.x,
        .y = container.y + margin_px.y + size.y,
    };
    break;
  // position is the bottom-right corner (draw_texture_pro gets the whole
  // size as its origin), so an inner-left texture ends one width in from
  // the box's left edge and an inner-right one ends on its right edge.
  case texture_manager::HasTexture::Alignment::InnerLeft:
    position = Vector2Type{
        .x = container.x + margin_px.x + size.x,
        .y = container.y + margin_px.y + size.y,
    };
    break;
  case texture_manager::HasTexture::Alignment::InnerRight:
    position = Vector2Type{
        .x = container.x + container.width - margin_px.x,
        .y = container.y + margin_px.y + size.y,
    };
    break;
  default:
    // Handle unknown alignment (shouldn't happen)
    break;
  }

  return Vector2Type{
      .x = position.x,
      .y = position.y,
  };
}

static inline void
draw_texture_in_rect(texture_manager::Texture texture, RectangleType rect,
                     texture_manager::HasTexture::Alignment alignment,
                     texture_manager::Color tint = colors::UI_WHITE) {
  float scale = (float)texture.height / rect.height;
  Vector2Type size = {
      (float)texture.width / scale,
      (float)texture.height / scale,
  };

  Vector2Type location = position_texture(texture, size, rect, alignment);

  texture_manager::draw_texture_pro(texture,
                                    RectangleType{
                                        0.0f,
                                        0.0f,
                                        (float)texture.width,
                                        (float)texture.height,
                                    },
                                    RectangleType{
                                        .x = location.x,
                                        .y = location.y,
                                        .width = size.x,
                                        .height = size.y,
                                    },
                                    size, 0.f, tint);
}

namespace detail {

// The stripes Theme::show_layout_violations paints for one child, in screen
// space. Layout already decided what's wrong and by how much
// (UIComponent::layout_violation), so nothing here re-tests the geometry: a
// second detector in the renderer would eventually disagree with the warning
// it exists to make visible, and the tolerances that keep grid snapping from
// crying wolf live in autolayout, not here.
//
// What the stripe marks is the part that doesn't fit, not the whole child.
// The solver's correction still produces a plausible-looking layout, so the
// useful question isn't "which widget is involved" but "how much of it runs
// past the parent, and off which edge". A child outlined end to end answers
// neither, and on a row that's 16px too long it would light up a button that
// is mostly fine.
//
// A wrap is the case with nothing outside to cover: the row ran out of room,
// then a wrap that was allowed put the child on the next line, so it ends up
// inside its parent. That gets a bar along the child's leading edge, which
// says "this is the one that didn't fit" without claiming pixels are outside
// when they aren't. When a child both wraps and overflows, which is the
// ordinary NoWrap case, the overflow stripe is the whole story and the bar
// would just be noise beside it.
struct LayoutViolationStripe {
  RectangleType rect;
  // True when the child ran off the bottom, so the parent's edge is the top
  // of the stripe rather than its left. The stripe's own shape can't say
  // this: a narrow column that runs 60px too tall produces a stripe taller
  // than it is wide, which is also what running off the right looks like.
  bool off_the_bottom = false;
};

inline std::vector<LayoutViolationStripe>
layout_violation_stripes(const Entity &entity) {
  std::vector<LayoutViolationStripe> out;
  if (!entity.has<UIComponent>())
    return out;
  const UIComponent &cmp = entity.get<UIComponent>();
  const LayoutViolation &v = cmp.layout_violation;
  if (!v.any())
    return out;

  // The child's margin box, because that's the box layout measured: the
  // amounts are child_end - content, and child_end includes the margin. The
  // painted rect drops the margin, so using it would put the stripe short of
  // the edge it is supposed to sit on whenever a margin is involved.
  RectangleType box{cmp.computed_rel[Axis::X], cmp.computed_rel[Axis::Y],
                    std::max(0.f, cmp.computed[Axis::X]) +
                        cmp.computed_margin[Axis::X],
                    std::max(0.f, cmp.computed[Axis::Y]) +
                        cmp.computed_margin[Axis::Y]};
  if (entity.has<HasUIModifiers>())
    box = entity.get<HasUIModifiers>().apply_modifier(box);
  // Scale rides along in apply_modifier and the ancestor steps, so the
  // amounts have to be scaled by whatever the box was scaled by. Reading the
  // ratio back off the box covers both without knowing which one applied.
  const float laid_out_w = std::max(0.f, cmp.computed[Axis::X]) +
                           cmp.computed_margin[Axis::X];
  const float laid_out_h = std::max(0.f, cmp.computed[Axis::Y]) +
                           cmp.computed_margin[Axis::Y];
  box = apply_ancestor_transform(entity, box);
  const float scale_x = laid_out_w > 0.f ? box.width / laid_out_w : 1.f;
  const float scale_y = laid_out_h > 0.f ? box.height / laid_out_h : 1.f;

  if (v.past_right > 0.f) {
    const float w = std::min(box.width, v.past_right * scale_x);
    if (w > 0.f && box.height > 0.f)
      out.push_back({{box.x + box.width - w, box.y, w, box.height}, false});
  }
  if (v.past_bottom > 0.f) {
    const float h = std::min(box.height, v.past_bottom * scale_y);
    // Stop short of the right stripe when both axes run over. Two translucent
    // reds stacked in the corner would read as a third, worse problem.
    const float w = v.past_right > 0.f
                        ? box.width - std::min(box.width, v.past_right * scale_x)
                        : box.width;
    if (h > 0.f && w > 0.f)
      out.push_back({{box.x, box.y + box.height - h, w, h}, true});
  }
  if (out.empty() && v.wrap) {
    constexpr float WRAP_BAR = 4.f;
    const float w = std::min(box.width, WRAP_BAR);
    if (w > 0.f && box.height > 0.f)
      out.push_back({{box.x, box.y, w, box.height}, false});
  }
  return out;
}

// Fixed red, not a theme colour. A theme is free to make its error colour
// tasteful, and a debug stripe that matches the app around it is one nobody
// notices, which is the problem this exists to solve. The fill stays
// translucent so the content under it is still readable; the edge marks where
// the parent stopped, which is the number the caller has to change.
inline constexpr Color LAYOUT_VIOLATION_FILL{255, 40, 40, 110};
inline constexpr Color LAYOUT_VIOLATION_EDGE{255, 40, 40, 255};
inline constexpr float LAYOUT_VIOLATION_EDGE_PX = 2.f;

// Paints one layer's violations after that layer's widgets, for the same
// reason the scrollbars go there: a stripe under the panel it belongs to
// wouldn't be visible, and a stripe over a modal on a higher layer would be
// lying about what's on screen.
//
// Deliberately unclipped. The overflow is usually inside something that clips
// -- a find bar, a panel with Overflow::Hidden -- and honouring that scissor
// would cut the stripe off exactly at the edge it exists to show you past.
// That's the one place this departs from how the widget itself draws.
template <typename InputAction, typename Draw>
void draw_layer_layout_violations(UIContext<InputAction> &context,
                                  size_t begin, size_t end, Draw draw) {
  // The context's theme, not the per-entity snapshot the colours read. A
  // snapshot is taken when the widget is built, so a debug key that flips the
  // flag after the screen was built wouldn't show anything until the next
  // rebuild, and the whole point of a runtime field is that it answers now.
  if (!context.theme.show_layout_violations)
    return;
  for (size_t index = begin; index < end; ++index) {
    const auto &cmd = context.render_cmds[index];
    auto owner = UICollectionHolder::getEntityForID(cmd.id);
    if (!owner.valid())
      continue;
    Entity &entity = owner.asE();
    if (!entity.has<UIComponent>() || is_hidden_for_render(entity))
      continue;
    const UIComponent &cmp = entity.get<UIComponent>();
    if (!cmp.was_rendered_to_screen || !cmp.layout_violation.any())
      continue;
    for (const auto &marked : layout_violation_stripes(entity)) {
      const RectangleType &stripe = marked.rect;
      draw(cmd, stripe, LAYOUT_VIOLATION_FILL);
      draw(cmd,
           marked.off_the_bottom
               ? RectangleType{stripe.x, stripe.y, stripe.width,
                               std::min(LAYOUT_VIOLATION_EDGE_PX, stripe.height)}
               : RectangleType{stripe.x, stripe.y,
                               std::min(LAYOUT_VIOLATION_EDGE_PX, stripe.width),
                               stripe.height},
           LAYOUT_VIOLATION_EDGE);
    }
  }
}

// One bevel, three painters. The immediate renderer, the batched one and
// the scrollbar used to each need these edges, and two copies had already
// drifted into separate functions with identical bodies; `emit(rect, color)`
// is the only part that actually differs. base_fill arrives with opacity
// already applied, because the mid tones derive from it.
template <typename Emit>
void emit_bevel(RectangleType rect, const BevelBorder &bevel,
                Color base_fill, float opacity, Emit emit) {
  if (!bevel.has_bevel())
    return;
  Color light = bevel.light_color;
  Color dark = bevel.dark_color;
  if (opacity < 1.0f) {
    light = colors::opacity_pct(light, opacity);
    dark = colors::opacity_pct(dark, opacity);
  }
  const Color mid_light = colors::lighten(base_fill, 0.35f);
  const Color mid_dark = colors::darken(base_fill, 0.35f);
  const bool raised = bevel.style == BevelStyle::Raised;
  const Color base_top_left = raised ? light : dark;
  const Color base_bottom_right = raised ? dark : light;
  const Color inner_top_left = raised ? mid_light : mid_dark;
  const Color inner_bottom_right = raised ? mid_dark : mid_light;
  const int layers = std::max(1, static_cast<int>(std::ceil(bevel.thickness)));
  for (int i = 0; i < layers; ++i) {
    const bool inner = i > 0;
    const Color top_left = inner ? inner_top_left : base_top_left;
    const Color bottom_right = inner ? inner_bottom_right : base_bottom_right;
    const float inset = static_cast<float>(i);
    const float w = rect.width - inset * 2.0f;
    const float h = rect.height - inset * 2.0f;
    if (w <= 0.0f || h <= 0.0f)
      break;
    emit({rect.x + inset, rect.y + inset, w, 1.0f}, top_left);
    emit({rect.x + inset, rect.y + inset, 1.0f, h}, top_left);
    emit({rect.x + inset, rect.y + inset + h - 1.0f, w, 1.0f}, bottom_right);
    emit({rect.x + inset + w - 1.0f, rect.y + inset, 1.0f, h}, bottom_right);
  }
}

// A scrollbar arrow as stacked 1px strips. Drawn, not a font glyph, so it
// cannot go missing from an atlas, and strips rather than a triangle
// primitive because the scrollbar pass speaks rectangles to both renderers
// -- and a stepped arrow is what classic chrome looked like anyway.
template <typename Emit>
void emit_scrollbar_arrow(RectangleType button, bool vertical,
                          bool toward_begin, bool pressed, Color color,
                          Emit emit) {
  const float side = std::min(button.width, button.height);
  const int rows = std::max(2, static_cast<int>(side * 0.28f));
  const float shift = pressed ? 1.f : 0.f;
  const float cx = button.x + button.width * 0.5f + shift;
  const float cy = button.y + button.height * 0.5f + shift;
  for (int i = 0; i < rows; ++i) {
    const float width = 1.f + 2.f * static_cast<float>(i);
    // i counts back from the tip, so the strip nearest the button's edge
    // is the single pixel and the base is the widest.
    const float along =
        (static_cast<float>(i) - (rows - 1) * 0.5f) *
        (toward_begin ? 1.f : -1.f);
    if (vertical)
      emit({cx - width * 0.5f, cy + along - 0.5f, width, 1.f}, color);
    else
      emit({cx + along - 0.5f, cy - width * 0.5f, 1.f, width}, color);
  }
}

template <typename InputAction, typename Draw, typename DrawGradient>
void draw_layer_scrollbars(UIContext<InputAction> &context, size_t begin,
                           size_t end, Draw draw,
                           DrawGradient draw_gradient) {
  for (size_t index = begin; index < end; ++index) {
    const auto &cmd = context.render_cmds[index];
    auto owner = UICollectionHolder::getEntityForID(cmd.id);
    if (!owner.valid()) continue;
    Entity &entity = owner.asE();
    if (!entity.has<HasScrollView>() || !entity.has<UIComponent>()) continue;
    const auto &cmp = entity.get<UIComponent>();
    if (!cmp.was_rendered_to_screen || detail::is_hidden_for_render(entity)) continue;
    const auto &scroll = entity.get<HasScrollView>();
    // Ride an outer view's scroll the same way the frame around us does.
    const RectangleType view = detail::apply_ancestor_transform(entity, cmp.rect());
    const auto metrics = scrollbar_metrics(
        scroll, cmp.resolved_scaling_mode, context.screen_height,
        context.theme.ui_scale);
    const auto [has_clip, clip] = detail::compute_intersected_clip_rect(entity);
    const Theme &theme = theme_for(entity, context.theme);
    float opacity = detail::compute_effective_opacity(entity);
    // The fade goes under the bar and over the content, which is why it
    // lives in this pass: it is the only one that runs after a layer's
    // children. Only an edge still hiding something fades, so reaching the
    // bottom removes the bottom gradient instead of dimming the last row.
    {
      const float fade = resolve_to_pixels(scroll.scroll_edge_fade,
                                           context.screen_height,
                                           cmp.resolved_scaling_mode, 1.f);
      if (fade > 0.f) {
        const auto solid = colors::opacity_pct(
            scroll.scroll_edge_fade_color.value_or(
                theme.from_usage(Theme::Usage::Background)),
            opacity);
        const ColorType clear{solid.r, solid.g, solid.b, 0};
        const auto band = [&](bool vertical, bool near_edge) {
          const float extent = vertical ? view.height : view.width;
          const float size = std::min(fade, extent);
          if (size <= 0.f) return;
          const RectangleType rect =
              vertical ? RectangleType{view.x,
                                       near_edge ? view.y
                                                 : view.y + view.height - size,
                                       view.width, size}
                       : RectangleType{near_edge ? view.x
                                                 : view.x + view.width - size,
                                       view.y, size, view.height};
          draw_gradient(cmd, rect, near_edge ? solid : clear,
                        near_edge ? clear : solid, !vertical, has_clip, clip);
        };
        if (scroll.vertical_enabled && scroll.needs_scroll_y()) {
          if (scroll.scroll_offset.y > 0.5f) band(true, true);
          if (scroll.scroll_offset.y < scroll.bottom_offset() - 0.5f)
            band(true, false);
        }
        if (scroll.horizontal_enabled && scroll.needs_scroll_x()) {
          if (scroll.scroll_offset.x > 0.5f) band(false, true);
          if (scroll.scroll_offset.x < scroll.right_offset() - 0.5f)
            band(false, false);
        }
      }
    }
    // The edge fade above is content, so it paints even when no bar does.
    // One alpha then covers both axes and both renderers, and a resting
    // WhileActive bar costs no draws at all.
    const float bar_alpha = scrollbar_alpha(scroll, theme);
    if (bar_alpha <= 0.f) continue;
    opacity *= bar_alpha;
    const auto draw_axis = [&](bool vertical) {
      const bool hovered = vertical ? scroll.scrollbar_hovered_vertical
                                    : scroll.scrollbar_hovered_horizontal;
      ScrollbarMetrics drawn = metrics;
      if (hovered)
        drawn.thickness = metrics.hover_thickness;
      const auto geometry =
          scrollbar_geometry(scroll, view, vertical, drawn);
      if (!geometry.visible) return;
      const auto track = colors::opacity_pct(scroll.scrollbar_track_color.value_or(
          theme.from_usage(scroll.scrollbar_track_usage)), opacity);
      const auto thumb = colors::opacity_pct(scroll.scrollbar_thumb_color.value_or(
          theme.from_usage(scroll.scrollbar_thumb_usage)), opacity);
      // Every colour below carries the same opacity, so a bar that fades
      // (#682's WhileActive multiplies it in here) fades as one assembly
      // instead of leaving its bevels behind at full strength.
      // Marks last, in vector order, so a hit under the thumb stays
      // visible and a later mark wins an overlap. They ride the same clip
      // and opacity as the rest of the bar.
      const auto marks = [&] {
        for (const auto &mark : scroll.scroll_marks)
          if (const auto r = scroll_mark_rect(mark, scroll, vertical, geometry))
            draw(cmd, *r, colors::opacity_pct(mark.color, opacity), has_clip,
                 clip, false);
      };
      const bool classic = scroll.scrollbar_bevel.has_value() ||
                           scroll.scrollbar_track_bevel.has_value() ||
                           geometry.has_arrow_buttons();
      if (!classic) {
        // Fully rounded: at 6px wide that is a capsule, which reads as a bar.
        draw(cmd, geometry.track, track, has_clip, clip, true);
        draw(cmd, geometry.thumb, thumb, has_clip, clip, true);
        marks();
        return;
      }
      const auto rect = [&](RectangleType r, Color c) {
        draw(cmd, r, c, has_clip, clip, false);
      };
      const auto dressed = [&](RectangleType r, Color fill,
                               const std::optional<BevelBorder> &bevel,
                               bool pressed = false) {
        rect(r, fill);
        if (!bevel)
          return;
        BevelBorder b = *bevel;
        if (pressed)
          b.style = b.style == BevelStyle::Raised ? BevelStyle::Sunken
                                                  : BevelStyle::Raised;
        detail::emit_bevel(r, b, fill, opacity, rect);
      };
      dressed(geometry.track, track, scroll.scrollbar_track_bevel);
      dressed(geometry.thumb, thumb, scroll.scrollbar_bevel);
      marks();
      if (!geometry.has_arrow_buttons())
        return;
      const auto arrow = colors::opacity_pct(
          scroll.scrollbar_arrow_color.value_or(
              theme.from_usage(Theme::Usage::DarkFont)),
          opacity);
      const float content =
          vertical ? scroll.content_size.y : scroll.content_size.x;
      const float extent = vertical ? view.height : view.width;
      const float offset =
          vertical ? scroll.scroll_offset.y : scroll.scroll_offset.x;
      for (const int end : {-1, 1}) {
        const RectangleType button =
            end < 0 ? geometry.begin_button : geometry.end_button;
        // Sunk only while the pointer is still on it: dragging off a held
        // button stops the repeat (the drag system checks the same rect),
        // and a button that stayed sunk would be claiming otherwise.
        const bool pressed =
            scroll.scrollbar_arrow_held == end &&
            scroll.scrollbar_arrow_vertical == vertical &&
            context.mouse.pos.x >= button.x &&
            context.mouse.pos.x <= button.x + button.width &&
            context.mouse.pos.y >= button.y &&
            context.mouse.pos.y <= button.y + button.height;
        dressed(button, thumb, scroll.scrollbar_bevel, pressed);
        const bool at_limit =
            end < 0 ? offset <= 0.f : offset >= std::max(0.f, content - extent);
        detail::emit_scrollbar_arrow(
            button, vertical, end < 0, pressed,
            at_limit ? colors::opacity_pct(arrow, 0.35f) : arrow, rect);
      }
    };
    if (scroll.vertical_enabled) draw_axis(true);
    if (scroll.horizontal_enabled) draw_axis(false);
  }
}

}

template <typename InputAction>
struct RenderDebugAutoLayoutRoots : SystemWithUIContext<AutoLayoutRoot> {
  InputAction toggle_action;
  bool enabled = false;
  float enableCooldown = 0.f;
  float enableCooldownReset = 0.2f;

  UIContext<InputAction> *context;

  int level = 0;
  int indent = 0;
  EntityID isolated_id = -1;
  bool isolate_enabled = false;
  enum struct IsolationMode { NodeOnly, NodeAndDescendants };
  IsolationMode isolation_mode = IsolationMode::NodeOnly;
  UIEntityMappingCache *cache = nullptr;

  float fontSize = 20.0f;

  RenderDebugAutoLayoutRoots(InputAction toggle_kp) : toggle_action(toggle_kp) {
    this->include_derived_children = true;
  }

  virtual ~RenderDebugAutoLayoutRoots() {}

  virtual bool should_run(float dt) override {
    // Don't run if cache singleton doesn't exist yet
    if (!EntityHelper::get_singleton_cmp<UIEntityMappingCache>()) {
      return false;
    }

    enableCooldown -= dt;

    if (enableCooldown < 0) {
      enableCooldown = enableCooldownReset;
      input::PossibleInputCollector inpc = input::get_input_collector();
      for (auto &actions_done : inpc.inputs()) {
        if (static_cast<InputAction>(actions_done.action) == toggle_action) {
          enabled = !enabled;
          break;
        }
      }
    }
    return enabled;
  }

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();

    // Get cached entity mapping
    this->cache = EntityHelper::get_singleton_cmp<UIEntityMappingCache>();

    draw_text(fmt::format("mouse({}, {})", this->context->mouse.pos.x,
                          this->context->mouse.pos.y)
                  .c_str(),
              0.0f, 0.0f, fontSize,
              this->context->theme.from_usage(Theme::Usage::Font));

    // starting at 1 to avoid the mouse text
    this->level = 1;
    this->indent = 0;
  }

  bool is_descendant_of_isolated(const Entity &entity) const {
    if (!isolate_enabled)
      return false;
    if (entity.id == isolated_id)
      return false;
    EntityID current_id = entity.id;
    int guard = 0;
    while (guard < 64) {
      OptEntity opt_cur = UICollectionHolder::getEntityForID(current_id);
      if (!opt_cur.valid() || !opt_cur.asE().has<UIComponent>())
        break;
      const UIComponent &cur_cmp = opt_cur.asE().get<UIComponent>();
      if (cur_cmp.parent < 0)
        break;
      if (cur_cmp.parent == isolated_id)
        return true;
      current_id = cur_cmp.parent;
      ++guard;
    }
    return false;
  }

  void render_me(const Entity &entity) {
    const UIComponent &cmp = entity.get<UIComponent>();

    const float x = 10 * indent;
    const float y = (fontSize * level) + fontSize / 2.f;

    std::string component_name = "Unknown";
    if (entity.has<UIComponentDebug>()) {
      const auto &cmpdebug = entity.get<UIComponentDebug>();
      component_name = cmpdebug.name();
    }

    const std::string widget_str = fmt::format(
        "{:03} (x{:05.2f} y{:05.2f}) w{:05.2f}xh{:05.2f} {}", (int)entity.id,
        cmp.x(), cmp.y(), cmp.rect().width, cmp.rect().height, component_name);

    auto *debug_fm = EntityHelper::get_singleton_cmp<FontManager>();
    const Font debug_font =
        debug_fm ? debug_fm->get_active_font() : get_default_font();
    const float text_width =
        measure_text(debug_font, widget_str.c_str(), fontSize, 1.f).x;
    const Rectangle debug_label_location =
        Rectangle{x, y, text_width, fontSize};

    const bool is_hovered =
        is_mouse_inside(this->context->mouse.pos, debug_label_location);
    bool show = true;
    if (isolate_enabled) {
      if (entity.id == isolated_id) {
        show = true;
      } else if (isolation_mode == IsolationMode::NodeAndDescendants) {
        show = is_descendant_of_isolated(entity);
      } else {
        show = false;
      }
    }
    const bool hidden = !show;

    const auto color_or_hidden = [hidden](Color c) {
      return hidden ? colors::opacity_pct(c, 0.f) : c;
    };

    if (is_hovered) {
      draw_rectangle_outline(cmp.rect(),
                             color_or_hidden(this->context->theme.from_usage(
                                 Theme::Usage::Error)));
      draw_rectangle_outline(cmp.bounds(), color_or_hidden(colors::UI_BLACK));
      draw_rectangle(debug_label_location, color_or_hidden(colors::UI_BLUE));
    } else {
      draw_rectangle(debug_label_location, color_or_hidden(colors::UI_BLACK));
    }

    Color baseText = this->context->is_hot(entity.id)
                         ? this->context->theme.from_usage(Theme::Usage::Error)
                         : this->context->theme.from_usage(Theme::Usage::Font);
    draw_text_ex(debug_font, widget_str.c_str(), Vector2Type{x, y}, fontSize,
                 1.f, color_or_hidden(baseText));

    const bool left_released = input::is_mouse_button_released(0);
    const bool right_released = input::is_mouse_button_released(1);
    if (is_hovered && (left_released || right_released)) {
      IsolationMode new_mode = left_released ? IsolationMode::NodeAndDescendants
                                             : IsolationMode::NodeOnly;
      if (isolate_enabled && isolated_id == entity.id &&
          isolation_mode == new_mode) {
        isolate_enabled = false;
        isolated_id = -1;
      } else {
        isolate_enabled = true;
        isolated_id = entity.id;
        isolation_mode = new_mode;
      }
    }
  }

  void render(const Entity &entity) {
    const UIComponent &cmp = entity.get<UIComponent>();
    if (cmp.should_hide)
      return;

    if (cmp.was_rendered_to_screen) {
      render_me(entity);
      level++;
    }

    indent++;
    for (EntityID child : cmp.children) {
      render(cache->to_ent(child));
    }
    indent--;
  }

  virtual void for_each_with_derived(Entity &entity, UIComponent &,
                                     AutoLayoutRoot &, float) {
    render(entity);
    level += 2;
    indent = 0;
  }
};

inline unsigned char glow_layer_alpha(unsigned char base_a, float fall,
                                     int layers) {
  return static_cast<unsigned char>(
      std::min(255.f, static_cast<float>(base_a) * (fall + 0.08f) * 2.f /
                          static_cast<float>(layers)));
}

// One glow-layer schedule shared by the immediate and batched renderers:
// layer count, spread and per-layer alpha. Callers only choose the sink.
template <typename Fn>
void for_each_glow_layer(const Glow &glow, RectangleType draw_rect,
                         float effective_opacity, Fn &&fn) {
  if (glow.radius <= 0.f || glow.color.a == 0)
    return;
  Color base = glow.color;
  if (effective_opacity < 1.0f)
    base.a = static_cast<unsigned char>(base.a * effective_opacity);
  const int layers =
      std::max(4, std::min(static_cast<int>(glow.radius / 2.f), 10));
  for (int i = layers; i >= 1; --i) {
    const float t = static_cast<float>(i) / static_cast<float>(layers);
    const float spread = glow.radius * t;
    const float fall = (1.f - t) * (1.f - t);
    Color layer = base;
    layer.a = glow_layer_alpha(base.a, fall, layers);
    fn(RectangleType{draw_rect.x - spread, draw_rect.y - spread,
                     draw_rect.width + spread * 2.f,
                     draw_rect.height + spread * 2.f},
       layer);
  }
}

inline void draw_radial_glow(Vector2Type center, float radius_x,
                             float radius_y, Color color, int rings = 10) {
  if (radius_x <= 0.f || radius_y <= 0.f || color.a == 0)
    return;
  rings = std::max(1, rings);
  for (int i = rings; i >= 1; --i) {
    const float frac = static_cast<float>(i) / static_cast<float>(rings);
    const float fall = (1.f - frac) * (1.f - frac);
    Color layer = color;
    layer.a = glow_layer_alpha(color.a, fall, rings);
    draw_ellipse(static_cast<int>(center.x), static_cast<int>(center.y),
                 radius_x * frac, radius_y * frac, layer);
  }
}

template <typename InputAction>
struct RenderImm : System<UIContext<InputAction>, FontManager> {
  RenderImm() : System<UIContext<InputAction>, FontManager>() {
    this->include_derived_children = true;
  }

  void render_shadow(const Entity &entity, RectangleType draw_rect,
                     const std::bitset<4> &corner_settings,
                     float effective_opacity, float roundness = 0.5f,
                     int segments = 8) {
    if (!entity.has<HasShadow>())
      return;

    const Shadow &shadow = entity.get<HasShadow>().shadow;
    Color shadow_color = shadow.color;
    if (effective_opacity < 1.0f) {
      shadow_color.a =
          static_cast<unsigned char>(shadow_color.a * effective_opacity);
    }

    if (shadow.style == ShadowStyle::Hard) {
      // Hard shadow: single offset rectangle
      RectangleType shadow_rect = {draw_rect.x + shadow.offset_x,
                                   draw_rect.y + shadow.offset_y,
                                   draw_rect.width, draw_rect.height};
      if (corner_settings.any()) {
        draw_rectangle_rounded(shadow_rect, roundness, segments, shadow_color,
                               corner_settings);
      } else {
        draw_rectangle(shadow_rect, shadow_color);
      }
    } else {
      // Soft shadow: layered rectangles for blur effect
      int layers = static_cast<int>(shadow.blur_radius / 2.0f);
      layers = std::max(3, std::min(layers, 8)); // Clamp between 3-8 layers

      for (int i = layers; i >= 0; --i) {
        float spread = shadow.blur_radius *
                       (static_cast<float>(i) / static_cast<float>(layers));
        float alpha_factor =
            1.0f - (static_cast<float>(i) / static_cast<float>(layers + 1));

        RectangleType shadow_rect = {
            draw_rect.x + shadow.offset_x - spread * 0.5f,
            draw_rect.y + shadow.offset_y - spread * 0.5f,
            draw_rect.width + spread, draw_rect.height + spread};

        Color layer_color = shadow_color;
        layer_color.a = static_cast<unsigned char>(
            static_cast<float>(shadow_color.a) * alpha_factor *
            (1.0f / static_cast<float>(layers)));

        if (corner_settings.any()) {
          draw_rectangle_rounded(shadow_rect, roundness, segments, layer_color,
                                 corner_settings);
        } else {
          draw_rectangle(shadow_rect, layer_color);
        }
      }
    }
  }

  // Rotation is already applied by render_me's push_rotation.
  void render_glow(const Entity &entity, RectangleType draw_rect,
                   const std::bitset<4> &corner_settings,
                   float effective_opacity, float roundness = 0.5f,
                   int segments = 8) {
    if (!entity.has<HasGlow>())
      return;
    for_each_glow_layer(entity.get<HasGlow>().glow, draw_rect,
                        effective_opacity,
                        [&](RectangleType rect, Color layer) {
                          if (corner_settings.any()) {
                            draw_rectangle_rounded(rect, roundness, segments,
                                                   layer, corner_settings);
                          } else {
                            draw_rectangle(rect, layer);
                          }
                        });
  }

  void render_nine_slice(const Entity &entity, RectangleType draw_rect,
                         float effective_opacity) {
    if (!entity.has<HasNineSliceBorder>())
      return;

    const NineSliceBorder &nine_slice =
        entity.get<HasNineSliceBorder>().nine_slice;
    Color tint = nine_slice.tint;
    if (effective_opacity < 1.0f) {
      tint.a = static_cast<unsigned char>(tint.a * effective_opacity);
    }

    draw_texture_npatch(nine_slice.texture, draw_rect, nine_slice.left,
                        nine_slice.top, nine_slice.right, nine_slice.bottom,
                        tint);
  }

  void render_circular_progress(const Entity &entity, RectangleType draw_rect,
                                float effective_opacity) {
    if (!entity.has<HasCircularProgressState>()) {
      return;
    }

    const HasCircularProgressState &state =
        entity.get<HasCircularProgressState>();

    // Calculate center and radius from the draw_rect
    const float centerX = rect::center(draw_rect).x;
    const float centerY = rect::center(draw_rect).y;
    float outerRadius = std::min(draw_rect.width, draw_rect.height) / 2.0f;
    float innerRadius = outerRadius - state.thickness;
    if (innerRadius < 0.0f)
      innerRadius = 0.0f;

    // Apply opacity to colors
    Color track_color = state.track_color;
    Color fill_color = state.fill_color;
    if (effective_opacity < 1.0f) {
      track_color = colors::opacity_pct(track_color, effective_opacity);
      fill_color = colors::opacity_pct(fill_color, effective_opacity);
    }

    // Calculate segments based on radius for smoothness
    int segments = std::max(32, static_cast<int>(outerRadius * 0.5f));

    // Draw background track (full circle)
    draw_ring(centerX, centerY, innerRadius, outerRadius, segments,
              track_color);

    // Draw progress fill (arc from start_angle)
    if (state.value > 0.001f) {
      float end_angle = state.start_angle + (state.value * 360.0f);
      draw_ring_segment(centerX, centerY, innerRadius, outerRadius,
                        state.start_angle, end_angle, segments, fill_color);
    }
  }

  void render_bevel(const Entity &entity, RectangleType draw_rect,
                    float effective_opacity) {
    if (!entity.has<HasBevelBorder>())
      return;
    Color base_fill = entity.has<HasColor>()
                          ? entity.get<HasColor>().color()
                          : colors::UI_WHITE;
    if (effective_opacity < 1.0f)
      base_fill = colors::opacity_pct(base_fill, effective_opacity);
    detail::emit_bevel(
        draw_rect, entity.get<HasBevelBorder>().bevel, base_fill,
        effective_opacity,
        [](RectangleType r, Color c) { draw_rectangle(r, c); });
  }

  void render_me(UIContext<InputAction> &context, FontManager &font_manager,
                 Entity &entity) {
    // Defensive check: entity must have UIComponent
    if (!entity.has<UIComponent>())
      return;
    const UIComponent &cmp = entity.get<UIComponent>();
    const float effective_opacity = detail::compute_effective_opacity(entity);
    RectangleType draw_rect = detail::snap_origin(
        cmp.rect(), cmp.resolved_scaling_mode, context.theme.ui_scale);
    if (entity.has<HasUIModifiers>())
      draw_rect = entity.get<HasUIModifiers>().apply_modifier(draw_rect);
    const auto world = detail::resolve_world_transform(entity, draw_rect);
    draw_rect = world.rect;
    float rotation = world.rotation;

    auto corner_settings = entity.has<HasRoundedCorners>()
                               ? entity.get<HasRoundedCorners>().get()
                               : std::bitset<4>().reset();
    float roundness =
        entity.has<HasRoundedCorners>()
            ? resolve_roundness(entity.get<HasRoundedCorners>().radius_px,
                                entity.get<HasRoundedCorners>().roundness, draw_rect)
            : 0.5f;
    int segments = entity.has<HasRoundedCorners>()
                       ? entity.get<HasRoundedCorners>().segments
                       : 8;

    const Vector2Type rot_center = world.rot_center;
    float centerX = rot_center.x;
    float centerY = rot_center.y;
    push_rotation(centerX, centerY, rotation);

    // Draw shadow first (behind the element)
    render_shadow(entity, draw_rect, corner_settings, effective_opacity,
                  roundness, segments);
    render_glow(entity, draw_rect, corner_settings, effective_opacity,
                roundness, segments);

    // Custom draw (behind): drawn before the widget's own fill.
    if (entity.has<HasOnDraw>() && entity.get<HasOnDraw>().bg)
      entity.get<HasOnDraw>().bg(RenderPrimitive::DrawContext{
          draw_rect,
          cmp.resolved_scaling_mode == ScalingMode::Adaptive
              ? context.theme.ui_scale
              : 1.f});

    if (const auto fill =
            detail::gradient_fill_for(context, entity, effective_opacity)) {
      // The fill rect and corners a flat fill gets, background inset
      // included: the gradient is the fill, not a rectangle near it.
      const RectangleType rect = detail::fill_rect_for(entity, draw_rect);
      if (fill->inner_stops.empty())
        draw_rectangle_rounded_gradient(rect, roundness, segments,
                                        corner_settings, fill->from, fill->to,
                                        fill->horizontal);
      else
        draw_rectangle_rounded_gradient(rect, roundness, segments,
                                        corner_settings, fill->stops(),
                                        fill->horizontal);
    }
    if (entity.has<HasColor>() && !entity.has<HasGradient>()) {
      Color col = entity.template get<HasColor>().color();

      // In FollowsMostRecentInput the ring is the only highlight, so skip the
      // hover fill entirely (mouse and keyboard render identically).
      if (context.theme.highlight_mode == HighlightMode::Split &&
          context.is_hot(entity.id) &&
          !entity.template get<HasColor>().skip_hover_override) {
        col = entity.template get<HasColor>().hover_bg();
      }

      if (effective_opacity < 1.0f) {
        col = colors::opacity_pct(col, effective_opacity);
      }

      if (col.a > 0) {
        draw_rectangle_rounded(detail::fill_rect_for(entity, draw_rect),
                               roundness, segments, col, corner_settings);
      }
    }

    detail::for_each_line(
        entity, draw_rect, effective_opacity,
        [](Vector2Type from, Vector2Type to, float thickness, Color color) {
          draw_line_ex(from, to, thickness, color);
        });

    // Over the fill: filled panel art would otherwise be hidden by it, and a
    // transparent-center border still lets the fill show through.
    if (entity.has<HasNineSliceBorder>()) {
      render_nine_slice(entity, draw_rect, effective_opacity);
    }

    render_bevel(entity, draw_rect, effective_opacity);

    // Render circular progress if present (uses ring primitives instead of
    // rectangles)
    render_circular_progress(entity, draw_rect, effective_opacity);

    if (entity.has<HasBorder>()) {
      Border border = entity.template get<HasBorder>().border;
      for (auto *side : {&border.top, &border.right, &border.bottom, &border.left}) {
        side->thickness = pixels(resolve_to_pixels(side->thickness, context.screen_height,
            cmp.resolved_scaling_mode, context.theme.ui_scale));
      }
      if (border.has_border()) {
        // Draw a dashed run of small rects along a side rect. Orientation is
        // inferred from aspect: wider-than-tall = horizontal, else vertical.
        // ponytail: dotted ignores rounded corners (four straight dashed
        // sides).
        auto draw_dashed = [&](float sx, float sy, float sw, float sh,
                               float thickness, Color c) {
          float dash = std::max(1.0f, thickness * 2.0f);
          float gap_len = std::max(1.0f, thickness * 2.0f);
          float step = dash + gap_len;
          bool horizontal = sw >= sh;
          float len = horizontal ? sw : sh;
          for (float pos = 0.0f; pos < len; pos += step) {
            float seg = std::min(dash, len - pos);
            if (horizontal)
              draw_rectangle(RectangleType{sx + pos, sy, seg, sh}, c);
            else
              draw_rectangle(RectangleType{sx, sy + pos, sw, seg}, c);
          }
        };
        if (auto stroke = detail::border_stroke(border, roundness, corner_settings)) {
          const auto &[edge, side] = *stroke;
          draw_uniform_border(draw_rect, roundness, segments, corner_settings,
                              side.thickness.value, colors::opacity_pct(side.color, effective_opacity), edge);
        } else {
          // Per-side (and uniform-dotted) border rendering
          float x = draw_rect.x, y = draw_rect.y;
          float w = draw_rect.width, h = draw_rect.height;
          auto draw_side = [&](const BorderSide &side, float sx, float sy,
                               float sw, float sh) {
            if (!side.has_border())
              return;
            Color c = side.color;
            if (effective_opacity < 1.0f)
              c = colors::opacity_pct(c, effective_opacity);
            if (side.style == BorderStyle::Dotted)
              draw_dashed(sx, sy, sw, sh, side.thickness.value, c);
            else
              draw_rectangle(RectangleType{sx, sy, sw, sh}, c);
          };
          float tt = border.top.thickness.value;
          float bt = border.bottom.thickness.value;
          float lt = border.left.thickness.value;
          float rt = border.right.thickness.value;
          draw_side(border.top, x, y, w, tt);
          draw_side(border.bottom, x, y + h - bt, w, bt);
          draw_side(border.left, x, y + tt, lt, h - tt - bt);
          draw_side(border.right, x + w - rt, y + tt, rt, h - tt - bt);
        }
      }
    }

    if (entity.has<HasCheckboxMark>()) {
      render_checkbox_mark(draw_rect, entity.get<HasLabel>(), detail::theme_for(entity, context.theme),
                           effective_opacity, draw_line_ex);
    } else if (entity.has<HasLabel>()) {
      const HasLabel &hasLabel = entity.get<HasLabel>();
      warn_ignored_label_padding(entity, cmp);
      Color font_col = detail::resolve_label_color(hasLabel, detail::theme_for(entity, context.theme));

      if (effective_opacity < 1.0f) {
        font_col = colors::opacity_pct(font_col, effective_opacity);
      }

      // Prepare text stroke with opacity applied if needed
      std::optional<TextStroke> stroke = hasLabel.text_stroke;
      if (stroke.has_value() && effective_opacity < 1.0f) {
        stroke->color = colors::opacity_pct(stroke->color, effective_opacity);
      }

      const TextEffects effects =
          detail::effects_with_opacity(hasLabel, effective_opacity);

      // No nine-slice inset here: component_init already put the slice into
      // text_inset, which position_text applies. Subtracting it again left a
      // 70px box with a 16px slice only 6px of room for a 15px font.
      RectangleType text_rect = draw_rect;

      // TODO: unify this font-size resolution with the batched path
      // (see position_text_ex call ~100 lines below) so they don't diverge.
      float explicit_fs = 0.f;
      if (cmp.font_size_explicitly_set) {
        const auto &theme = imm::ThemeDefaults::get().theme;
        explicit_fs = resolve_font_size(cmp.font_size, context.screen_height,
                                        cmp.resolved_scaling_mode, theme.ui_scale,
                                        theme.text_scale);
      }
      const float label_line_h = detail::resolved_line_height(
          hasLabel, cmp, context.screen_height);

      const Vector2Type immediate_inset =
          resolve_text_inset(detail::theme_for(entity, context.theme), hasLabel.text_inset);

      RectangleType label_rect = detail::apply_text_offset(
          text_rect, hasLabel.alignment, hasLabel.text_x_offset,
          hasLabel.text_y_offset);
      // Same own-box clip as the batched path: a label is scissored to
      // its box (intersected with any ancestor clip, restored after),
      // so over-long text cannot spill over neighbours. Rotated labels
      // are exempt: an axis-aligned scissor would cut their corners.
      RectangleType label_clip =
          detail::label_clip_rect(text_rect, effects, stroke);
      std::optional<RectangleType> ancestor_clip;
      auto [has_clip, clip_rect] =
          detail::compute_intersected_clip_rect(entity);
      if (has_clip) {
        ancestor_clip = clip_rect;
        label_clip = detail::intersect_rects(label_clip, clip_rect);
      }
      const bool clip_label = rotation == 0.f && label_clip.width > 0.f &&
                              label_clip.height > 0.f;
      if (clip_label)
        begin_scissor_mode(static_cast<int>(label_clip.x),
                           static_cast<int>(label_clip.y),
                           static_cast<int>(label_clip.width),
                           static_cast<int>(label_clip.height));
      if (entity.has<HasSelectableText>()) {
        const std::string sel_font = cmp.resolved_font_name();
        const float sel_fs =
            explicit_fs > 0.f
                ? explicit_fs
                : position_text_ex(font_manager, hasLabel.label, label_rect,
                                   hasLabel.alignment, immediate_inset,
                                   explicit_fs, hasLabel.letter_spacing,
                                   hasLabel.text_overflow, false, label_line_h,
                                   effects)
                      .rect.height;
        const float sel_lh =
            label_line_h > 0.f
                ? label_line_h
                : measure_text_line("Ag", sel_font, sel_fs,
                                    1.f + hasLabel.letter_spacing)
                      .y;
        paint_label_text_selection(
            context, entity, hasLabel, cmp, label_rect.x + immediate_inset.x,
            label_rect.y, label_rect.height,
            std::max(0.f, label_rect.width - 2.f * immediate_inset.x),
            hasLabel.text_overflow == TextOverflow::Wrap && explicit_fs > 0.f
                ? std::max(0.f, label_rect.width - 2.f * immediate_inset.x)
                : 1e9f,
            sel_fs, sel_lh,
            [](const RectangleType &r, Color c) { draw_rectangle(r, c); });
      }
      // Without this branch with_styled_label is a no-op here, so the same
      // UI renders differently depending on `use_batched`.
      if (!hasLabel.spans.empty()) {
        entity.get<HasLabel>().truncated = draw_runs_in_rect(
            font_manager, hasLabel.spans, label_rect, hasLabel.alignment,
            SHOW_TEXT_OVERFLOW_DEBUG, stroke, std::nullopt, rotation, centerX,
            centerY, hasLabel.text_overflow, hasLabel.letter_spacing,
            explicit_fs, hasLabel.label, immediate_inset, false, label_line_h,
            effects);
      } else {
        entity.get<HasLabel>().truncated = draw_text_in_rect(
            font_manager, hasLabel.label.c_str(), label_rect, hasLabel.alignment,
            font_col, SHOW_TEXT_OVERFLOW_DEBUG, stroke, std::nullopt, rotation,
            centerX, centerY, hasLabel.text_overflow, hasLabel.letter_spacing,
            explicit_fs, true, immediate_inset, false, label_line_h, effects);
      }
      if (clip_label) {
        if (ancestor_clip)
          begin_scissor_mode(static_cast<int>(ancestor_clip->x),
                             static_cast<int>(ancestor_clip->y),
                             static_cast<int>(ancestor_clip->width),
                             static_cast<int>(ancestor_clip->height));
        else
          end_scissor_mode();
      }
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
      detail::register_label_for_testing(entity, hasLabel.label, label_rect,
                                         context.screen_width, context.screen_height);
#endif
    }

    if (entity.has<texture_manager::HasTexture>()) {
      const texture_manager::HasTexture &texture =
          entity.get<texture_manager::HasTexture>();
      const Color tex_col = detail::resolve_image_tint(entity, effective_opacity);
      draw_texture_in_rect(texture.texture, draw_rect, texture.alignment,
                           tex_col);
    } else if (entity.has<ui::HasImage>()) {
      const ui::HasImage &img = entity.get<ui::HasImage>();
      texture_manager::Rectangle src =
          img.source_rect.value_or(texture_manager::Rectangle{
              0.0f, 0.0f, (float)img.texture.width, (float)img.texture.height});

      // Scale to fit height of rect
      float scale = src.height / draw_rect.height;
      Vector2Type size = {src.width / scale, src.height / scale};
      Vector2Type location =
          position_texture(img.texture, size, draw_rect, img.alignment);

      const Color img_col = detail::resolve_image_tint(entity, effective_opacity);
      texture_manager::draw_texture_pro(img.texture, src,
                                        RectangleType{
                                            .x = location.x,
                                            .y = location.y,
                                            .width = size.x,
                                            .height = size.y,
                                        },
                                        size, 0.f, img_col,
                                        img.filter.value_or(-1));
    }

    // Custom draw (on top): drawn after all of the widget's own primitives.
    if (entity.has<HasOnDraw>() && entity.get<HasOnDraw>().fg)
      entity.get<HasOnDraw>().fg(RenderPrimitive::DrawContext{
          draw_rect,
          cmp.resolved_scaling_mode == ScalingMode::Adaptive
              ? context.theme.ui_scale
              : 1.f});

    pop_rotation();
  }

  void render(UIContext<InputAction> &context, FontManager &font_manager,
              Entity &entity) {
    if (detail::is_hidden_for_render(entity)) return;
    if (entity.has<HasDragPreview>()) {
      detail::draw_drag_preview(entity, [&](Entity &source) { render(context, font_manager, source); });
      return;
    }
    // Defensive check: entity must have UIComponent
    if (!entity.has<UIComponent>())
      return;
    const UIComponent &cmp = entity.get<UIComponent>();
    if (cmp.font_name != UIComponent::UNSET_FONT) {
      font_manager.set_active(
          font_manager.resolve_weighted(cmp.font_name, cmp.font_weight));
    }

    bool needs_scissor = false;
    auto [has_clip, clip_rect] =
        detail::compute_intersected_clip_rect(entity);
    if (has_clip) {
      // Off-screen cull: if this entity is entirely outside its clip
      // viewport, skip drawing it. Scrolled-away rows (e.g. the thousands of
      // diff lines in a long diff) no longer pay text-shaping + draw cost
      // every frame — only the visible slice does. Children carry their own
      // render_cmds and are culled the same way, so returning here is safe.
      // Use the same scroll-adjusted rect render_me draws with, so the
      // intersection is against where the row actually paints on screen.
      // Skip the cull for modifier-transformed elements — their painted rect
      // is offset by apply_modifier() (translate/rotate) which we don't model
      // here, so culling on the untransformed rect could wrongly drop them.
      if (!entity.has<HasUIModifiers>()) {
        const RectangleType er = detail::apply_ancestor_transform(entity, cmp.rect());
        RectangleType vis = detail::intersect_rects(er, clip_rect);
        if (vis.width <= 0.0f || vis.height <= 0.0f)
          return;
      }
      begin_scissor_mode(static_cast<int>(clip_rect.x),
                         static_cast<int>(clip_rect.y),
                         static_cast<int>(clip_rect.width),
                         static_cast<int>(clip_rect.height));
      needs_scissor = true;
    }

    // Update scroll view content size before rendering (after layout is done)
    if (entity.has<HasScrollView>()) {
      detail::update_scroll_view_content_size(entity);
    }

    if (entity.has_any<HasColor, HasGradient, HasLine, HasLabel, HasBorder,
                       HasNineSliceBorder, HasBevelBorder, ui::HasImage,
                       texture_manager::HasTexture, FocusClusterRoot, HasOnDraw,
                       HasCircularProgressState, HasScrollView>() ||
        context.visual_focus_id == entity.id) {
      const bool shaded = entity.has<HasShader>() && entity.get<HasShader>().shader &&
                          entity.get<HasShader>().shader->id != 0;
      if (shaded)
        ::afterhours::begin_shader_mode(*entity.get<HasShader>().shader);
      std::optional<blend_scope> blend;
      if (entity.has<HasBlend>())
        blend.emplace(entity.get<HasBlend>().mode);
      render_me(context, font_manager, entity);
      blend.reset();
      if (shaded)
        ::afterhours::end_shader_mode();
    }

    if (needs_scissor) {
      end_scissor_mode();
    }

    // NOTE: i dont think we need this TODO
    // for (EntityID child : cmp.children) {
    // render(context, font_manager, AutoLayout::to_ent_static(child));
    // }
  }

  virtual void for_each_with_derived(Entity &entity,
                                     UIContext<InputAction> &context,
                                     FontManager &font_manager,
                                     float) override {
    text_effect::begin_frame();
    // Stable-sort by layer only. render_cmds are queued in document pre-order
    // (parent before child), which is the correct paint order within a layer.
    // Do NOT tiebreak by entity id: ids are recycled across screens and are
    // not monotonic with document order, so an id tiebreak lets an opaque
    // ancestor paint over its own lower-id descendants.
#if __WIN32
    // Bubble sort (mingw lacks std::ranges::sort); stable because it only
    // swaps on a strictly greater layer.
    for (size_t i = 0; i < context.render_cmds.size(); ++i) {
      for (size_t j = i + 1; j < context.render_cmds.size(); ++j) {
        if (context.render_cmds[i].layer > context.render_cmds[j].layer) {
          std::swap(context.render_cmds[i], context.render_cmds[j]);
        }
      }
    }
#else
    std::ranges::stable_sort(
        context.render_cmds,
        [](RenderInfo a, RenderInfo b) { return a.layer < b.layer; });
#endif

    if (capture::enabled() && !capture::app_owns_frame())
      capture::clear();

    const auto focus_paint = detail::prepare_focus_paint(context);
    const auto over_paints = detail::prepare_over_paints(context);
    const auto scrollbar = [](const RenderInfo &cmd, RectangleType rect,
                              ColorType color, bool has_clip, RectangleType clip,
                              bool rounded) {
      capture::Scope attribute(cmd.id, cmd.layer);
      if (has_clip)
        begin_scissor_mode(static_cast<int>(clip.x), static_cast<int>(clip.y),
                           static_cast<int>(clip.width), static_cast<int>(clip.height));
      if (rounded)
        draw_rectangle_rounded(rect, 1.f, 6, color, std::bitset<4>().set());
      else
        draw_rectangle(rect, color);
      if (has_clip) end_scissor_mode();
    };
    const auto violation = [](const RenderInfo &cmd, RectangleType rect,
                              ColorType color) {
      capture::Scope attribute(cmd.id, cmd.layer);
      draw_rectangle(rect, color);
    };
    const auto scroll_fade = [](const RenderInfo &cmd, RectangleType rect,
                                ColorType from, ColorType to, bool horizontal,
                                bool has_clip, RectangleType clip) {
      capture::Scope attribute(cmd.id, cmd.layer);
      if (has_clip)
        begin_scissor_mode(static_cast<int>(clip.x), static_cast<int>(clip.y),
                           static_cast<int>(clip.width), static_cast<int>(clip.height));
      draw_rectangle_rounded_gradient(rect, 0.f, 8, std::bitset<4>().reset(),
                                      from, to, horizontal);
      if (has_clip) end_scissor_mode();
    };
    size_t layer_begin = 0;
    int cursor_to_set = 0; // Default cursor
    for (size_t index = 0; index < context.render_cmds.size(); ++index) {
      const auto &cmd = context.render_cmds[index];
      if (cmd.layer != context.render_cmds[layer_begin].layer) {
        detail::draw_layer_scrollbars(context, layer_begin, index, scrollbar, scroll_fade);
        detail::draw_layer_layout_violations(context, layer_begin, index,
                                             violation);
        layer_begin = index;
      }
      auto id = cmd.id;
      OptEntity opt_ent = UICollectionHolder::getEntityForID(id);
      if (opt_ent.valid()) {
        Entity &ent = opt_ent.asE();
        capture::Scope attribute(ent.id, cmd.layer);
        render(context, font_manager, ent);
        if (context.is_hot(ent.id) && ent.has<HasCursor>()) {
          cursor_to_set = to_cursor_id(ent.get<HasCursor>().cursor);
        }
      }
      if (focus_paint && focus_paint->after_command == index)
        detail::draw_focus_paint(*focus_paint);
      for (const auto &over : over_paints)
        if (over.after_command == index) detail::draw_over_paint(over);
    }
    detail::draw_layer_scrollbars(context, layer_begin, context.render_cmds.size(), scrollbar, scroll_fade);
    detail::draw_layer_layout_violations(
        context, layer_begin, context.render_cmds.size(), violation);
    set_mouse_cursor(cursor_to_set);
    context.render_cmds.clear();
  }
};

// Batched renderer system - collects render commands into a buffer
// then executes them all at once for better batching opportunities
template <typename InputAction>
struct RenderBatched : System<UIContext<InputAction>, FontManager> {
  RenderBatched() : System<UIContext<InputAction>, FontManager>() {
    this->include_derived_children = true;
  }

  void collect_shadow(RenderCommandBuffer &buffer, const Entity &entity,
                      RectangleType draw_rect,
                      const std::bitset<4> &corner_settings,
                      float effective_opacity, int layer,
                      float roundness = 0.5f, int segments = 8,
                      float rotation = 0.f, Vector2Type rot_center = {}) {
    if (!entity.has<HasShadow>())
      return;

    const Shadow &shadow = entity.get<HasShadow>().shadow;
    Color shadow_color = shadow.color;
    if (effective_opacity < 1.0f) {
      shadow_color.a =
          static_cast<unsigned char>(shadow_color.a * effective_opacity);
    }

    if (shadow.style == ShadowStyle::Hard) {
      RectangleType shadow_rect = {draw_rect.x + shadow.offset_x,
                                   draw_rect.y + shadow.offset_y,
                                   draw_rect.width, draw_rect.height};
      if (corner_settings.any()) {
        buffer.add_rounded_rectangle(shadow_rect, shadow_color, roundness,
                                     segments, corner_settings, layer,
                                     entity.id, rotation, rot_center.x,
                                     rot_center.y);
      } else {
        buffer.add_rectangle(shadow_rect, shadow_color, layer, entity.id,
                             rotation, rot_center.x, rot_center.y);
      }
    } else {
      int layers = static_cast<int>(shadow.blur_radius / 2.0f);
      layers = std::max(3, std::min(layers, 8));

      for (int i = layers; i >= 0; --i) {
        float spread = shadow.blur_radius *
                       (static_cast<float>(i) / static_cast<float>(layers));
        float alpha_factor =
            1.0f - (static_cast<float>(i) / static_cast<float>(layers + 1));

        RectangleType shadow_rect = {
            draw_rect.x + shadow.offset_x - spread * 0.5f,
            draw_rect.y + shadow.offset_y - spread * 0.5f,
            draw_rect.width + spread, draw_rect.height + spread};

        Color layer_color = shadow_color;
        layer_color.a = static_cast<unsigned char>(
            static_cast<float>(shadow_color.a) * alpha_factor *
            (1.0f / static_cast<float>(layers)));

        if (corner_settings.any()) {
          buffer.add_rounded_rectangle(shadow_rect, layer_color, roundness,
                                       segments, corner_settings, layer,
                                       entity.id, rotation, rot_center.x,
                                       rot_center.y);
        } else {
          buffer.add_rectangle(shadow_rect, layer_color, layer, entity.id,
                               rotation, rot_center.x, rot_center.y);
        }
      }
    }
  }

  void collect_glow(RenderCommandBuffer &buffer, const Entity &entity,
                    RectangleType draw_rect,
                    const std::bitset<4> &corner_settings,
                    float effective_opacity, int layer,
                    float roundness = 0.5f, int segments = 8,
                    float rotation = 0.f, Vector2Type rot_center = {}) {
    if (!entity.has<HasGlow>())
      return;
    for_each_glow_layer(entity.get<HasGlow>().glow, draw_rect,
                        effective_opacity,
                        [&](RectangleType rect, Color lc) {
                          if (corner_settings.any()) {
                            buffer.add_rounded_rectangle(
                                rect, lc, roundness, segments, corner_settings,
                                layer, entity.id, rotation, rot_center.x,
                                rot_center.y);
                          } else {
                            buffer.add_rectangle(rect, lc, layer, entity.id,
                                                 rotation, rot_center.x,
                                                 rot_center.y);
                          }
                        });
  }

  void collect_nine_slice(RenderCommandBuffer &buffer, const Entity &entity,
                          RectangleType draw_rect, float effective_opacity,
                          int layer, float rotation = 0.f,
                          Vector2Type rot_center = {}) {
    if (!entity.has<HasNineSliceBorder>())
      return;

    const NineSliceBorder &nine_slice =
        entity.get<HasNineSliceBorder>().nine_slice;
    Color tint = nine_slice.tint;
    if (effective_opacity < 1.0f) {
      tint.a = static_cast<unsigned char>(tint.a * effective_opacity);
    }

    buffer.add_nine_slice(draw_rect, nine_slice.texture, nine_slice.left,
                          nine_slice.top, nine_slice.right, nine_slice.bottom,
                          tint, layer, entity.id, rotation, rot_center.x,
                          rot_center.y);
  }

  void collect_circular_progress(RenderCommandBuffer &buffer,
                                 const Entity &entity, RectangleType draw_rect,
                                 float effective_opacity, int layer,
                                 float rotation = 0.f) {
    if (!entity.has<HasCircularProgressState>()) {
      return;
    }

    const HasCircularProgressState &state =
        entity.get<HasCircularProgressState>();

    const float centerX = rect::center(draw_rect).x;
    const float centerY = rect::center(draw_rect).y;
    float outerRadius = std::min(draw_rect.width, draw_rect.height) / 2.0f;
    float innerRadius = outerRadius - state.thickness;
    if (innerRadius < 0.0f)
      innerRadius = 0.0f;

    Color track_color = state.track_color;
    Color fill_color = state.fill_color;
    if (effective_opacity < 1.0f) {
      track_color = colors::opacity_pct(track_color, effective_opacity);
      fill_color = colors::opacity_pct(fill_color, effective_opacity);
    }

    int segments = std::max(32, static_cast<int>(outerRadius * 0.5f));

    // Background track
    buffer.add_ring(centerX, centerY, innerRadius, outerRadius, segments,
                    track_color, layer, entity.id);

    // Progress fill. The track is rotation-invariant; the segment only
    // needs its angles moved.
    if (state.value > 0.001f) {
      float start_angle = state.start_angle + rotation;
      float end_angle = start_angle + (state.value * 360.0f);
      buffer.add_ring_segment(centerX, centerY, innerRadius, outerRadius,
                              start_angle, end_angle, segments,
                              fill_color, layer, entity.id);
    }
  }

  void collect_bevel(RenderCommandBuffer &buffer, const Entity &entity,
                     RectangleType draw_rect, float effective_opacity,
                     int layer, float rotation = 0.f,
                     Vector2Type rot_center = {}) {
    if (!entity.has<HasBevelBorder>())
      return;
    Color base_fill = entity.has<HasColor>()
                          ? entity.get<HasColor>().color()
                          : colors::UI_WHITE;
    if (effective_opacity < 1.0f)
      base_fill = colors::opacity_pct(base_fill, effective_opacity);
    detail::emit_bevel(draw_rect, entity.get<HasBevelBorder>().bevel,
                       base_fill, effective_opacity,
                       [&](RectangleType r, Color c) {
                         buffer.add_rectangle(r, c, layer, entity.id,
                                              rotation, rot_center.x,
                                              rot_center.y);
                       });
  }

  void collect_me(RenderCommandBuffer &buffer, UIContext<InputAction> &context,
                  FontManager &font_manager, Entity &entity, int layer) {
    // Defensive check: entity must have UIComponent
    if (!entity.has<UIComponent>())
      return;
    const UIComponent &cmp = entity.get<UIComponent>();

    const float effective_opacity = detail::compute_effective_opacity(entity);
    RectangleType draw_rect = detail::snap_origin(
        cmp.rect(), cmp.resolved_scaling_mode, context.theme.ui_scale);
    if (entity.has<HasUIModifiers>())
      draw_rect = entity.get<HasUIModifiers>().apply_modifier(draw_rect);
    const auto world = detail::resolve_world_transform(entity, draw_rect);
    draw_rect = world.rect;
    float rotation = world.rotation;
    const float world_center_x = world.rot_center.x;
    const float world_center_y = world.rot_center.y;

    auto corner_settings = entity.has<HasRoundedCorners>()
                               ? entity.get<HasRoundedCorners>().get()
                               : std::bitset<4>().reset();
    float roundness =
        entity.has<HasRoundedCorners>()
            ? resolve_roundness(entity.get<HasRoundedCorners>().radius_px,
                                entity.get<HasRoundedCorners>().roundness, draw_rect)
            : 0.5f;
    int segments = entity.has<HasRoundedCorners>()
                       ? entity.get<HasRoundedCorners>().segments
                       : 8;

    // Shadow first
    collect_shadow(buffer, entity, draw_rect, corner_settings,
                   effective_opacity, layer, roundness, segments, rotation,
                   world.rot_center);
    collect_glow(buffer, entity, draw_rect, corner_settings,
                 effective_opacity, layer, roundness, segments, rotation,
                 world.rot_center);

    // Custom draw (behind): enqueued before the fill so it renders under the
    // widget; the fn pointer is stable on the HasOnDraw component for the frame.
    if (entity.has<HasOnDraw>() && entity.get<HasOnDraw>().bg) {
      buffer.add_custom(
          draw_rect, &entity.get<HasOnDraw>().bg.fn,
          cmp.resolved_scaling_mode == ScalingMode::Adaptive
              ? context.theme.ui_scale
              : 1.f,
          layer, entity.id, rotation, world_center_x, world_center_y);
    }

    if (const auto fill =
            detail::gradient_fill_for(context, entity, effective_opacity))
      buffer.add_gradient_rectangle(
          detail::fill_rect_for(entity, draw_rect), fill->from, fill->to,
          fill->horizontal, layer, entity.id, rotation, world_center_x,
          world_center_y, roundness, segments, corner_settings,
          fill->inner_stops);

    // Background color
    if (entity.has<HasColor>() && !entity.has<HasGradient>()) {
      Color col = entity.template get<HasColor>().color();

      // In FollowsMostRecentInput the ring is the only highlight, so skip the
      // hover fill entirely (mouse and keyboard render identically).
      if (context.theme.highlight_mode == HighlightMode::Split &&
          context.is_hot(entity.id) &&
          !entity.template get<HasColor>().skip_hover_override) {
        col = entity.template get<HasColor>().hover_bg();
      }

      if (effective_opacity < 1.0f) {
        col = colors::opacity_pct(col, effective_opacity);
      }

      if (col.a > 0) {
        buffer.add_rounded_rectangle(
            detail::fill_rect_for(entity, draw_rect), col, roundness, segments,
            corner_settings, layer, entity.id, rotation, world_center_x,
            world_center_y);
      }
    }

    // RenderImm draws these under push_rotation; a line only needs its
    // endpoints moved, so rotate them here instead of carrying a transform
    // on every line command.
    detail::for_each_line(
        entity, draw_rect, effective_opacity,
        [&](Vector2Type from, Vector2Type to, float thickness, Color color) {
          const Vector2Type pivot{world_center_x, world_center_y};
          buffer.add_line(detail::rotate_point_around(from, pivot, rotation),
                          detail::rotate_point_around(to, pivot, rotation),
                          thickness, color, layer, entity.id);
        });

    // Over the fill: filled panel art would otherwise be hidden by it, and a
    // transparent-center border still lets the fill show through.
    if (entity.has<HasNineSliceBorder>()) {
      collect_nine_slice(buffer, entity, draw_rect, effective_opacity, layer,
                         rotation, world.rot_center);
    }

    // Bevel border
    collect_bevel(buffer, entity, draw_rect, effective_opacity, layer,
                  rotation, world.rot_center);

    // Circular progress
    collect_circular_progress(buffer, entity, draw_rect, effective_opacity,
                              layer, rotation);

    // Border
    if (entity.has<HasBorder>()) {
      Border border = entity.template get<HasBorder>().border;
      for (auto *side : {&border.top, &border.right, &border.bottom, &border.left}) {
        side->thickness = pixels(resolve_to_pixels(side->thickness, context.screen_height,
            cmp.resolved_scaling_mode, context.theme.ui_scale));
      }
      if (border.has_border()) {
        // Add a dashed run of small rects along a side rect. Orientation is
        // inferred from aspect: wider-than-tall = horizontal, else vertical.
        // ponytail: dotted ignores rounded corners (four straight dashed
        // sides).
        auto add_dashed = [&](float sx, float sy, float sw, float sh,
                              float thickness, Color c) {
          float dash = std::max(1.0f, thickness * 2.0f);
          float gap_len = std::max(1.0f, thickness * 2.0f);
          float step = dash + gap_len;
          bool horizontal = sw >= sh;
          float len = horizontal ? sw : sh;
          for (float pos = 0.0f; pos < len; pos += step) {
            float seg = std::min(dash, len - pos);
            RectangleType r = horizontal ? RectangleType{sx + pos, sy, seg, sh}
                                         : RectangleType{sx, sy + pos, sw, seg};
            buffer.add_rounded_rectangle(r, c, 0.f, 1, corner_settings, layer,
                                         entity.id, rotation, world_center_x,
                                         world_center_y);
          }
        };
        if (auto stroke = detail::border_stroke(border, roundness, corner_settings)) {
          const auto &[edge, side] = *stroke;
          buffer.add_border(draw_rect, colors::opacity_pct(side.color, effective_opacity), roundness,
                            segments, corner_settings, side.thickness.value, layer, entity.id, edge,
                            rotation, world_center_x, world_center_y);
        } else {
          // Per-side (and uniform-dotted) border rendering (filled rectangles)
          float x = draw_rect.x, y = draw_rect.y;
          float w = draw_rect.width, h = draw_rect.height;
          auto add_side = [&](const BorderSide &side, float sx, float sy,
                              float sw, float sh) {
            if (!side.has_border())
              return;
            Color c = side.color;
            if (effective_opacity < 1.0f)
              c = colors::opacity_pct(c, effective_opacity);
            if (side.style == BorderStyle::Dotted) {
              add_dashed(sx, sy, sw, sh, side.thickness.value, c);
              return;
            }
            RectangleType side_rect{sx, sy, sw, sh};
            buffer.add_rounded_rectangle(side_rect, c, 0.f, 1, corner_settings,
                                         layer, entity.id, rotation,
                                         world_center_x, world_center_y);
          };
          float tt = border.top.thickness.value;
          float bt = border.bottom.thickness.value;
          float lt = border.left.thickness.value;
          float rt = border.right.thickness.value;
          add_side(border.top, x, y, w, tt);
          add_side(border.bottom, x, y + h - bt, w, bt);
          add_side(border.left, x, y + tt, lt, h - tt - bt);
          add_side(border.right, x + w - rt, y + tt, rt, h - tt - bt);
        }
      }
    }

    // Label/text
    if (entity.has<HasCheckboxMark>()) {
      render_checkbox_mark(draw_rect, entity.get<HasLabel>(), detail::theme_for(entity, context.theme),
                           effective_opacity,
                           [&](Vector2Type start, Vector2Type end, float thickness, Color color) {
        const Vector2Type pivot{world_center_x, world_center_y};
        buffer.add_line(detail::rotate_point_around(start, pivot, rotation),
                        detail::rotate_point_around(end, pivot, rotation),
                        thickness, color, layer, entity.id);
      });
    } else if (entity.has<HasLabel>()) {
      const HasLabel &hasLabel = entity.get<HasLabel>();
      warn_ignored_label_padding(entity, cmp);
      Color font_col = detail::resolve_label_color(hasLabel, detail::theme_for(entity, context.theme));

      if (effective_opacity < 1.0f) {
        font_col = colors::opacity_pct(font_col, effective_opacity);
      }

      std::optional<TextStroke> stroke = hasLabel.text_stroke;
      if (stroke.has_value() && effective_opacity < 1.0f) {
        stroke->color = colors::opacity_pct(stroke->color, effective_opacity);
      }

      const TextEffects effects =
          detail::effects_with_opacity(hasLabel, effective_opacity);

      // See render_me: the slice is already in text_inset.
      RectangleType text_rect = draw_rect;

      // When a font size was explicitly set (via with_font / with_font_size),
      // use it as an upper bound so text doesn't auto-grow beyond that size.
      // Default font sizes (from UIStylingDefaults) are NOT applied as caps
      // to preserve the existing auto-fit-to-container behavior.
      float explicit_fs = 0.f;
      if (cmp.font_size_explicitly_set) {
        // Use scaling-mode-aware resolution so font pixels scale with
        // ui_scale in Adaptive mode.
        const auto &theme = imm::ThemeDefaults::get().theme;
        explicit_fs = resolve_font_size(cmp.font_size, context.screen_height,
                                        cmp.resolved_scaling_mode, theme.ui_scale,
                                        theme.text_scale);
      }
      const float label_line_h = detail::resolved_line_height(
          hasLabel, cmp, context.screen_height);

      const Vector2Type label_inset =
          resolve_text_inset(detail::theme_for(entity, context.theme), hasLabel.text_inset);

      // Position text to get font size
      TextPositionResult result = position_text_ex(
          font_manager, hasLabel.label.c_str(), text_rect, hasLabel.alignment,
          label_inset, explicit_fs, hasLabel.letter_spacing,
          hasLabel.text_overflow,
          // An element that clips on purpose has already answered the question
          // the overflow warning asks.
          !entity.template has<HasClipChildren>(), label_line_h, effects);

      // Clip is the documented default ("text is clipped at container
      // boundary"), but nothing scissored a label to its own box, so an
      // over-long label (a doubled pseudo-locale string, say) spilled
      // over its neighbours. The label's commands below are scissored to
      // its box, intersected with any ancestor clip, and the ancestor
      // clip is restored afterwards for the entity's remaining draws.
      // Rotated labels keep the old behaviour: an axis-aligned scissor
      // would cut their corners.
      RectangleType label_clip =
          detail::label_clip_rect(text_rect, effects, stroke);
      std::optional<RectangleType> ancestor_clip;
      auto [has_clip, clip_rect] =
          detail::compute_intersected_clip_rect(entity);
      if (has_clip) {
        ancestor_clip = clip_rect;
        label_clip = detail::intersect_rects(label_clip, clip_rect);
      }
      const bool clip_label = rotation == 0.f && label_clip.width > 0.f &&
                              label_clip.height > 0.f;

      // See render_me: effectively zero, not the readability floor.
      if (result.rect.height >= 1.f) {
        if (clip_label)
          buffer.add_scissor_start(
              static_cast<int>(label_clip.x), static_cast<int>(label_clip.y),
              static_cast<int>(label_clip.width),
              static_cast<int>(label_clip.height), layer, entity.id);
        if (SHOW_TEXT_OVERFLOW_DEBUG && !result.text_fits) {
          RectangleType dr = detail::apply_text_offset(
              text_rect, hasLabel.alignment, hasLabel.text_x_offset,
              hasLabel.text_y_offset);
          const Color overlay{255, 50, 50, 60}, border{255, 50, 50, 200};
          const float t = 2.f;
          const auto add = [&](RectangleType r, Color c) {
            buffer.add_rectangle(r, c, layer, entity.id, rotation,
                                 world_center_x, world_center_y);
          };
          add(dr, overlay);
          add({dr.x, dr.y, dr.width, t}, border);
          add({dr.x, dr.y + dr.height - t, dr.width, t}, border);
          add({dr.x, dr.y, t, dr.height}, border);
          add({dr.x + dr.width - t, dr.y, t, dr.height}, border);
        }
        // Handle text overflow ellipsis truncation for batched path
        std::string display_text = hasLabel.label;
        if (hasLabel.text_overflow == TextOverflow::Ellipsis &&
            !hasLabel.label.empty()) {
          Font font = font_manager.get_active_font();
          float font_size = result.rect.height;
          float spacing = 1.f + hasLabel.letter_spacing;
          float max_width = text_rect.width - 2.f * label_inset.x;
          if (max_width > 0.f)
            display_text = ellipsize_text(
                hasLabel.label, max_width, [&](const std::string &s) {
                  return measure_text(font, s.c_str(), font_size, spacing).x *
                         effects.scale_x();
                });
        }
        entity.get<HasLabel>().truncated =
            hasLabel.text_overflow == TextOverflow::Ellipsis
                ? display_text != hasLabel.label
                : !result.text_fits;

        // Pass the container rect (text_rect) not the position rect
        // (result.rect) render_text will handle centering within the container
        RectangleType label_rect = detail::apply_text_offset(
            text_rect, hasLabel.alignment, hasLabel.text_x_offset,
            hasLabel.text_y_offset);
        label_rect.x += label_inset.x;
        label_rect.width = std::max(0.f, label_rect.width - 2.f * label_inset.x);
        // No vertical inset, matching the immediate path: it cancels out of
        // centring, and applying it here only made this renderer drop the
        // last line of a tight block that the other one drew.
        const Vector2Type rot_center{world_center_x, world_center_y};
        float centerX = rot_center.x;
        float centerY = rot_center.y;

        if (entity.has<HasSelectableText>()) {
          const std::string sel_font = cmp.resolved_font_name();
          const bool sel_wraps =
              hasLabel.text_overflow == TextOverflow::Wrap && explicit_fs > 0.f;
          const float sel_fs = sel_wraps ? explicit_fs : result.rect.height;
          const float sel_lh =
              label_line_h > 0.f
                  ? label_line_h
                  : measure_text_line("Ag", sel_font, sel_fs,
                                      1.f + hasLabel.letter_spacing)
                        .y;
          paint_label_text_selection(
              context, entity, hasLabel, cmp, label_rect.x, label_rect.y,
              label_rect.height, label_rect.width,
              sel_wraps ? label_rect.width : 1e9f, sel_fs, sel_lh,
              [&](const RectangleType &r, Color c) {
                buffer.add_rectangle(r, c, layer, entity.id, rotation,
                                     world_center_x, world_center_y);
              });
        }

        // Wrap into lines of coloured runs, one command per run. Plain text is
        // the single-run case. Wrapping needs an explicit font size (see
        // draw_text_in_rect); styled runs lay out either way.
        bool wrapped = false;
        const bool has_spans = !hasLabel.spans.empty();
        const bool wants_wrap =
            hasLabel.text_overflow == TextOverflow::Wrap && explicit_fs > 0.f;
        // Hard breaks split here too, as in the immediate path: a single
        // text command with '\n' embedded only renders as lines on backends
        // whose draw honours it.
        const bool has_hard_break =
            display_text.find('\n') != std::string::npos;
        if ((wants_wrap || has_spans || has_hard_break) &&
            !display_text.empty() && label_rect.width > 0.f) {
          Font font = font_manager.get_active_font();
          const std::string resolved =
              font_manager.resolve_weighted(cmp.font_name, cmp.font_weight);
          const float font_size = wants_wrap ? explicit_fs : result.rect.height;
          const float spacing = 1.f + hasLabel.letter_spacing;
          // A span's weight wins when it asks for one; otherwise the run
          // inherits the component's. So a styled label with no per-span
          // weights resolves exactly as it did before spans had weights.
          const auto name_for = [&](colors::FontWeight sw) {
            return font_manager.resolve_weighted(
                cmp.font_name,
                sw == colors::FontWeight::Regular ? cmp.font_weight : sw);
          };
          const auto weighted_width = [&](const std::string &s,
                                          colors::FontWeight sw) {
            return measure_text(font_manager.get_font(name_for(sw)), s.c_str(),
                                font_size, spacing)
                       .x *
                   effects.scale_x();
          };
          // Unwrapped styled text uses the same loop, unbounded width.
          const float wrap_width =
              wants_wrap ? label_rect.width : 1e9f;

          if (wrap_width > 0.f) {
            std::vector<TextSpan> runs =
                has_spans ? hasLabel.spans
                          : std::vector<TextSpan>{
                                TextSpan{display_text, font_col}};
            if (hasLabel.text_overflow == TextOverflow::Ellipsis && has_spans)
              runs = detail::ellipsize_runs(runs, label_rect.width,
                                            weighted_width, font_size);
            // Memoised, same as the immediate path.
            const std::uint64_t wrap_key = detail::wrap_memo::key_for(
                runs, wrap_width, font_size, spacing, cmp.font_name,
                effects.scale_x());
            const std::vector<detail::TextRunLine> *cached =
                detail::wrap_memo::lookup(wrap_key);
            const std::vector<detail::TextRunLine> &lines =
                cached ? *cached
                       : detail::wrap_memo::store(
                             wrap_key, detail::wrap_runs_to_width(
                                           runs, wrap_width, weighted_width,
                                           font_size));

            // A single colourless line is what the path below already draws.
            if (lines.size() > 1 || has_spans) {
              const float line_h =
                  label_line_h > 0.f
                      ? label_line_h
                      : measure_text(font, "Ag", font_size, spacing).y;
              const float total_h = line_h * static_cast<float>(lines.size());
              float y = label_rect.y +
                        std::max(0.f, (label_rect.height - total_h) * 0.5f);
              for (const auto &line : lines) {
                if (line.empty()) {
                  y += line_h; // blank line from a "\n\n"
                  continue;
                }
                // A line that does not fully fit is dropped, not drawn:
                // the own-box clip would otherwise slice it mid-glyph.
                if (y + line_h > label_rect.y + label_rect.height + 0.5f) {
                  y += line_h;
                  continue;
                }
                if (line.size() == 1 && !line[0].object) {
                  // Same call shape as before, so plain wrapped text does
                  // not shift.
                  RectangleType lr{label_rect.x, y, label_rect.width, line_h};
                  buffer.add_text(lr, line[0].text, name_for(line[0].weight),
                                  font_size, line[0].color, hasLabel.alignment,
                                  layer, entity.id, stroke, std::nullopt,
                                  rotation, centerX, centerY,
                                  hasLabel.letter_spacing, effects);
                } else {
                  float line_w = 0.f;
                  const std::vector<float> offsets =
                      detail::text_run_offsets(line, weighted_width, line_w, font_size);
                  float x = label_rect.x;
                  if (hasLabel.alignment == TextAlignment::Center)
                    x += std::max(0.f, (label_rect.width - line_w) / 2.f);
                  else if (hasLabel.alignment == TextAlignment::Right)
                    x += std::max(0.f, label_rect.width - line_w);
                  for (size_t ri = 0; ri < line.size(); ri++) {
                    const auto &run = line[ri];
                    const float w = run.object
                                        ? run.object->width_em * font_size
                                        : weighted_width(run.text, run.weight);
                    RectangleType sr{x + offsets[ri], y, w, line_h};
                    if (run.object) {
                      if (const auto tex = inline_object_texture(*run.object))
                        buffer.add_image({sr.x + w, sr.y + (line_h + font_size) * 0.5f, w, font_size},
                                         tex->source, tex->texture,
                                         run.color, layer, entity.id, -1,
                                         rotation, centerX, centerY);
                      continue;
                    }
                    buffer.add_text(
                        sr, run.text, name_for(run.weight), font_size,
                        run.color, TextAlignment::Left, layer, entity.id, stroke,
                        std::nullopt, rotation, centerX, centerY,
                        hasLabel.letter_spacing,
                        detail::effects_for_part(effects, offsets[ri],
                                                 offsets[ri] + w, line_w));
                  }
                }
                y += line_h;
              }
              wrapped = true;
            }
          }
        }

        if (wrapped && entity.template has<HasTextUnitMotion>()) {
          static std::atomic_bool warned_unit_motion_wrapped{false};
          if (!warned_unit_motion_wrapped.exchange(true))
            log_warn("per-unit text motion is skipped for wrapped text "
                     "(entity {}); the label draws without unit animation",
                     entity.id);
        }
        const bool per_unit = !wrapped && entity.template has<HasTextUnitMotion>() &&
                              hasLabel.alignment == TextAlignment::Left &&
                              display_text == hasLabel.label &&
                              hasLabel.label.find('\n') == std::string::npos;
        if (per_unit) {
          const auto &units = entity.template get<HasTextUnitMotion>();
          const std::string resolved =
              font_manager.resolve_weighted(cmp.font_name, cmp.font_weight);
          Font font = font_manager.get_font(resolved);
          const float font_size = result.rect.height;
          const float spacing = 1.f + hasLabel.letter_spacing;
          std::vector<TextUnitInstance> instances;
          instances.reserve(units.spans.size());
          float prefix_w = 0.f;
          size_t prev_end = 0;
          const float total_w =
              measure_text(font, hasLabel.label.c_str(), font_size, spacing).x *
              effects.scale_x();
          for (size_t i = 0; i < units.spans.size(); ++i) {
            const UnitSpan &sp = units.spans[i];
            if (sp.begin > prev_end)
              prefix_w += measure_text(font, hasLabel.label.substr(prev_end, sp.begin - prev_end).c_str(),
                                       font_size, spacing)
                              .x *
                          effects.scale_x();
            const UnitDraw d = unit_draw(entity, i);
            const float w = measure_text(font, units.units[i].c_str(), font_size, spacing).x *
                            effects.scale_x();
            if (d.opacity > 0.f) {
              TextUnitInstance instance{units.units[i].c_str(), prefix_w + d.x,
                                        d.y, font_size * d.scale,
                                        colors::opacity_pct(font_col, d.opacity)};
              if (effects.has_gradient() && total_w > 0.f) {
                const TextGradient slice = effects.gradient->slice(
                    prefix_w / total_w, (prefix_w + w) / total_w);
                instance.has_gradient = true;
                instance.gradient_from = colors::opacity_pct(slice.from, d.opacity);
                instance.gradient_to = colors::opacity_pct(slice.to, d.opacity);
                instance.gradient_horizontal = slice.horizontal;
              }
              instances.push_back(instance);
            }
            prefix_w += w;
            prev_end = sp.begin + units.units[i].size();
          }
          if (!instances.empty())
            buffer.add_text_units(label_rect, instances.data(), instances.size(), resolved,
                                  layer, entity.id, stroke, std::nullopt, rotation, centerX, centerY,
                                  hasLabel.letter_spacing, effects);
        } else if (!wrapped) {
          buffer.add_text(
              label_rect, display_text,
              font_manager.resolve_weighted(cmp.font_name, cmp.font_weight),
              result.rect.height, font_col, hasLabel.alignment, layer, entity.id,
              stroke, std::nullopt, rotation, centerX, centerY,
              hasLabel.letter_spacing, effects);
        }

        if (clip_label) {
          if (ancestor_clip)
            buffer.add_scissor_start(
                static_cast<int>(ancestor_clip->x),
                static_cast<int>(ancestor_clip->y),
                static_cast<int>(ancestor_clip->width),
                static_cast<int>(ancestor_clip->height), layer, entity.id);
          else
            buffer.add_scissor_end(layer, entity.id);
        }

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        RectangleType visibility_bounds = detail::apply_text_offset(
            text_rect, hasLabel.alignment, hasLabel.text_x_offset,
            hasLabel.text_y_offset);
        detail::register_label_for_testing(entity, hasLabel.label, visibility_bounds,
                                           context.screen_width, context.screen_height);
#endif
      }
    }

    // Texture
    if (entity.has<HasBlur>() && entity.get<HasBlur>().radius > 0.f)
      blur_requests().push_back({draw_rect, entity.get<HasBlur>().radius});

    if (entity.has<texture_manager::HasTexture>()) {
      const texture_manager::HasTexture &texture =
          entity.get<texture_manager::HasTexture>();
      float scale = (float)texture.texture.height / draw_rect.height;
      Vector2Type size = {
          (float)texture.texture.width / scale,
          (float)texture.texture.height / scale,
      };
      Vector2Type location =
          position_texture(texture.texture, size, draw_rect, texture.alignment);
      RectangleType dest = {location.x, location.y, size.x, size.y};
      RectangleType src = {0.0f, 0.0f, (float)texture.texture.width,
                           (float)texture.texture.height};
      // Honor with_opacity like the HasImage branch below (and the direct
      // render path); previously HasTexture ignored it in the buffered pass.
      const Color tex_col = detail::resolve_image_tint(entity, effective_opacity);
      buffer.add_image(dest, src, texture.texture, tex_col, layer, entity.id,
                       -1, rotation, world_center_x, world_center_y);
    } else if (entity.has<ui::HasImage>()) {
      const ui::HasImage &img = entity.get<ui::HasImage>();
      texture_manager::Rectangle src =
          img.source_rect.value_or(texture_manager::Rectangle{
              0.0f, 0.0f, (float)img.texture.width, (float)img.texture.height});

      float scale = src.height / draw_rect.height;
      Vector2Type size = {src.width / scale, src.height / scale};
      Vector2Type location =
          position_texture(img.texture, size, draw_rect, img.alignment);

      const Color img_col = detail::resolve_image_tint(entity, effective_opacity);

      RectangleType dest = {location.x, location.y, size.x, size.y};
      buffer.add_image(dest, src, img.texture, img_col, layer, entity.id,
                       img.filter.value_or(-1), rotation, world_center_x,
                       world_center_y);
    }

    // Custom draw (on top): enqueued after all of the widget's own primitives.
    if (entity.has<HasOnDraw>() && entity.get<HasOnDraw>().fg) {
      buffer.add_custom(
          draw_rect, &entity.get<HasOnDraw>().fg.fn,
          cmp.resolved_scaling_mode == ScalingMode::Adaptive
              ? context.theme.ui_scale
              : 1.f,
          layer, entity.id, rotation, world_center_x, world_center_y);
    }
  }

  void collect(RenderCommandBuffer &buffer, UIContext<InputAction> &context,
               FontManager &font_manager, Entity &entity, int layer) {
    if (detail::is_hidden_for_render(entity)) return;
    if (entity.has<HasDragPreview>()) {
      detail::draw_drag_preview(entity, [&](Entity &source) { collect(buffer, context, font_manager, source, layer); });
      return;
    }
    // Defensive check: entity must have UIComponent to be rendered
    if (!entity.has<UIComponent>())
      return;
    const UIComponent &cmp = entity.get<UIComponent>();
    if (cmp.font_name != UIComponent::UNSET_FONT) {
      font_manager.set_active(
          font_manager.resolve_weighted(cmp.font_name, cmp.font_weight));
    }

    bool needs_scissor = false;
    auto [has_clip, clip_rect] =
        detail::compute_intersected_clip_rect(entity);
    if (has_clip) {
      buffer.add_scissor_start(
          static_cast<int>(clip_rect.x), static_cast<int>(clip_rect.y),
          static_cast<int>(clip_rect.width),
          static_cast<int>(clip_rect.height), layer, entity.id);
      needs_scissor = true;
    }

    // Update scroll view content size
    if (entity.has<HasScrollView>()) {
      detail::update_scroll_view_content_size(entity);
    }

    if (entity.has_any<HasColor, HasGradient, HasLine, HasLabel, HasBorder,
                       HasNineSliceBorder, HasBevelBorder, ui::HasImage,
                       texture_manager::HasTexture, FocusClusterRoot, HasOnDraw,
                       HasCircularProgressState, HasScrollView>() ||
        context.visual_focus_id == entity.id) {
      const bool shaded = entity.has<HasShader>() && entity.get<HasShader>().shader;
      if (shaded)
        buffer.add_shader_start(entity.get<HasShader>().shader, layer, entity.id);
      const bool blended = entity.has<HasBlend>();
      if (blended)
        buffer.add_blend_start(entity.get<HasBlend>().mode, layer, entity.id);
      collect_me(buffer, context, font_manager, entity, layer);
      if (blended)
        buffer.add_blend_end(layer, entity.id);
      if (shaded)
        buffer.add_shader_end(layer, entity.id);
    }

    if (needs_scissor) {
      buffer.add_scissor_end(layer, entity.id);
    }
  }

  virtual void for_each_with_derived(Entity &, UIContext<InputAction> &context,
                                     FontManager &font_manager,
                                     float) override {
    // Reset arena for new frame
    Arena &arena = get_render_arena();
    arena.reset();

    if (capture::enabled() && !capture::app_owns_frame())
      capture::clear();

    // Create command buffer
    RenderCommandBuffer buffer(arena);

    // Stable-sort by layer only. render_cmds are queued in document pre-order
    // (parent before child), which is the correct paint order within a layer.
    // Do NOT tiebreak by entity id: ids are recycled across screens and are
    // not monotonic with document order, so an id tiebreak lets an opaque
    // ancestor paint over its own lower-id descendants.
#if __WIN32
    // Bubble sort (mingw lacks std::ranges::sort); stable because it only
    // swaps on a strictly greater layer.
    for (size_t i = 0; i < context.render_cmds.size(); ++i) {
      for (size_t j = i + 1; j < context.render_cmds.size(); ++j) {
        if (context.render_cmds[i].layer > context.render_cmds[j].layer) {
          std::swap(context.render_cmds[i], context.render_cmds[j]);
        }
      }
    }
#else
    std::ranges::stable_sort(
        context.render_cmds,
        [](RenderInfo a, RenderInfo b) { return a.layer < b.layer; });
#endif

    // Collect all commands
    const auto focus_paint = detail::prepare_focus_paint(context);
    const auto over_paints = detail::prepare_over_paints(context);
    const auto scrollbar = [&](const RenderInfo &cmd, RectangleType rect,
                               ColorType color, bool has_clip, RectangleType clip,
                               bool rounded) {
      if (has_clip)
        buffer.add_scissor_start(static_cast<int>(clip.x), static_cast<int>(clip.y),
                                 static_cast<int>(clip.width), static_cast<int>(clip.height),
                                 cmd.layer, cmd.id);
      if (rounded)
        buffer.add_rounded_rectangle(rect, color, 1.f, 6, std::bitset<4>().set(),
                                     cmd.layer, cmd.id);
      else
        buffer.add_rectangle(rect, color, cmd.layer, cmd.id);
      if (has_clip) buffer.add_scissor_end(cmd.layer, cmd.id);
    };
    const auto violation = [&](const RenderInfo &cmd, RectangleType rect,
                               ColorType color) {
      buffer.add_rectangle(rect, color, cmd.layer, cmd.id);
    };
    const auto scroll_fade = [&](const RenderInfo &cmd, RectangleType rect,
                                 ColorType from, ColorType to, bool horizontal,
                                 bool has_clip, RectangleType clip) {
      if (has_clip)
        buffer.add_scissor_start(static_cast<int>(clip.x), static_cast<int>(clip.y),
                                 static_cast<int>(clip.width), static_cast<int>(clip.height),
                                 cmd.layer, cmd.id);
      buffer.add_gradient_rectangle(rect, from, to, horizontal, cmd.layer, cmd.id);
      if (has_clip) buffer.add_scissor_end(cmd.layer, cmd.id);
    };
    size_t layer_begin = 0;
    int cursor_to_set = 0; // Default cursor
    for (size_t index = 0; index < context.render_cmds.size(); ++index) {
      const auto &cmd = context.render_cmds[index];
      if (cmd.layer != context.render_cmds[layer_begin].layer) {
        detail::draw_layer_scrollbars(context, layer_begin, index, scrollbar, scroll_fade);
        detail::draw_layer_layout_violations(context, layer_begin, index,
                                             violation);
        layer_begin = index;
      }
      auto id = cmd.id;
      auto layer = cmd.layer;
      OptEntity opt_ent = UICollectionHolder::getEntityForID(id);
      if (opt_ent.valid()) {
        Entity &ent = opt_ent.asE();
        collect(buffer, context, font_manager, ent, layer);
        if (context.is_hot(ent.id) && ent.has<HasCursor>()) {
          cursor_to_set = to_cursor_id(ent.get<HasCursor>().cursor);
        }
      }
      if (focus_paint && focus_paint->after_command == index)
        detail::collect_focus_paint(buffer, *focus_paint);
      for (const auto &over : over_paints)
        if (over.after_command == index) detail::collect_over_paint(buffer, over);
    }
    detail::draw_layer_scrollbars(context, layer_begin, context.render_cmds.size(), scrollbar, scroll_fade);
    detail::draw_layer_layout_violations(
        context, layer_begin, context.render_cmds.size(), violation);
    set_mouse_cursor(cursor_to_set);
    context.render_cmds.clear();

    if (imm::UIStylingDefaults::get().sort_draws_by_layer)
      buffer.sort();

    // Execute all commands with batching
    BatchedRenderer renderer;
    renderer.render(buffer, font_manager);
  }
};

} // namespace ui

} // namespace afterhours
