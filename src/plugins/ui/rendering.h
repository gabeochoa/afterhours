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
#include "label_layout.h"
#include "prepared_text.h"
#include "fmt/format.h"
#include "render_primitives.h"
#include "systems.h"
#include "theme.h"

namespace afterhours {

namespace ui {


namespace detail {

static inline float compute_effective_opacity(const Entity &entity);

static inline Color resolve_image_tint(const Entity &entity, float opacity) {
  const Color tint = entity.has<HasImageTint>()
                         ? entity.get<HasImageTint>().color
                         : Color{255, 255, 255, 255};
  return colors::opacity_pct(tint, opacity);
}

// The pattern a side inks, empty for a solid one. Dotted keeps the lengths
// it always derived from the thickness, resolved here so there is one dash
// path below this point; a stated pattern with nothing on or nothing off is
// solid, since a border that vanished over {0,0} is harder to debug than one
// that is merely wrong.
static inline std::vector<float> border_dash_lengths(const BorderSide &side) {
  if (side.style == BorderStyle::Dotted) {
    const float dash = std::max(1.0f, side.thickness.value * 2.0f);
    return {dash, dash};
  }
  if (side.style == BorderStyle::Dashed && side.dash.usable())
    return std::vector<float>(side.dash.span().begin(), side.dash.span().end());
  return {};
}

// Thickness and pattern in the pixels this frame draws in. A pattern is
// logical pixels like the thickness beside it, so a [3,3] bubble at 2x zoom
// is 6 and 6 rather than a dash that shrinks against its own border.
static inline Border resolve_border(Border border, float screen_height,
                                    ScalingMode mode, float ui_scale) {
  for (auto *side : {&border.top, &border.right, &border.bottom, &border.left}) {
    side->thickness = pixels(
        resolve_to_pixels(side->thickness, screen_height, mode, ui_scale));
    for (size_t i = 0; i < side->dash.count; ++i)
      side->dash.lengths[i] = resolve_to_pixels(
          pixels(side->dash.lengths[i]), screen_height, mode, ui_scale);
  }
  return border;
}

// Per-side borders as rects: a lone side keeps its straight run across the
// full width, corners included, because a single side has no corner to
// follow, and mixed sides keep their insets so adjacent dashes start their
// own phase. Only a uniform border is one continuous run.
template <typename Fn>
void for_each_per_side_border(const Border &border, RectangleType rect,
                              float effective_opacity, Fn &&fn) {
  const auto side_rects = [&](const BorderSide &side, float sx, float sy,
                              float sw, float sh) {
    if (!side.has_border() || sw <= 0.f || sh <= 0.f)
      return;
    const Color c = colors::opacity_pct(side.color, effective_opacity);
    const std::vector<float> pattern = border_dash_lengths(side);
    if (pattern.empty()) {
      fn(RectangleType{sx, sy, sw, sh}, c);
      return;
    }
    const bool horizontal = sw >= sh;
    polyline::for_each_pattern_run(
        horizontal ? sw : sh, pattern, [&](double from, double to) {
          fn(horizontal ? RectangleType{sx + static_cast<float>(from), sy,
                                        static_cast<float>(to - from), sh}
                        : RectangleType{sx, sy + static_cast<float>(from), sw,
                                        static_cast<float>(to - from)},
             c);
        });
  };
  const float tt = border.top.thickness.value;
  const float bt = border.bottom.thickness.value;
  const float lt = border.left.thickness.value;
  const float rt = border.right.thickness.value;
  side_rects(border.top, rect.x, rect.y, rect.width, tt);
  side_rects(border.bottom, rect.x, rect.y + rect.height - bt, rect.width, bt);
  side_rects(border.left, rect.x, rect.y + tt, lt, rect.height - tt - bt);
  side_rects(border.right, rect.x + rect.width - rt, rect.y + tt, rt,
             rect.height - tt - bt);
}

// Mixed-side borders use the per-side renderer below; a uniform one is one
// ring whatever its style.
static inline std::optional<std::pair<BorderEdge, BorderSide>> border_stroke(
    const Border &border, float roundness, std::bitset<4> corners) {
  if (border.is_uniform())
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

// Which edge a widget wears this frame, resolved once so the two renderers
// can't disagree about the state. Pressed wins per edge over hover, hover
// over the resting edge, and a set-but-empty slot takes the edge away in
// that state rather than falling through (see StateEdges).
//
// The states are the ones the fill already reads, with two deliberate
// differences. Hover is Split-only like the fill, because the ring is the
// only highlight in FollowsMostRecentInput, but skip_hover_override doesn't
// reach here: it names the fill, and an edge that rises without a colour
// change is the toolbar case this exists for. Pressed paints in either mode
// -- a press is the most recent input by definition -- and it needs active
// AND hot, so a future hysteresis that clears hot on a drag away un-presses
// the button visually instead of leaving it sunken. A disabled widget
// doesn't react at all, even though the hit resolver still lets it be hot.
template <typename InputAction>
static inline std::pair<bool, bool>
edge_states(const UIContext<InputAction> &context, const Entity &entity) {
  if (is_disabled(entity))
    return {false, false};
  const bool hot = context.is_hot(entity.id);
  const bool pressed =
      hot && context.is_active(entity.id) && context.mouse.left_down;
  const bool hovered =
      hot && context.theme.highlight_mode == HighlightMode::Split;
  return {hovered, pressed};
}

template <typename InputAction>
static inline std::optional<Border>
border_for(const UIContext<InputAction> &context, const Entity &entity) {
  if (entity.has<HasStateEdges>()) {
    const auto &[hovered, pressed] = edge_states(context, entity);
    const StateEdges &edges = entity.get<HasStateEdges>().edges;
    if (pressed && edges.pressed_border)
      return *edges.pressed_border;
    if (hovered && edges.hover_border)
      return *edges.hover_border;
  }
  if (entity.has<HasBorder>())
    return entity.get<HasBorder>().border;
  return {};
}

template <typename InputAction>
static inline std::optional<BevelBorder>
bevel_for(const UIContext<InputAction> &context, const Entity &entity) {
  if (entity.has<HasStateEdges>()) {
    const auto &[hovered, pressed] = edge_states(context, entity);
    const StateEdges &edges = entity.get<HasStateEdges>().edges;
    if (pressed && edges.pressed_bevel)
      return *edges.pressed_bevel;
    if (hovered && edges.hover_bevel)
      return *edges.hover_bevel;
  }
  if (entity.has<HasBevelBorder>())
    return entity.get<HasBevelBorder>().bevel;
  return {};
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
  bool dotted = false;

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
  ring.dotted =
      cmp.focus_ring_dotted.value_or(context.theme.focus_ring_dotted);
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


// The dotted ring as border strokes, for the painter #709 built: one
// continuous run around the rounded outline, clipped by centreline arc
// length, so a dot straddling a corner stays one dot. Lengths come from
// border_dash_lengths, which makes a dotted ring and a dotted border of the
// same thickness agree.
//
// Geometry is the solid stack's, translated. The solid ring inks 1px lines
// outward from rect, while a border inks its thickness inward from the rect
// it's given, so the main stroke starts thickness-1 out and lands on the
// same band. A fractional thickness is where they part: the solid loop
// rounds up to whole lines, and the dotted band is the thickness asked for.
// The contrast hairlines get the same pattern, since solid lines either
// side of the dots would read as a solid ring with a texture.
template <typename Fn>
void for_each_dotted_focus_stroke(const FocusRing &ring, Fn &&fn) {
  const auto pattern = [](float thickness) {
    return border_dash_lengths(
        BorderSide{Color{}, pixels(thickness),
                   BorderStyle::Dotted});
  };
  if (ring.contrast_edges)
    fn(ring.outer_contrast(), ring.roundness_at(ring.thickness), 1.f,
       ring.contrast, pattern(1.f));
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    fn(ring.inner_contrast(), ring.roundness_at(-1.f), 1.f, ring.contrast,
       pattern(1.f));
  const float out = std::max(0.f, ring.thickness - 1.f);
  fn(ring.expanded(out), ring.roundness_at(out), ring.thickness, ring.color,
     pattern(ring.thickness));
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
  if (ring.dotted) {
    for_each_dotted_focus_stroke(
        ring, [&](RectangleType rect, float roundness, float thickness,
                  Color color, const std::vector<float> &pattern) {
          draw_dashed_border(rect, roundness, ring.segments, ring.corners,
                             thickness, color, pattern);
        });
    pop_rotation();
    if (paint.clip) end_scissor_mode();
    return;
  }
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
  if (ring.dotted) {
    for_each_dotted_focus_stroke(
        ring, [&](RectangleType rect, float roundness, float thickness,
                  Color color, const std::vector<float> &pattern) {
          buffer.add_border(rect, color, roundness, ring.segments, ring.corners,
                            thickness, paint.layer, paint.entity_id,
                            BorderEdge::All, paint.rotation,
                            paint.rotation_pivot.x, paint.rotation_pivot.y,
                            pattern);
        });
    if (paint.clip) buffer.add_scissor_end(paint.layer, paint.entity_id);
    return;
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

struct RowRegionPaint {
  EntityID entity_id;
  size_t after_command;
  int layer;
  bool background;
};

// Card backgrounds go right after the list and borders after its last
// same-layer descendant, so the border is over the rows it clips, under
// anything the caller raised above them, and never an entity of its own.
template <typename InputAction>
inline std::vector<RowRegionPaint>
prepare_row_region_paints(const UIContext<InputAction> &context) {
  std::vector<RowRegionPaint> out;
  for (size_t i = 0; i < context.render_cmds.size(); ++i) {
    auto opt = UICollectionHolder::getEntityForID(context.render_cmds[i].id);
    if (!opt.valid() || !opt->template has<HasVirtualRowRegions>() ||
        opt->template get<HasVirtualRowRegions>().built.empty())
      continue;
    const Entity &entity = opt.asE();
    if (is_hidden_for_render(entity))
      continue;
    std::set<EntityID> descendants{entity.id};
    std::vector<EntityID> pending{entity.id};
    while (!pending.empty()) {
      const auto id = pending.back();
      pending.pop_back();
      auto child = UICollectionHolder::getEntityForID(id);
      if (!child.valid() || !child->template has<UIComponent>())
        continue;
      for (auto next : child->template get<UIComponent>().children)
        if (descendants.insert(next).second)
          pending.push_back(next);
    }
    size_t after = i;
    for (size_t j = context.render_cmds.size(); j > 0; --j)
      if (context.render_cmds[j - 1].layer == context.render_cmds[i].layer &&
          descendants.contains(context.render_cmds[j - 1].id)) {
        after = j - 1;
        break;
      }
    out.push_back({entity.id, i, context.render_cmds[i].layer, true});
    out.push_back({entity.id, after, context.render_cmds[i].layer, false});
  }
  return out;
}

inline std::optional<RectangleType>
row_region_viewport(const Entity &entity) {
  RectangleType view = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    view = entity.get<HasUIModifiers>().apply_modifier(view);
  view = apply_ancestor_transform(entity, view);
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  return has_clip ? intersect_rects(view, clip) : view;
}

template <typename Fill, typename Border>
inline void for_each_row_region(const RowRegionPaint &paint, Fill &&fill,
                                Border &&border) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasVirtualRowRegions>())
    return;
  const Entity &entity = opt.asE();
  const float opacity = compute_effective_opacity(entity);
  for (const auto &region : entity.get<HasVirtualRowRegions>().built) {
    const auto rect = virtual_row_region_rect(region.geometry);
    if (!rect || rect->width <= 0.f || rect->height <= 0.f)
      continue;
    const float roundness =
        resolve_roundness(region.corner_radius, 0.f, *rect);
    if (paint.background) {
      if (region.background && region.background->a > 0)
        fill(*rect, colors::opacity_pct(*region.background, opacity),
             roundness, region.corners);
    } else if (region.border_thickness > 0.f && region.border_color.a > 0) {
      border(*rect, colors::opacity_pct(region.border_color, opacity),
             roundness, region.corners, region.border_thickness);
    }
  }
}

inline void draw_row_region_paint(const RowRegionPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid())
    return;
  const auto clip = row_region_viewport(opt.asE());
  if (!clip || clip->width <= 0.f || clip->height <= 0.f)
    return;
  begin_scissor_mode(static_cast<int>(clip->x), static_cast<int>(clip->y),
                     static_cast<int>(clip->width),
                     static_cast<int>(clip->height));
  capture::Scope attribute(paint.entity_id, paint.layer);
  for_each_row_region(
      paint,
      [](RectangleType rect, Color color, float roundness,
         std::bitset<4> corners) {
        draw_rectangle_rounded(rect, roundness, 12, color, corners);
      },
      [](RectangleType rect, Color color, float roundness,
         std::bitset<4> corners, float thickness) {
        draw_uniform_border(rect, roundness, 12, corners, thickness, color);
      });
  end_scissor_mode();
}

inline void collect_row_region_paint(RenderCommandBuffer &buffer,
                                     const RowRegionPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid())
    return;
  const auto clip = row_region_viewport(opt.asE());
  if (!clip || clip->width <= 0.f || clip->height <= 0.f)
    return;
  buffer.add_scissor_start(static_cast<int>(clip->x),
                           static_cast<int>(clip->y),
                           static_cast<int>(clip->width),
                           static_cast<int>(clip->height), paint.layer,
                           paint.entity_id);
  for_each_row_region(
      paint,
      [&](RectangleType rect, Color color, float roundness,
          std::bitset<4> corners) {
        buffer.add_rounded_rectangle(rect, color, roundness, 12, corners,
                                     paint.layer, paint.entity_id);
      },
      [&](RectangleType rect, Color color, float roundness,
          std::bitset<4> corners, float thickness) {
        buffer.add_border(rect, color, roundness, 12, corners, thickness,
                          paint.layer, paint.entity_id);
      });
  buffer.add_scissor_end(paint.layer, paint.entity_id);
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
                     const TextEffects &effects = {},
                     bool tabular_numbers = false) {
  return detail::measure_wrapped(
      std::string(text), max_width, [&](const std::string &s) {
        Vector2Type v = detail::measure_with_tabular(
            s, tabular_numbers, [&](const std::string &one) {
              return cache.measure(one, font_name, font_size, spacing);
            });
        v.x *= effects.scale_x();
        return v;
      });
}

namespace detail {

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
  const detail::LabelScreenBox where =
      detail::label_screen_box(entity, cmp, theme.ui_scale);
  // The layout borrows the active face for the length of one question
  // and puts it back, which is why a const manager can still answer.
  const detail::LabelLayout layout = detail::layout_entity_label(
      entity, const_cast<ui::FontManager &>(fm), theme, screen_height,
      where.draw_rect, Color{}, hasLabel.effects(), false);
  Vector2Type origin{layout.positioned.rect.x, layout.positioned.rect.y};
  for (const detail::LaidOutLine &line : layout.lines) {
    if (line.drawn && !line.runs.empty()) {
      origin = line.runs.front().glyph;
      break;
    }
  }
  return ResolvedTextOrigin{
      .origin = origin,
      .font_size = layout.font_size,
      .inset = layout.inset,
      .laid_out_rect = where.draw_rect,
      .text_fits = layout.text_fits,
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

// Selection is a byte range like any other, so it paints the rects the
// label's own layout gives that range. It kept a plain-text cache of its
// own before, which put the band in the wrong place under a bold run, an
// ellipsis or an auto-fitted size -- exactly the labels where a caller
// could least afford to guess.
template <typename InputAction, typename DrawRect>
inline void paint_label_text_selection(UIContext<InputAction> &context,
                                       Entity &entity,
                                       const detail::LabelLayout &layout,
                                       DrawRect &&draw) {
  if (!entity.template has<HasSelectableText>() ||
      context.text_selection_entity != entity.id || !context.has_selection())
    return;
  const auto range = context.selection_range();
  for (const RectangleType &r : layout.rects_for(range.start, range.end))
    draw(r, context.theme.selection);
}

namespace detail {

// The immediate sink for a laid-out label. Every run already knows its
// face and where its glyphs start, so nothing here measures or aligns.
inline void draw_label_layout(FontManager &fonts, const LabelLayout &layout,
                              const std::optional<TextStroke> &stroke,
                              float rotation, float rot_center_x,
                              float rot_center_y, bool register_runs = false) {
  const float center_x = rot_center_x != 0.f || rot_center_y != 0.f
                             ? rot_center_x
                             : layout.box.x + layout.box.width * 0.5f;
  const float center_y = rot_center_x != 0.f || rot_center_y != 0.f
                             ? rot_center_y
                             : layout.box.y + layout.box.height * 0.5f;
  const auto paint_turned = [&](RectangleType r, Color c) {
    with_text_paint_rotation(r, rotation, center_x, center_y,
                             [&] { draw_rectangle(r, c); });
  };
  for (const LaidOutLine &line : layout.lines) {
    if (!line.drawn)
      continue;
    // Every highlight first, so a band can't cover a neighbour's overhang
    // and a strike stays on top of the band it crosses.
    for (const LaidOutRun &run : line.runs)
      if (run.background)
        paint_turned(*run.background, run.background_color);
    for (const LaidOutRun &run : line.runs) {
      if (run.object()) {
        if (const auto tex = inline_object_texture(*run.span->object))
          // position_texture's convention: dest is the bottom-right,
          // because the origin passed along is the whole size.
          texture_manager::draw_texture_pro(
              tex->texture, tex->source,
              {run.rect.x + run.rect.width,
               run.rect.y + (layout.line_height + layout.font_size) * 0.5f,
               run.rect.width, layout.font_size},
              Vector2Type{run.rect.width, layout.font_size}, 0.f, run.color);
        continue;
      }
      if (run.text.empty())
        continue;
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
      if (register_runs && testing::test_input::detail::test_mode) {
        auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>();
        testing::VisibleTextRegistry::instance().register_text_if_visible(
            std::string(run.text), run.rect.x, run.rect.y, run.rect.width,
            run.rect.height, pcr ? static_cast<float>(pcr->width()) : 1280.f,
            pcr ? static_cast<float>(pcr->height()) : 720.f);
      }
#else
      (void)register_runs;
#endif
      text_effect::draw_line(fonts.get_font(run.font_name),
                             std::string(run.text), run.glyph, run.font_size,
                             run.spacing, run.color, stroke, run.effects,
                             layout.advance.tabular_numbers, rotation,
                             center_x, center_y);
      for (const RectangleType &rule : run.rules)
        paint_turned(rule, run.decoration_color);
    }
  }
}

// The batched sink, over the same lines. A text command carries a rect
// and an alignment and the executor centres the glyphs in it, so the
// rect handed over is the glyphs' own box read left: the executor then
// lands them where the layout put them instead of aligning a second time.
inline void collect_label_layout(RenderCommandBuffer &buffer,
                                 const LabelLayout &layout, int layer,
                                 EntityID entity_id,
                                 const std::optional<TextStroke> &stroke,
                                 float rotation, float rot_center_x,
                                 float rot_center_y) {
  for (const LaidOutLine &line : layout.lines) {
    if (!line.drawn)
      continue;
    for (const LaidOutRun &run : line.runs)
      if (run.background)
        buffer.add_rectangle(*run.background, run.background_color, layer,
                             entity_id, rotation, rot_center_x, rot_center_y);
    for (const LaidOutRun &run : line.runs) {
      if (run.object()) {
        if (const auto tex = inline_object_texture(*run.span->object))
          buffer.add_image(
              {run.rect.x + run.rect.width,
               run.rect.y + (layout.line_height + layout.font_size) * 0.5f,
               run.rect.width, layout.font_size},
              tex->source, tex->texture, run.color, layer, entity_id, -1,
              rotation, rot_center_x, rot_center_y);
        continue;
      }
      if (run.text.empty())
        continue;
      buffer.add_text(
          RectangleType{run.glyph.x, run.glyph.y, run.rect.width,
                        run.measured_height},
          std::string(run.text), run.font_name, run.font_size, run.color,
          TextAlignment::Left, layer, entity_id, stroke, std::nullopt,
          rotation, rot_center_x, rot_center_y, run.spacing - 1.f,
          run.effects, layout.advance.tabular_numbers);
      for (const RectangleType &rule : run.rules)
        buffer.add_rectangle(rule, run.decoration_color, layer, entity_id,
                             rotation, rot_center_x, rot_center_y);
    }
  }
}


} // namespace detail

/// Draw a prepared layout with its box's top left at `origin`, without
/// laying anything out again. The glyphs land where the layout put
/// them, which is where a label would have drawn them, because it's the
/// same layout -- the only difference is when it ran.
///
/// Nothing clips this to the prepared box. A label gets an own-box
/// scissor from the renderer that owns its widget, and a stored layout
/// has no widget, so an over-wide line draws past its box the way its
/// rects say it does. Scissor it yourself if that's wrong for the
/// surface. A stale layout still draws, in faces that may have moved;
/// check stale() or go through PreparedTextCache, which does.
inline void draw_prepared_text(FontManager &fonts, const PreparedText &text,
                               Vector2Type origin,
                               const std::optional<TextStroke> &stroke =
                                   std::nullopt,
                               float rotation = 0.f, float rot_center_x = 0.f,
                               float rot_center_y = 0.f) {
  const float center_x = rot_center_x != 0.f || rot_center_y != 0.f
                             ? rot_center_x
                             : origin.x + text.box.width * 0.5f;
  const float center_y = rot_center_x != 0.f || rot_center_y != 0.f
                             ? rot_center_y
                             : origin.y + text.box.height * 0.5f;
  const auto shifted = [&](RectangleType r) {
    return RectangleType{origin.x + r.x, origin.y + r.y, r.width, r.height};
  };
  const auto paint_turned = [&](RectangleType r, Color c) {
    with_text_paint_rotation(r, rotation, center_x, center_y,
                             [&] { draw_rectangle(r, c); });
  };
  for (const PreparedTextLine &line : text.lines) {
    if (!line.drawn)
      continue;
    for (const PreparedTextRun &run : line.runs)
      if (run.background)
        paint_turned(shifted(*run.background), run.background_color);
    for (const PreparedTextRun &run : line.runs) {
      const RectangleType rect = shifted(run.rect);
      if (run.object()) {
        if (const auto tex = inline_object_texture(*run.span.object))
          texture_manager::draw_texture_pro(
              tex->texture, tex->source,
              {rect.x + rect.width,
               rect.y + (text.line_height + text.font_size) * 0.5f,
               rect.width, text.font_size},
              Vector2Type{rect.width, text.font_size}, 0.f, run.span.color);
        continue;
      }
      if (run.text.empty())
        continue;
      text_effect::draw_line(
          fonts.get_font(run.font_name), run.text,
          {origin.x + run.glyph.x, origin.y + run.glyph.y}, run.font_size,
          run.spacing, run.span.color, stroke, run.effects,
          text.advance.tabular_numbers, rotation, center_x, center_y);
      for (const RectangleType &rule : run.rules)
        paint_turned(shifted(rule), run.decoration_color);
    }
  }
}

/// The batched half: the same runs as commands, at the layer and entity
/// the caller is painting for. The rect a run hands over is its glyphs'
/// own box read left, exactly as collect_label_layout does, so the
/// executor lands them where the layout put them.
inline void collect_prepared_text(RenderCommandBuffer &buffer,
                                  const PreparedText &text, Vector2Type origin,
                                  int layer, EntityID entity_id = -1,
                                  const std::optional<TextStroke> &stroke =
                                      std::nullopt,
                                  float rotation = 0.f,
                                  float rot_center_x = 0.f,
                                  float rot_center_y = 0.f) {
  const auto shifted = [&](RectangleType r) {
    return RectangleType{origin.x + r.x, origin.y + r.y, r.width, r.height};
  };
  for (const PreparedTextLine &line : text.lines) {
    if (!line.drawn)
      continue;
    for (const PreparedTextRun &run : line.runs)
      if (run.background)
        buffer.add_rectangle(shifted(*run.background), run.background_color,
                             layer, entity_id, rotation, rot_center_x,
                             rot_center_y);
    for (const PreparedTextRun &run : line.runs) {
      const RectangleType rect = shifted(run.rect);
      if (run.object()) {
        if (const auto tex = inline_object_texture(*run.span.object))
          buffer.add_image(
              {rect.x + rect.width,
               rect.y + (text.line_height + text.font_size) * 0.5f,
               rect.width, text.font_size},
              tex->source, tex->texture, run.span.color, layer, entity_id, -1,
              rotation, rot_center_x, rot_center_y);
        continue;
      }
      if (run.text.empty())
        continue;
      buffer.add_text(
          RectangleType{origin.x + run.glyph.x, origin.y + run.glyph.y,
                        run.rect.width, run.measured_height},
          run.text, run.font_name, run.font_size, run.span.color,
          TextAlignment::Left, layer, entity_id, stroke, std::nullopt,
          rotation, rot_center_x, rot_center_y, run.spacing - 1.f,
          run.effects, text.advance.tabular_numbers);
      for (const RectangleType &rule : run.rules)
        buffer.add_rectangle(shifted(rule), run.decoration_color, layer,
                             entity_id, rotation, rot_center_x, rot_center_y);
    }
  }
}

namespace detail {
// The e2e fit probe reads these off the label, in both renderers.
inline void record_label_fit(Entity &entity, const LabelLayout &layout) {
  entity.get<HasLabel>().measured_text_width = layout.positioned.text_width;
  entity.get<HasLabel>().measured_font_size = layout.positioned.rect.height;
  entity.get<HasLabel>().measured_text_inset = layout.inset;
}
} // namespace detail

static inline bool draw_text_in_rect(
    const ui::FontManager &fm, const std::string &text, RectangleType rect,
    TextAlignment alignment, Color color, bool show_debug_indicator = false,
    const std::optional<TextStroke> &stroke = std::nullopt,
    const std::optional<TextShadow> &shadow = std::nullopt,
    float rotation = 0.0f, float rot_center_x = 0.0f, float rot_center_y = 0.0f,
    TextOverflow text_overflow = TextOverflow::Clip,
    float letter_spacing = 0.0f,
    float explicit_font_size = 0.0f,
    // False for a caller that clips on purpose, or is only asking where
    // the text would land.
    bool report_overflow = true,
    Vector2Type inset = default_text_inset(),
    bool register_text = true,
    // Pinned row height; 0 means the measured one. It stacks the multiline
    // split and, with a pinned font size, decides whether the text fits.
    float line_height_px = 0.0f, TextEffects effects = {},
    TextAdvance advance = {}, TextPositionResult *measured = nullptr) {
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
  detail::LabelLayoutRequest req;
  req.text = &text;
  req.rect = rect;
  req.alignment = alignment;
  req.overflow = text_overflow;
  req.inset = inset;
  req.explicit_font_size = explicit_font_size;
  req.letter_spacing = letter_spacing;
  req.advance = advance;
  req.line_height_px = line_height_px;
  req.effects = effects;
  req.base_font = fm.active_font;
  req.plain_color = color;
  req.report_overflow = report_overflow;
  // As in resolved_text_origin: the active face is borrowed and restored.
  auto &fonts = const_cast<ui::FontManager &>(fm);
  const detail::LabelLayout layout = detail::layout_label(fonts, req);
  if (measured)
    *measured = layout.positioned;
  if (show_debug_indicator && !layout.text_fits)
    detail::draw_text_overflow_debug(rect);
  detail::draw_label_layout(fonts, layout, stroke, rotation, rot_center_x,
                            rot_center_y);
  return layout.truncated;
}

// Coloured runs through the label layout, so a free call and a widget
// break, align and ellipsise in the same places. `joined` may be empty;
// the layout joins the runs itself when it is.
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
    float line_height_px = 0.0f, TextEffects effects = {},
    TextAdvance advance = {}, float opacity = 1.0f,
    TextPositionResult *measured = nullptr) {
  if (runs.empty() || rect.width <= 0.f)
    return false;
  if (!effects.shadow.has_value())
    effects.shadow = shadow;
  detail::LabelLayoutRequest req;
  req.text = &joined;
  req.spans = &runs;
  req.rect = rect;
  req.alignment = alignment;
  req.overflow = text_overflow;
  req.inset = inset;
  req.explicit_font_size = explicit_font_size;
  req.letter_spacing = letter_spacing;
  req.advance = advance;
  req.run_opacity = opacity;
  req.line_height_px = line_height_px;
  req.effects = effects;
  req.base_font = fm.active_font;
  const detail::LabelLayout layout = detail::layout_label(fm, req);
  if (measured)
    *measured = layout.positioned;
  if (show_debug_indicator && !layout.text_fits)
    detail::draw_text_overflow_debug(rect);
  detail::draw_label_layout(fm, layout, stroke, rotation, rot_center_x,
                            rot_center_y, register_text);
  return layout.truncated;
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

  void render_bevel(UIContext<InputAction> &context, const Entity &entity,
                    RectangleType draw_rect, float effective_opacity) {
    const auto bevel = detail::bevel_for(context, entity);
    if (!bevel)
      return;
    Color base_fill = entity.has<HasColor>()
                          ? entity.get<HasColor>().color()
                          : colors::UI_WHITE;
    if (effective_opacity < 1.0f)
      base_fill = colors::opacity_pct(base_fill, effective_opacity);
    detail::emit_bevel(draw_rect, *bevel, base_fill,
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

    render_bevel(context, entity, draw_rect, effective_opacity);

    // Render circular progress if present (uses ring primitives instead of
    // rectangles)
    render_circular_progress(entity, draw_rect, effective_opacity);

    if (auto state_border = detail::border_for(context, entity)) {
      const Border border = detail::resolve_border(
          *state_border, context.screen_height,
          cmp.resolved_scaling_mode, context.theme.ui_scale);
      if (border.has_border()) {
        if (auto stroke = detail::border_stroke(border, roundness, corner_settings)) {
          const auto &[edge, side] = *stroke;
          const Color color =
              colors::opacity_pct(side.color, effective_opacity);
          const std::vector<float> pattern = detail::border_dash_lengths(side);
          if (!pattern.empty() && edge == BorderEdge::All)
            draw_dashed_border(draw_rect, roundness, segments, corner_settings,
                               side.thickness.value, color, pattern);
          else
            draw_uniform_border(draw_rect, roundness, segments, corner_settings,
                                side.thickness.value, color, edge);
        } else {
          detail::for_each_per_side_border(
              border, draw_rect, effective_opacity,
              [](RectangleType r, Color c) { draw_rectangle(r, c); });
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

      const detail::LabelLayout layout = detail::layout_entity_label(
          entity, font_manager, context.theme, context.screen_height,
          text_rect, font_col, effects, true, effective_opacity);
      detail::record_label_fit(entity, layout);
      const RectangleType label_rect = layout.box;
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
      if (SHOW_TEXT_OVERFLOW_DEBUG && !layout.text_fits)
        detail::draw_text_overflow_debug(label_rect);
      paint_label_text_selection(
          context, entity, layout,
          [](const RectangleType &r, Color c) { draw_rectangle(r, c); });
      entity.get<HasLabel>().truncated = layout.truncated;
      // Rotation is 0 on purpose: this entity already sits under
      // push_rotation, and raylib text also applies the argument itself,
      // so handing it over again turned immediate labels twice as far as
      // their own box. Sokol took the matrix, which is why only one
      // backend looked wrong.
      detail::draw_label_layout(font_manager, layout, stroke, 0.f, 0.f, 0.f);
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
                       HasNineSliceBorder, HasBevelBorder, HasStateEdges, ui::HasImage,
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
    const auto region_paints = detail::prepare_row_region_paints(context);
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
      for (const auto &region : region_paints)
        if (region.after_command == index)
          detail::draw_row_region_paint(region);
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

  void collect_bevel(RenderCommandBuffer &buffer,
                     UIContext<InputAction> &context, const Entity &entity,
                     RectangleType draw_rect, float effective_opacity,
                     int layer, float rotation = 0.f,
                     Vector2Type rot_center = {}) {
    const auto bevel = detail::bevel_for(context, entity);
    if (!bevel)
      return;
    Color base_fill = entity.has<HasColor>()
                          ? entity.get<HasColor>().color()
                          : colors::UI_WHITE;
    if (effective_opacity < 1.0f)
      base_fill = colors::opacity_pct(base_fill, effective_opacity);
    detail::emit_bevel(draw_rect, *bevel,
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
    collect_bevel(buffer, context, entity, draw_rect, effective_opacity, layer,
                  rotation, world.rot_center);

    // Circular progress
    collect_circular_progress(buffer, entity, draw_rect, effective_opacity,
                              layer, rotation);

    // Border
    if (auto state_border = detail::border_for(context, entity)) {
      const Border border = detail::resolve_border(
          *state_border, context.screen_height,
          cmp.resolved_scaling_mode, context.theme.ui_scale);
      if (border.has_border()) {
        if (auto stroke = detail::border_stroke(border, roundness, corner_settings)) {
          const auto &[edge, side] = *stroke;
          const std::vector<float> pattern =
              edge == BorderEdge::All ? detail::border_dash_lengths(side)
                                      : std::vector<float>{};
          buffer.add_border(draw_rect, colors::opacity_pct(side.color, effective_opacity), roundness,
                            segments, corner_settings, side.thickness.value, layer, entity.id, edge,
                            rotation, world_center_x, world_center_y, pattern);
        } else {
          detail::for_each_per_side_border(
              border, draw_rect, effective_opacity,
              [&](RectangleType r, Color c) {
                buffer.add_rounded_rectangle(r, c, 0.f, 1, corner_settings,
                                             layer, entity.id, rotation,
                                             world_center_x, world_center_y);
              });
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

      // An element that clips on purpose has already answered the
      // question the overflow warning asks.
      const detail::LabelLayout layout = detail::layout_entity_label(
          entity, font_manager, context.theme, context.screen_height,
          text_rect, font_col, effects,
          !entity.template has<HasClipChildren>(), effective_opacity);
      detail::record_label_fit(entity, layout);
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
      if (layout.font_size >= 1.f) {
        if (clip_label)
          buffer.add_scissor_start(
              static_cast<int>(label_clip.x), static_cast<int>(label_clip.y),
              static_cast<int>(label_clip.width),
              static_cast<int>(label_clip.height), layer, entity.id);
        if (SHOW_TEXT_OVERFLOW_DEBUG && !layout.text_fits) {
          const RectangleType dr = layout.box;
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
        entity.get<HasLabel>().truncated = layout.truncated;
        const float centerX = world_center_x;
        const float centerY = world_center_y;
        paint_label_text_selection(
            context, entity, layout,
            [&](const RectangleType &r, Color c) {
              buffer.add_rectangle(r, c, layer, entity.id, rotation,
                                   world_center_x, world_center_y);
            });

        if (layout.block && entity.template has<HasTextUnitMotion>()) {
          static std::atomic_bool warned_unit_motion_wrapped{false};
          if (!warned_unit_motion_wrapped.exchange(true))
            log_warn("per-unit text motion is skipped for wrapped text "
                     "(entity {}); the label draws without unit animation",
                     entity.id);
        }
        // Per-unit motion is the one label this layout doesn't describe:
        // the glyphs are deliberately away from rest, which is also why
        // text_rects() answers nothing for it. Everything else collects
        // the shared lines.
        // A cleared label has no lines, but its exiting units still have
        // somewhere to fade from.
        const bool per_unit =
            !layout.block && entity.template has<HasTextUnitMotion>() &&
            hasLabel.alignment == TextAlignment::Left &&
            ((layout.lines.empty() && hasLabel.label.empty()) ||
             (layout.lines.size() == 1 &&
              layout.lines.front().end == hasLabel.label.size() &&
              !layout.lines.front().runs.empty() &&
              layout.lines.front().runs.front().text.size() ==
                  hasLabel.label.size())) &&
            hasLabel.label.find('\n') == std::string::npos;
        if (per_unit) {
          const auto &units = entity.template get<HasTextUnitMotion>();
          const std::string resolved = layout.component_face;
          Font font = font_manager.get_font(resolved);
          const float font_size = layout.font_size;
          const float spacing = layout.spacing;
          std::vector<TextUnitInstance> instances;
          instances.reserve(units.spans.size());
          float prefix_w = 0.f;
          size_t prev_end = 0;
          // Units advance by tabular cells too, or an animated number
          // would shuffle its neighbours on every digit change.
          const auto unit_measure = [&](const std::string &one) {
            return measure_text(font, one.c_str(), font_size, spacing);
          };
          const auto unit_width = [&](const std::string &one) {
            return detail::measure_with_tabular(
                       one, hasLabel.advance.tabular_numbers, unit_measure)
                       .x *
                   effects.scale_x();
          };
          const float total_w = unit_width(hasLabel.label);
          for (size_t i = 0; i < units.spans.size(); ++i) {
            const UnitSpan &sp = units.spans[i];
            if (sp.begin > prev_end)
              prefix_w += unit_width(
                  hasLabel.label.substr(prev_end, sp.begin - prev_end));
            const UnitDraw d = unit_draw(entity, i);
            const float w = unit_width(units.units[i]);
            const float centre =
                hasLabel.advance.tabular_numbers && units.units[i].size() == 1 &&
                        detail::is_tabular_digit(units.units[i][0])
                    ? (w - unit_measure(units.units[i]).x * effects.scale_x()) *
                          0.5f
                    : 0.f;
            if (d.opacity > 0.f) {
              TextUnitInstance instance{units.units[i].c_str(),
                                        prefix_w + centre + d.x,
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
          // Units the text lost, still fading where they stood. They go
          // after the live ones so a replacement reads on top of what it
          // replaced, and their x is the sum of the pieces that preceded
          // them rather than anything about the text that's here now.
          for (const ExitingUnit &exit : units.exits) {
            const UnitDraw d = unit_draw_at(entity, exit.key);
            if (d.opacity <= 0.f)
              continue;
            float x = 0.f;
            for (const std::string &piece : exit.before)
              x += unit_width(piece);
            // Where it stood includes its tabular cell, or a changed
            // digit's ghost fades beside the column it left.
            const float w = unit_width(exit.text);
            const float centre =
                hasLabel.advance.tabular_numbers && exit.text.size() == 1 &&
                        detail::is_tabular_digit(exit.text[0])
                    ? (w - unit_measure(exit.text).x * effects.scale_x()) *
                          0.5f
                    : 0.f;
            TextUnitInstance instance{exit.text.c_str(), x + centre + d.x, d.y,
                                      font_size * d.scale,
                                      colors::opacity_pct(font_col, d.opacity)};
            if (effects.has_gradient() && total_w > 0.f) {
              const TextGradient slice = effects.gradient->slice(
                  x / total_w, (x + w) / total_w);
              instance.has_gradient = true;
              instance.gradient_from = colors::opacity_pct(slice.from, d.opacity);
              instance.gradient_to = colors::opacity_pct(slice.to, d.opacity);
              instance.gradient_horizontal = slice.horizontal;
            }
            instances.push_back(instance);
          }
          if (!instances.empty())
            buffer.add_text_units(
                RectangleType{layout.box.x + layout.inset.x, layout.box.y,
                              std::max(0.f, layout.box.width -
                                                2.f * layout.inset.x),
                              layout.box.height},
                instances.data(), instances.size(), resolved,
                                  layer, entity.id, stroke, std::nullopt, rotation, centerX, centerY,
                                  layout.spacing - 1.f, effects);
        } else {
          detail::collect_label_layout(buffer, layout, layer, entity.id,
                                       stroke, rotation, centerX, centerY);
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
        const RectangleType visibility_bounds = layout.box;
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
                       HasNineSliceBorder, HasBevelBorder, HasStateEdges, ui::HasImage,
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
    const auto region_paints = detail::prepare_row_region_paints(context);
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
      for (const auto &region : region_paints)
        if (region.after_command == index)
          detail::collect_row_region_paint(buffer, region);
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
