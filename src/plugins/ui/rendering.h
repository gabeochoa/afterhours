#pragma once

#include <set>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../../drawing_helpers.h"
#include "../../ecs.h"
#include "../../offscreen_layer.h"
#include "../../font_helper.h"
#include "../../logging.h"
#include "../../low_level_draw.h"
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



// One painted box of a compound widget. The name is the debug name the
// child entity used to carry, so "where is the knob" stays askable after
// the entity goes away -- tests and debug overlays were the main reason
// those entities looked load-bearing.
struct WidgetPart {
  std::string_view name;
  RectangleType rect{};
  WidgetPartStyle style;
  std::string_view debug_name;
};
struct WidgetParts {
  std::array<WidgetPart, 4> parts{};
  std::size_t count = 0;
  [[nodiscard]] const WidgetPart *begin() const { return parts.data(); }
  [[nodiscard]] const WidgetPart *end() const { return parts.data() + count; }
  [[nodiscard]] const WidgetPart *find(std::string_view name) const {
    for (const WidgetPart &part : *this)
      if (part.name == name || part.debug_name == name)
        return &part;
    return nullptr;
  }
};

// Geometry for HasWidgetParts, shared by both renderers so they cannot
// drift. Every number here is the one layout used to produce from the
// child configs in imm_value.h and imm_controls.h; the difference is that
// it's computed from the owner's final rect instead of last frame's, which
// is why a styled slider no longer spends its first frame with the knob in
// the wrong place.
inline WidgetParts widget_parts_for(const Entity &entity,
                                    RectangleType owner, float screen_width,
                                    float screen_height, ScalingMode mode,
                                    float ui_scale) {
  WidgetParts out;
  if (!entity.has<HasWidgetParts>())
    return out;
  const HasWidgetParts &w = entity.get<HasWidgetParts>();
  const auto add = [&](std::string_view name, RectangleType rect,
                       const WidgetPartStyle &style,
                       std::string_view debug_name = {}) {
    out.parts[out.count++] = WidgetPart{name, rect, style, debug_name};
  };
  switch (w.kind) {
  case HasWidgetParts::Kind::ProgressBar: {
    add("progress_track", owner, w.track, w.track_name);
    if (w.has_fill)
      add("progress_fill",
          {owner.x + owner.width * w.fill_from, owner.y,
           owner.width * (w.value - w.fill_from), owner.height},
          w.fill, w.fill_name);
    break;
  }
  case HasWidgetParts::Kind::Slider: {
    if (!w.styled) {
      // The background entity is the track; the handle is a quarter of it
      // and travels the other three quarters.
      add("slider_handle",
          {owner.x + owner.width * w.value * 0.75f, owner.y,
           owner.width * 0.25f, owner.height},
          w.handle, w.handle_name);
      break;
    }
    const float knob = w.knob_size.dim == Dim::Percent
                           ? w.knob_size.value * owner.width
                           : w.knob_size.dim == Dim::Pixels
                                 ? w.knob_size.value
                                 : resolve_to_pixels(w.knob_size, screen_width,
                                                     mode, ui_scale,
                                                     screen_height,
                                                     screen_width);
    const float thickness =
        w.track_thickness.dim == Dim::Percent
            ? w.track_thickness.value * owner.height
            : resolve_to_pixels(w.track_thickness, screen_height, mode,
                                ui_scale, screen_height);
    const RectangleType track{owner.x,
                              owner.y + (owner.height - thickness) * 0.5f,
                              owner.width, thickness};
    const float travel = std::max(0.f, owner.width - knob);
    add("slider_track", track, w.track, w.track_name);
    // The fill ends under the centre of the knob, not at its edge.
    add("slider_fill",
        {track.x, track.y, w.value * travel + knob * 0.5f, track.height},
        w.fill, w.fill_name);
    add("slider_handle",
        {owner.x + w.value * travel,
         owner.y + (owner.height - knob) * 0.5f, knob, knob},
        w.handle, w.handle_name);
    break;
  }
  case HasWidgetParts::Kind::ToggleKnob: {
    RectangleType knob = w.handle_rect.value_or(
        RectangleType{4.f + 24.f * w.value, 4.f, 20.f, 20.f});
    knob.x += owner.x;
    knob.y += owner.y;
    add("toggle_knob", knob, w.handle, w.handle_name);
    break;
  }
  case HasWidgetParts::Kind::RadioMark: {
    const RectangleType ring{owner.x + 6.f,
                             owner.y + (owner.height - w.ring_size) * 0.5f,
                             w.ring_size, w.ring_size};
    add("radio_ring", ring, w.track, w.track_name);
    const auto scaled = [](RectangleType r, float s) {
      return RectangleType{r.x + r.width * (1.f - s) * .5f,
                           r.y + r.height * (1.f - s) * .5f, r.width * s,
                           r.height * s};
    };
    if (w.animated_marks || w.selected)
      add("radio_dot",
          scaled({ring.x + (ring.width - w.dot_size) * .5f,
                  ring.y + (ring.height - w.dot_size) * .5f, w.dot_size,
                  w.dot_size},
                 std::max(0.f, w.dot_scale)),
          w.fill, w.fill_name);
    if (w.show_dash && (w.animated_marks || !w.selected)) {
      const float dash_w = ring.width * 0.4f;
      add("radio_dash",
          scaled({ring.x + (ring.width - dash_w) * .5f,
                  ring.y + (ring.height - 2.f) * .5f, dash_w, 2.f},
                 std::clamp(w.dash_scale, 0.f, 1.f)),
          w.dash, w.dash_name);
    }
    break;
  }
  }
  return out;
}

// The same geometry from the entity's laid-out rect, for a test or a debug
// overlay that isn't inside a render pass.
inline WidgetParts widget_parts(const Entity &entity) {
  if (!entity.has<UIComponent>())
    return {};
  const UIComponent &cmp = entity.get<UIComponent>();
  float screen_width = 1280.f, screen_height = 720.f;
  if (const auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>()) {
    screen_width = static_cast<float>(res->current_resolution.width);
    screen_height = static_cast<float>(res->current_resolution.height);
  }
  return widget_parts_for(entity, cmp.rect(), screen_width, screen_height,
                          cmp.resolved_scaling_mode,
                          imm::ThemeDefaults::get().theme.ui_scale);
}
// Nullopt when the widget doesn't have that part this frame -- a full
// progress bar has no fill, the way it had no fill entity.
inline std::optional<RectangleType>
widget_part_rect(const Entity &entity, std::string_view name) {
  const WidgetParts parts = widget_parts(entity);
  const WidgetPart *part = parts.find(name);
  return part ? std::optional<RectangleType>(part->rect) : std::nullopt;
}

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

// One place builds what on_draw sees, so the immediate and batched
// renderers cannot hand a painter different units for the same box.
static inline RenderPrimitive::DrawContext
draw_context(RectangleType rect, const UIComponent &cmp, float ui_scale,
             float screen_width, float screen_height) {
  return {rect,
          cmp.resolved_scaling_mode == ScalingMode::Adaptive ? ui_scale
                                                              : 1.f,
          design_scale(cmp.resolved_scaling_mode, ui_scale, screen_width,
                       screen_height),
          active_transform()};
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

// The space an entity draws in, resolved once for both renderers.
//
// Without a matrix this is what it always was: the rect with own and
// ancestor scale, translation and scroll folded in, plus one rotation
// about one pivot. With one, the rect stays the layout rect and the
// matrix carries everything, which is the only way the glyphs, border
// thickness, shadow offsets and custom draws inside the box can follow
// the box -- they're all computed from the rect, in its units.
struct DrawSpace {
  RectangleType rect{};
  float rotation = 0.f;
  Vector2Type center{0.f, 0.f};
  std::optional<Transform2D> matrix;
  std::vector<ClipMask> clips;
};

static inline DrawSpace
draw_space(const Entity &entity, RectangleType layout_rect,
           std::optional<RectangleType> snapped = std::nullopt) {
  if (const auto matrix = resolve_matrix_transform(entity))
    return {layout_rect, 0.f, rect_center_of(layout_rect), matrix,
            clip_masks(entity)};
  RectangleType r = snapped.value_or(layout_rect);
  if (entity.has<HasUIModifiers>())
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  const WorldTransform world = resolve_world_transform(entity, r);
  return {world.rect, world.rotation, world.rot_center, std::nullopt, {}};
}

// Perspective and clip masks run through the library's shader on raylib,
// because rlgl's CPU matrix drops w. A caller's shader can't also be
// bound, so it loses, and saying so once beats a widget that quietly
// stopped shimmering when someone flipped it.
static inline bool transform_takes_shader(const Entity &entity) {
  if (!clip_masks_supported())
    return false;
  const auto matrix = resolve_matrix_transform(entity);
  const bool takes =
      matrix && (!matrix->is_affine() || !clip_masks(entity).empty());
  if (takes && entity.has<HasShader>() && entity.get<HasShader>().shader)
    warn_once(1, "ui: a perspective or clip inset replaced this widget's "
                 "own shader; the two can't be bound at once");
  return takes;
}

// Runs `fn` under whatever the space needs. The matrix and the rotation
// never both apply: a matrix already holds the rotation.
template <typename Fn>
static inline void with_draw_space(const DrawSpace &space, Fn &&fn) {
  if (space.matrix) {
    push_transform(*space.matrix, space.clips);
    fn();
    pop_transform();
    return;
  }
  push_rotation(space.center.x, space.center.y, space.rotation);
  fn();
  pop_rotation();
}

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

// A widget's corners, resolved once for both renderers. `shape` is set only
// when the widget named radii or a curve; everything else keeps the fraction
// and the backend calls it always took.
struct CornerState {
  std::bitset<4> corners;
  float roundness = 0.5f;
  int segments = 8;
  std::optional<CornerShape> shape;
};
static inline CornerState corner_state(const Entity &entity,
                                       RectangleType rect) {
  CornerState out;
  if (!entity.has<HasRoundedCorners>())
    return out;
  const auto &corners = entity.get<HasRoundedCorners>();
  out.corners = corners.get();
  out.roundness = resolve_roundness(corners.radius_px, corners.roundness, rect);
  out.segments = corners.segments;
  out.shape = resolve_corner_shape(corners, rect);
  return out;
}
static inline std::optional<CornerShape>
shape_offset(const std::optional<CornerShape> &shape, float d) {
  if (!shape)
    return std::nullopt;
  return CornerShape{shape->radii.offset(d), shape->curve};
}

// A card that clips its children must not clip away its own shadow, which is
// the split the focus ring already makes. Ancestor and scroll clips still
// apply to the shadow, because a shadow outside a viewport is outside it.
struct ClipPlan {
  std::optional<RectangleType> ancestor;
  std::optional<RectangleType> full;
  bool differs() const {
    if (!full.has_value())
      return false;
    if (!ancestor.has_value())
      return true;
    return ancestor->x != full->x || ancestor->y != full->y ||
           ancestor->width != full->width || ancestor->height != full->height;
  }
};
static inline ClipPlan clip_plan(const Entity &entity) {
  ClipPlan plan;
  const auto [has_ancestor, ancestor] =
      compute_intersected_clip_rect(entity, /*include_self=*/false);
  const auto [has_full, full] = compute_intersected_clip_rect(entity);
  if (has_ancestor)
    plan.ancestor = ancestor;
  if (has_full)
    plan.full = full;
  return plan;
}

// Where a widget can paint, decorations included, for the off-screen cull: a
// card just outside a viewport still has a shadow inside it.
static inline RectangleType decoration_rect(const Entity &entity,
                                            RectangleType rect) {
  float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
  if (entity.has<HasShadow>()) {
    const Shadow &shadow = entity.get<HasShadow>().shadow;
    const float reach = shadow.style == ShadowStyle::Gaussian
                            ? 3.f * shadow.sigma() + std::max(0.f, shadow.spread_px())
                        : shadow.style == ShadowStyle::Soft
                            ? std::max(0.f, shadow.layered_spread) * .5f
                            : 0.f;
    left = std::max(left, reach - shadow.offset_x);
    right = std::max(right, reach + shadow.offset_x);
    top = std::max(top, reach - shadow.offset_y);
    bottom = std::max(bottom, reach + shadow.offset_y);
  }
  if (entity.has<HasGlow>()) {
    const float radius = std::max(0.f, entity.get<HasGlow>().glow.radius);
    left = std::max(left, radius);
    right = std::max(right, radius);
    top = std::max(top, radius);
    bottom = std::max(bottom, radius);
  }
  return {rect.x - left, rect.y - top, rect.width + left + right,
          rect.height + top + bottom};
}

struct PreparedGaussian {
  shadow_raster::Raster raster;
  RectangleType dest;
  Color color;
};
// The corner radius is resolved from the widget's own rect, once. Passing a
// fraction to a grown rectangle is why the layered shadow's corners drift.
static inline std::optional<PreparedGaussian>
prepare_gaussian_shadow(const Shadow &shadow, RectangleType draw_rect,
                        std::bitset<4> corners, float roundness,
                        float effective_opacity,
                        std::optional<CornerShape> shaped = std::nullopt,
                    const std::optional<Transform2D> &matrix = std::nullopt,
                    std::span<const ClipMask> masks = {}) {
  Color color = shadow.color;
  if (effective_opacity < 1.0f)
    color.a = static_cast<unsigned char>(color.a * effective_opacity);
  if (color.a == 0)
    return std::nullopt;
  const auto raster = shadow_raster::raster_for(shadow_raster::MaskSpec{
      draw_rect.width, draw_rect.height,
      std::clamp(roundness, 0.f, 1.f) *
          std::min(draw_rect.width, draw_rect.height) * .5f,
      static_cast<unsigned>(corners.to_ulong()), shadow.sigma(),
      shadow.spread_px(), 0.f, shaped});
  if (!raster)
    return std::nullopt;
  RectangleType dest = raster->relative_dest;
  dest.x += draw_rect.x + shadow.offset_x;
  dest.y += draw_rect.y + shadow.offset_y;
  return PreparedGaussian{*raster, dest, color};
}

// Dotted and mixed-side borders use the per-side renderer below.
static inline std::optional<std::pair<BorderEdge, BorderSide>> border_stroke(
    const Border &border, float roundness, std::bitset<4> corners,
    bool shaped = false) {
  if (border.is_uniform() && border.top.style == BorderStyle::Solid)
    return std::pair{BorderEdge::All, border.top};
  // A widget with explicit radii usually has a zero fraction, and its lone
  // solid edge is still a rounded one.
  if ((!shaped && roundness <= 0.f) || corners.none()) return {};
  std::optional<std::pair<BorderEdge, BorderSide>> edge;
  const std::array sides{border.top, border.right, border.bottom, border.left};
  for (size_t i = 0; i < sides.size(); ++i) {
    if (!sides[i].has_border()) continue;
    if (edge || sides[i].style != BorderStyle::Solid) return {};
    edge.emplace(static_cast<BorderEdge>(i), sides[i]);
  }
  return edge;
}

// The rect the background fill paints, and only that: the widget rect
// shrunk by the inset each side asked for. Both renderers call this once
// and paint hover, flat and gradient fills into what it returns, so there
// is no second spelling for one of them to keep the old symmetric answer.
// Border, shadow, glow and content keep the widget rect on purpose --
// the point of an inset chip is that everything else stays put.
//
// A side resolves the way the border next to it does, with two additions
// a border never needed: percent() is a share of the box being inset,
// and an unset side is zero rather than a warning. Text, children and
// expand name nothing a fill can measure, so they are ignored out loud
// once instead of quietly reading as their raw value.
static inline RectangleType fill_rect_for(const Entity &entity,
                                          const UIComponent &cmp,
                                          const RectangleType &draw_rect,
                                          float screen_width,
                                          float screen_height, float ui_scale) {
  if (!entity.has<HasColor>())
    return draw_rect;
  const auto &inset = entity.get<HasColor>().bg_inset;
  if (!inset.has_value())
    return draw_rect;
  const auto side = [&](const Size &size, float box, float screen) {
    switch (size.dim) {
    case Dim::None:
      return 0.f;
    case Dim::Percent:
      return size.value * box;
    case Dim::Pixels:
    case Dim::ScreenPercent:
      return resolve_to_pixels(size, screen, cmp.resolved_scaling_mode,
                               ui_scale, screen_height);
    case Dim::Text:
    case Dim::Children:
    case Dim::Expand:
      warn_once(static_cast<int>(size.dim),
                "a background inset cannot be Text, Children or Expand "
                "-- those name nothing a fill can measure, so the side is "
                "zero. Use pixels(), percent() of the widget, or "
                "screen_pct().");
      return 0.f;
    }
    return 0.f;
  };
  const float left = side(inset->left, draw_rect.width, screen_width);
  const float right = side(inset->right, draw_rect.width, screen_width);
  const float top = side(inset->top, draw_rect.height, screen_height);
  const float bottom = side(inset->bottom, draw_rect.height, screen_height);
  // Past the box on an axis the fill is empty there. It does not invert,
  // and it is not dragged back inside either: the leading inset is where
  // the caller put it, exactly as the symmetric spelling behaved.
  return {draw_rect.x + left, draw_rect.y + top,
          std::max(0.f, draw_rect.width - left - right),
          std::max(0.f, draw_rect.height - top - bottom)};
}

// Roundness for one rect of a widget. The box and its inset fill ask
// separately: a pixel radius converted against the box and then drawn on
// a shorter chip is not that radius any more, which is half of what
// hanabi measured on its selected row.
static inline float roundness_for(const Entity &entity, RectangleType rect) {
  return entity.has<HasRoundedCorners>()
             ? resolve_roundness(entity.get<HasRoundedCorners>().radius_px,
                                 entity.get<HasRoundedCorners>().roundness,
                                 rect)
             : 0.5f;
}

// Paint HasWidgetParts through whatever the caller draws with. RenderImm
// draws, RenderBatched enqueues; the boxes, the borders and the order are
// decided once, here.
//
// Parts go after the owner's border and before its label. That order is
// what the children had: a slider knob painted over its track's border,
// and a progress label over its fill.
template <typename InputAction, typename EmitBox, typename EmitStroke,
          typename EmitRect>
static inline void
for_each_widget_part(const UIContext<InputAction> &context,
                     const Entity &entity, RectangleType owner,
                     float effective_opacity, EmitBox &&emit_box,
                     EmitStroke &&emit_stroke, EmitRect &&emit_rect) {
  if (!entity.has<HasWidgetParts>() || !entity.has<UIComponent>())
    return;
  const UIComponent &cmp = entity.get<UIComponent>();
  for (WidgetPart part : widget_parts_for(
           entity, owner, context.screen_width, context.screen_height,
           cmp.resolved_scaling_mode, context.theme.ui_scale)) {
    // Each child entity had its own origin snapped on the way to the
    // renderer, so a knob at 283.7 painted at 284. Snapping only the owner
    // would move every fractional part by up to a pixel.
    part.rect = snap_origin(part.rect, cmp.resolved_scaling_mode,
                            context.theme.ui_scale);
    // No rounded corners reads the way a missing HasRoundedCorners did.
    const bool rounded = part.style.corners.any();
    const float roundness =
        rounded ? resolve_roundness(part.style.radius_px,
                                    part.style.roundness, part.rect)
                : 0.5f;
    const int segments = rounded ? part.style.segments : 8;
    std::optional<CornerShape> shape;
    if (rounded) {
      HasRoundedCorners corners;
      corners.rounded_corners = part.style.corners;
      corners.roundness = part.style.roundness;
      corners.radius_px = part.style.radius_px;
      corners.corner_radii = part.style.corner_radii;
      corners.corner_curve = part.style.corner_curve;
      shape = resolve_corner_shape(corners, part.rect);
    }
    Color color = part.style.color;
    const float part_opacity = effective_opacity * part.style.opacity;
    if (part_opacity < 1.0f)
      color = colors::opacity_pct(color, part_opacity);
    if (color.a > 0)
      emit_box(part.rect, color, roundness, segments, part.style.corners, shape);

    if (!part.style.border)
      continue;
    Border border = *part.style.border;
    for (auto *side :
         {&border.top, &border.right, &border.bottom, &border.left})
      side->thickness = pixels(resolve_to_pixels(
          side->thickness, context.screen_height, cmp.resolved_scaling_mode,
          context.theme.ui_scale));
    if (!border.has_border())
      continue;
    if (auto stroke = border_stroke(border, roundness, part.style.corners, shape.has_value())) {
      const auto &[edge, side] = *stroke;
      emit_stroke(part.rect, roundness, segments, part.style.corners,
                  side.thickness.value,
                  colors::opacity_pct(side.color, part_opacity), edge,
                  shape);
      continue;
    }
    const auto draw_side = [&](const BorderSide &side, float x, float y,
                               float w, float h) {
      if (!side.has_border())
        return;
      Color c = colors::opacity_pct(side.color, part_opacity);
      if (side.style != BorderStyle::Dotted) {
        emit_rect(RectangleType{x, y, w, h}, c);
        return;
      }
      const float dash = std::max(1.0f, side.thickness.value * 2.0f);
      const bool horizontal = w >= h;
      const float len = horizontal ? w : h;
      for (float pos = 0.f; pos < len; pos += dash * 2.0f) {
        const float seg = std::min(dash, len - pos);
        emit_rect(horizontal ? RectangleType{x + pos, y, seg, h}
                             : RectangleType{x, y + pos, w, seg},
                  c);
      }
    };
    const float x = part.rect.x, y = part.rect.y;
    const float w = part.rect.width, h = part.rect.height;
    const float tt = border.top.thickness.value;
    const float bt = border.bottom.thickness.value;
    const float lt = border.left.thickness.value;
    const float rt = border.right.thickness.value;
    draw_side(border.top, x, y, w, tt);
    draw_side(border.bottom, x, y + h - bt, w, bt);
    draw_side(border.left, x, y + tt, lt, h - tt - bt);
    draw_side(border.right, x + w - rt, y + tt, rt, h - tt - bt);
  }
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
// Pressed is active AND hot, so sliding off a held button clears the paint
// on the same terms the click would not fire. Only a named pressed colour
// counts: there is no derived default to repaint existing apps with.
template <typename InputAction>
static inline std::optional<Color>
pressed_background_for(const UIContext<InputAction> &context,
                       const Entity &entity) {
  if (!context.is_active(entity.id) || !context.is_hot(entity.id) ||
      !entity.has<HasColor>() ||
      !entity.get<HasColor>().pressed_color.has_value())
    return {};
  return entity.get<HasColor>().pressed_bg();
}

// The flat fill, resolved once for both renderers. Pressed beats hover, and
// it paints in either highlight mode: FollowsMostRecentInput makes the ring
// the only hover highlight, but a press is an action, not a highlight.
template <typename InputAction>
static inline Color background_for(const UIContext<InputAction> &context,
                                   const Entity &entity) {
  if (const auto pressed = pressed_background_for(context, entity))
    return *pressed;
  Color col = entity.get<HasColor>().color();
  if (context.theme.highlight_mode == HighlightMode::Split &&
      context.is_hot(entity.id) &&
      !entity.get<HasColor>().skip_hover_override)
    col = entity.get<HasColor>().hover_bg();
  return col;
}

template <typename InputAction>
static inline std::optional<GradientFill>
gradient_fill_for(const UIContext<InputAction> &context, const Entity &entity,
                  float effective_opacity) {
  if (!entity.has<HasGradient>())
    return {};
  GradientFill fill = entity.get<HasGradient>();
  const bool skip_hover = entity.has<HasColor>() &&
                          entity.get<HasColor>().skip_hover_override;
  if (const auto pressed = pressed_background_for(context, entity)) {
    fill.from = fill.to = *pressed;
    fill.inner_stops.clear();
  } else if (context.theme.highlight_mode == HighlightMode::Split &&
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

// The glass a widget declared, in the shape its fill will be drawn in.
// Legacy rotation and custom shaders draw sharp. A matrix chain is
// different: the shape carries it, samples its screen bounds, and
// composites the mapped fan.
static inline std::optional<RoundedClipShape>
backdrop_blur_shape(const Entity &entity, RectangleType fill,
                    std::bitset<4> corners, float roundness, int segments,
                    float rotation,
                    std::optional<CornerShape> shaped = std::nullopt,
                    const std::optional<Transform2D> &matrix = std::nullopt,
                    std::span<const ClipMask> masks = {}) {
  if (!entity.has<HasBackdropBlur>() ||
      entity.get<HasBackdropBlur>().material.radius <= 0.f)
    return std::nullopt;
  // A shader is fine now: shader mode is a stack, so the blur program
  // hands the widget's program back for its fill. Plain rotation still
  // isn't, because the backdrop sample has no matrix to map through.
  if (rotation != 0.f) {
    warn_once(static_cast<int>(entity.id),
              "backdrop blur on a rotated widget draws sharp");
    return std::nullopt;
  }
  if (!(fill.width > 0.f) || !(fill.height > 0.f))
    return std::nullopt;
  RoundedClipShape shape{
      fill,
      corners.any() ? rounded_rect::radius_for_roundness(fill, roundness)
                    : 0.f,
      corners, std::max(8, segments), shaped,
      matrix.value_or(Transform2D{})};
  shape.mask_count = static_cast<int>(std::min<size_t>(masks.size(), 4));
  std::copy_n(masks.begin(), shape.mask_count, shape.masks.begin());
  return shape;
}

// Every visible path on a widget, flattened into the widget's place on
// screen. One resolver for both renderers, like for_each_line: the immediate
// one draws under its rotation, the batched one rotates the points it is
// handed, and neither decides opacity or the alpha gate on its own.
template <typename Fn>
void for_each_path(const Entity &entity, const RectangleType &draw_rect,
                   float effective_opacity, Fn &&fn) {
  if (!entity.has<HasPath>())
    return;
  for (const PathPaint &paint : entity.get<HasPath>().paths) {
    Color color = paint.color;
    if (effective_opacity < 1.0f)
      color = colors::opacity_pct(color, effective_opacity);
    if (color.a == 0 || (!paint.filled && !(paint.width > 0.f)))
      continue;
    FlatPath flat = flatten_path(paint.path, paint.tolerance);
    for (FlatSubpath &sub : flat.subpaths)
      for (Vector2Type &point : sub.points) {
        point.x += draw_rect.x;
        point.y += draw_rect.y;
      }
    if (!flat.empty())
      fn(std::move(flat), paint, color);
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
  const auto &preview = overlay.get<HasDragPreview>();
  // A settling drop hides the landed item, so put its own opacity back for
  // the effective walk rather than painting an invisible preview.
  if (preview.source_opacity >= 0.f)
    source.asE().addComponentIfMissing<HasOpacity>().value = preview.source_opacity;
  const float opacity = compute_effective_opacity(source.asE());
  source.asE().addComponentIfMissing<HasOpacity>().value = opacity;
  const bool had_mods = source.asE().has<HasUIModifiers>();
  const float original_scale = had_mods ? source.asE().get<HasUIModifiers>().scale : 1.f;
  const float original_rotation = had_mods ? source.asE().get<HasUIModifiers>().rotation : 0.f;
  const auto original_layout =
      had_mods ? source.asE().get<HasUIModifiers>().layout_transform
               : std::nullopt;
  if (preview.scale != 1.f || preview.rotation != 0.f) {
    auto &mods = source.asE().addComponentIfMissing<HasUIModifiers>();
    mods.scale *= preview.scale;
    mods.rotation += preview.rotation;
  }
  // Detaching the subtree escapes its clips, which is the point, but it
  // shouldn't lose the size or lean its ancestors and world camera gave
  // it. Carry that transform as the root's layout transform, rebased so
  // the source origin lands on the overlay. Clip masks deliberately
  // don't travel: a preview isn't inside its old container any more.
  {
    Transform2D left = ancestor_matrix_transform(source.asE());
    const WorldPlacement source_place = world_placement(source.asE());
    if (source_place.in_world())
      left = source_place.anchor.camera.transform() * left;
    const WorldPlacement overlay_place = world_placement(overlay);
    if (overlay_place.in_world())
      if (const auto inv = overlay_place.anchor.camera.transform().inverse())
        left = *inv * left;
    const Vector2Type origin = left.map({from.x, from.y});
    const Transform2D carried =
        Transform2D::translation(to.x - origin.x, to.y - origin.y) * left *
        original_layout.value_or(Transform2D{}) *
        Transform2D::translation(-offset.x, -offset.y);
    if (!carried.is_identity() || original_layout)
      source.asE().addComponentIfMissing<HasUIModifiers>().layout_transform =
          carried;
  }
  const bool added_shadow = preview.shadow && !source.asE().has<HasShadow>();
  if (added_shadow) source.asE().addComponent<HasShadow>(Shadow::soft());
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
  if (added_shadow) source.asE().removeComponent<HasShadow>();
  if (had_mods) {
    source.asE().get<HasUIModifiers>().scale = original_scale;
    source.asE().get<HasUIModifiers>().rotation = original_rotation;
    source.asE().get<HasUIModifiers>().layout_transform = original_layout;
  }
  else source.asE().removeComponentIfExists<HasUIModifiers>();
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

// What clips one entity, in both spellings: the shapes when a turned
// container asked for its real rectangle, and the axis-aligned rect that
// remains the answer everywhere else.
struct EntityClip {
  ClipChain chain; // ancestors, as shapes
  ClipPlan plan;   // ancestors vs ancestors+self, as rectangles
  bool has = false;
  RectangleType fallback{};
  [[nodiscard]] bool rotated() const {
    return chain.exact() && rotated_clip_supported();
  }
};
static inline EntityClip entity_clip(const Entity &entity,
                                     bool include_self = true) {
  EntityClip clip;
  // Ancestors only in the chain: a container's own paint, shadow and
  // glow included, stays outside its clip the way a CSS overflow
  // layer's does. The plan keeps the rectangle split the shadow needs
  // when no turned shape is involved.
  clip.chain = clip_chain(entity, false);
  if (!clip_masks_supported())
    if (const auto matrix = resolve_matrix_transform(entity))
      for (const ClipMask &mask : clip_masks(entity)) {
        // Sokol has no mask shader, but it has the same detour. A hard
        // inset is exact there; only the feather is lost, and a skewed
        // ancestor no longer makes the inset disappear beside it.
        RotatedClipShape shape{mask.rect, 0.f, 0.f, 8, {}};
        shape.transform = *matrix;
        shape.exact = true;
        clip.chain.shapes.push_back(shape);
      }
  clip.plan = clip_plan(entity);
  if (!include_self) {
    clip.plan.full = clip.plan.ancestor;
  } else if (entity.has<HasShader>() && entity.has<UIComponent>() &&
             entity.get<HasShader>().effect &&
             entity.get<HasShader>().effect->clip) {
    // The element shader's mask joins this clip rather than opening a
    // second one. It constrains the ancestor plan too, because shadow,
    // glow and on_draw outside the bounds are exactly what bounds()
    // was asked to stop; a matrix chain carries the layout rectangle
    // as an exact shape when a scissor can't say it.
    const DrawSpace space = draw_space(entity, entity.get<UIComponent>().rect());
    const RectangleType mask =
        entity.get<HasShader>().effect->clip->resolve(space.rect);
    RotatedClipShape shape{mask, 0.f, 0.f, 8, {}};
    if (space.matrix) {
      shape.transform = *space.matrix;
      shape.exact = !space.matrix->is_axis_aligned();
    }
    clip.chain.shapes.push_back(shape);
    const RectangleType box = shape.bounds();
    const auto constrain = [&](std::optional<RectangleType> &rect) {
      rect = rect ? intersect_rects(*rect, box) : box;
    };
    constrain(clip.plan.ancestor);
    constrain(clip.plan.full);
  }
  clip.has = clip.plan.full.has_value();
  clip.fallback = clip.plan.full.value_or(RectangleType{});
  if (clip.chain.exact() && !rotated_clip_supported()) {
    graphics::require_readable_frame();
    warn_once(0, "with_rotated_clip needs a frame the backend can resume; "
                 "this frame keeps its rectangle, and the frame is "
                 "readable from the next one where that exists");
  }
  return clip;
}

// Consecutive content under the same chain shares one offscreen pass. The
// session is closed before anything that paints outside that run, which is
// what keeps the composite in the run's own place in paint order.
struct ClipSession {
  ::afterhours::detail::RotatedClipDetour detour;
  ClipChain chain;
  bool open = false;
  void close() {
    if (open)
      detour.end();
    open = false;
  }
  bool enter(const ClipChain &wanted) {
    if (open && chain == wanted)
      return true;
    close();
    if (!detour.begin(wanted.shapes))
      return false;
    chain = wanted;
    open = true;
    return true;
  }
  ~ClipSession() { close(); }
};

template <typename Fn>
static inline void with_entity_clip(const EntityClip &clip, Fn &&fn) {
  if (clip.rotated() && with_rotated_clip(clip.chain.shapes, fn))
    return;
  if (clip.has)
    begin_scissor_mode(static_cast<int>(clip.fallback.x),
                       static_cast<int>(clip.fallback.y),
                       static_cast<int>(clip.fallback.width),
                       static_cast<int>(clip.fallback.height));
  fn();
  if (clip.has)
    end_scissor_mode();
}
// `ancestors_first` is the entity render itself: shadow and glow paint
// under the ancestor clip, and render_me/collect_me raises the full
// rectangle afterwards. Focus and over-paints take the full clip at once.
static inline void collect_clip_start(RenderCommandBuffer &buffer,
                                      const EntityClip &clip, int layer,
                                      EntityID id,
                                      bool ancestors_first = false) {
  if (clip.rotated())
    buffer.add_rotated_clip_start(clip.chain.shapes, clip.fallback, layer, id);
  else if (const auto rect =
               ancestors_first ? clip.plan.ancestor : clip.plan.full)
    buffer.add_scissor_start(static_cast<int>(rect->x),
                             static_cast<int>(rect->y),
                             static_cast<int>(rect->width),
                             static_cast<int>(rect->height), layer, id);
}
static inline void collect_clip_end(RenderCommandBuffer &buffer,
                                    const EntityClip &clip, int layer,
                                    EntityID id) {
  if (clip.rotated())
    buffer.add_rotated_clip_end(layer, id);
  else if (clip.has)
    buffer.add_scissor_end(layer, id);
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
  std::optional<CornerShape> shape;
  // FocusRingStyle, already transitioned. All zero on an unstyled ring,
  // which is why the renderers can gate each extra draw on it.
  float halo_spread = 0.f;
  Color halo_color{};
  RectangleType lift_rect{};
  float lift_roundness = 0.f;
  std::optional<CornerShape> lift_shape;
  float brightness = 0.f;
  float transition_progress = 1.f;
  float hover_progress = 0.f;
  // Set when the widget's chain carries a matrix. `rect` is then in
  // layout space and this is what takes it to screen, so a caller drawing
  // its own ring pushes the transform rather than guessing a screen rect
  // for a panel that isn't axis-aligned any more.
  std::optional<Transform2D> transform;
  std::vector<ClipMask> clips;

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
  [[nodiscard]] std::optional<CornerShape> shape_at(float t) const {
    return shape_offset(shape, t);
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

  // Component field, then theme field, then off.
  const FocusRingStyle own = cmp.focus_ring_style.value_or(FocusRingStyle{});
  const FocusRingStyle &themed = context.theme.focus_ring_style;
  const auto pick = [](const auto &a, const auto &b) {
    return a.has_value() ? a : b;
  };
  const float duration =
      pick(own.transition_seconds, themed.transition_seconds).value_or(0.f);

  auto &transition = context.focus_ring_transition;
  if (transition.entity != entity.id)
    transition = FocusRingTransition{entity.id, 0.f, 0.f, -1};
  const float hover_target = context.mouse_in_subtree(entity.id) ? 1.f : 0.f;
  if (transition.last_frame != context.frame_index) {
    transition.last_frame = context.frame_index;
    if (duration <= 0.f || motion::is_instant()) {
      transition.appearance = 1.f;
      transition.hover = hover_target;
    } else {
      const float step = std::max(0.f, context.dt) / duration;
      transition.appearance = std::min(1.f, transition.appearance + step);
      transition.hover = hover_target > transition.hover
                             ? std::min(hover_target, transition.hover + step)
                             : std::max(hover_target, transition.hover - step);
    }
  }
  ring.transition_progress = transition.appearance;
  ring.hover_progress = transition.hover;

  const float base_offset =
      cmp.focus_ring_offset.value_or(context.theme.focus_ring_offset);
  const std::optional<float> hover_offset =
      pick(own.hover_offset, themed.hover_offset);
  const float ring_offset =
      hover_offset.has_value()
          ? base_offset + (*hover_offset - base_offset) * transition.hover
          : base_offset;
  ring.halo_spread = std::max(
      0.f, pick(own.halo_spread, themed.halo_spread).value_or(0.f));
  ring.brightness = std::clamp(
      pick(own.brightness, themed.brightness).value_or(0.f), 0.f, 1.f);
  ring.transform = detail::resolve_matrix_transform(entity);
  if (ring.transform)
    ring.clips = detail::clip_masks(entity);
  if (ring.transform) {
    ring.rect = cmp.focus_rect(ring_offset);
    ring.lift_rect = cmp.rect();
  } else {
    ring.rect = detail::snap_origin(cmp.focus_rect(ring_offset),
                                     cmp.resolved_scaling_mode,
                                     context.theme.ui_scale);
    if (entity.has<HasUIModifiers>())
      ring.rect = entity.get<HasUIModifiers>().apply_modifier(ring.rect);
    ring.rect = detail::apply_ancestor_transform(entity, ring.rect);
    ring.lift_rect = detail::snap_origin(cmp.rect(), cmp.resolved_scaling_mode,
                                         context.theme.ui_scale);
    if (entity.has<HasUIModifiers>())
      ring.lift_rect =
          entity.get<HasUIModifiers>().apply_modifier(ring.lift_rect);
    ring.lift_rect = detail::apply_ancestor_transform(entity, ring.lift_rect);
  }
  // A ring in transit is somewhere between two widgets, in screen space.
  // The bridge only leaves this here while its spring is running, so a
  // settled ring takes exactly the path it always did, clipping, rotation
  // and matrix included; a travelling one belongs to neither widget's
  // transform, so it doesn't carry one.
  if (entity.has<HasTravelingFocusRing>()) {
    const RectangleType travelling = entity.get<HasTravelingFocusRing>().rect;
    if (travelling.width > 0.f && travelling.height > 0.f) {
      ring.rect = travelling;
      ring.lift_rect = travelling;
      ring.transform.reset();
      ring.clips.clear();
    }
  }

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
    const float scale = ring.transform || !entity.has<HasUIModifiers>() ? 1.f : entity.get<HasUIModifiers>().scale;
    const float shorter = std::min(ring.rect.width, ring.rect.height);
    ring.roundness = shorter > 0.f ? std::clamp(2.f * std::max(0.f, radius - inset) * scale / shorter, 0.f, 1.f) : 0.f;
    if (const auto shape = resolve_corner_shape(corners, rect)) {
      ring.shape = CornerShape{shape->radii.offset(-inset).scaled(scale),
                               shape->curve};
      ring.lift_shape = CornerShape{shape->radii.scaled(scale), shape->curve};
    }
    const float lift_shorter =
        std::min(ring.lift_rect.width, ring.lift_rect.height);
    ring.lift_roundness =
        lift_shorter > 0.f
            ? std::clamp(2.f * radius * scale / lift_shorter, 0.f, 1.f)
            : 0.f;
  }
  ring.segments =
      custom ? entity.get<HasRoundedCorners>().segments : context.theme.segments;

  ring.contrast_edges = context.theme.focus_ring_contrast;
  ring.color = context.theme.from_usage(Theme::Usage::Focus);
  const float lum = colors::luminance(ring.color);
  ring.contrast = lum > 0.5f ? Color{0, 0, 0, 180} : Color{255, 255, 255, 180};
  ring.halo_color = pick(own.halo_color, themed.halo_color)
                        .value_or(colors::opacity_pct(ring.color, 0.35f));
  // Appearance and widget opacity are the same multiplication, so an
  // unstyled ring (progress 1, opacity 1) keeps its exact colours.
  const float opacity =
      compute_effective_opacity(entity) * transition.appearance;
  if (opacity < 1.0f) {
    ring.color = colors::opacity_pct(ring.color, opacity);
    ring.contrast = colors::opacity_pct(ring.contrast, opacity);
    ring.halo_color = colors::opacity_pct(ring.halo_color, opacity);
  }
  ring.brightness *= opacity;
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
  bool travelling = false;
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
    if (entity.has<HasTravelingFocusRing>())
      // Between widgets it belongs to neither one's clip or rotation.
      return FocusPaint{*ring, entity.id, i - 1, cmd.layer, 0.f,
                        {ring->rect.x + ring->rect.width * .5f,
                         ring->rect.y + ring->rect.height * .5f},
                        {}, true};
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
    if (ring->transform)
      return FocusPaint{*ring, entity.id, i - 1, cmd.layer, 0.f,
                        {ring->rect.x, ring->rect.y},
                        has_clip ? clip : std::optional<RectangleType>{}};
    RectangleType base = cmp.rect();
    if (entity.has<HasUIModifiers>())
      base = entity.get<HasUIModifiers>().apply_modifier(base);
    const auto world = detail::resolve_world_transform(entity, base);
    if (world.ancestor_rotated) {
      FocusRing adjusted = *ring;
      adjusted.rect.x += world.rot_center.x - (widget.x + widget.width * .5f);
      adjusted.rect.y += world.rot_center.y - (widget.y + widget.height * .5f);
      adjusted.lift_rect.x +=
          world.rot_center.x - (widget.x + widget.width * .5f);
      adjusted.lift_rect.y +=
          world.rot_center.y - (widget.y + widget.height * .5f);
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
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  const EntityClip clip = opt.valid() && !paint.travelling
                              ? entity_clip(opt.asE(), false)
                              : EntityClip{};
  with_entity_clip(clip, [&] {
  capture::Scope attribute(paint.entity_id, paint.layer);
  if (ring.transform)
    push_transform(*ring.transform, ring.clips);
  else
    push_rotation(paint.rotation_pivot.x, paint.rotation_pivot.y, paint.rotation);
  const auto line = [&](RectangleType r, float t, Color c) {
    if (const auto shape = ring.shape_at(t))
      draw_rectangle_corners_lines(r, *shape, ring.segments, c);
    else
      draw_rectangle_rounded_lines(r, ring.roundness_at(t), ring.segments, c,
                                   ring.corners);
  };
  if (ring.brightness > 0.f) {
    const Color lift = colors::opacity_pct(colors::white(), ring.brightness);
    if (ring.lift_shape)
      draw_rectangle_corners(ring.lift_rect, *ring.lift_shape, ring.segments,
                             lift);
    else
      draw_rectangle_rounded(ring.lift_rect, ring.lift_roundness,
                             ring.segments, lift, ring.corners);
  }
  if (ring.transform && ring.halo_spread > 0.f) {
    const float outer = ring.thickness + ring.halo_spread;
    if (const auto shape = ring.shape_at(outer))
      draw_uniform_border(ring.expanded(outer), *shape, ring.segments,
                          ring.halo_spread, ring.halo_color);
    else
      draw_uniform_border(ring.expanded(outer), ring.roundness_at(outer),
                          ring.segments, ring.corners, ring.halo_spread,
                          ring.halo_color);
  } else {
    for (float t = ring.thickness; t < ring.thickness + ring.halo_spread;
         t += 1.f)
      line(ring.expanded(t), t, ring.halo_color);
  }
  if (ring.contrast_edges)
    line(ring.outer_contrast(), ring.thickness, ring.contrast);
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    line(ring.inner_contrast(), -1.f, ring.contrast);
  if (ring.transform) {
    const auto shape = ring.shape_at(ring.thickness);
    if (shape)
      draw_uniform_border(ring.expanded(ring.thickness), *shape,
                          ring.segments, ring.thickness, ring.color);
    else
      draw_uniform_border(ring.expanded(ring.thickness),
                          ring.roundness_at(ring.thickness), ring.segments,
                          ring.corners, ring.thickness, ring.color);
  } else {
    for (float t = 0; t < ring.thickness; t += 1.f)
      line(ring.expanded(t), t, ring.color);
  }
  if (ring.transform) pop_transform(); else pop_rotation();
  });
}

inline void collect_focus_paint(RenderCommandBuffer &buffer, const FocusPaint &paint) {
  const auto &ring = paint.ring;
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  const EntityClip clip = opt.valid() && !paint.travelling
                              ? entity_clip(opt.asE(), false)
                              : EntityClip{};
  collect_clip_start(buffer, clip, paint.layer, paint.entity_id);
  if (ring.transform)
    buffer.add_transform_start(*ring.transform, paint.layer, paint.entity_id, ring.clips);
  const auto outline = [&](RectangleType r, float t, Color c, float thickness) {
    const std::optional<CornerShape> shape = ring.shape_at(t);
    buffer.add_rounded_rectangle_outline(
        r, c, ring.roundness_at(t), ring.segments, ring.corners, paint.layer,
        paint.entity_id, thickness, paint.rotation, paint.rotation_pivot.x,
        paint.rotation_pivot.y, shape ? &*shape : nullptr);
  };
  if (ring.brightness > 0.f)
    buffer.add_rounded_rectangle(
        ring.lift_rect,
        colors::opacity_pct(colors::white(), ring.brightness),
        ring.lift_roundness, ring.segments, ring.corners, paint.layer,
        paint.entity_id, paint.rotation, paint.rotation_pivot.x,
        paint.rotation_pivot.y,
        ring.lift_shape ? &*ring.lift_shape : nullptr);
  if (ring.transform && ring.halo_spread > 0.f) {
    const float outer = ring.thickness + ring.halo_spread;
    const auto shape = ring.shape_at(outer);
    buffer.add_border(ring.expanded(outer), ring.halo_color,
                      ring.roundness_at(outer), ring.segments, ring.corners,
                      ring.halo_spread, paint.layer, paint.entity_id,
                      BorderEdge::All, 0.f, 0.f, 0.f,
                      shape ? &*shape : nullptr);
  } else if (ring.halo_spread > 0.f) {
    outline(ring.expanded(ring.thickness), ring.thickness, ring.halo_color,
            ring.halo_spread);
  }
  if (ring.contrast_edges)
    outline(ring.outer_contrast(), ring.thickness, ring.contrast, 0.f);
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    outline(ring.inner_contrast(), -1.f, ring.contrast, 0.f);
  if (ring.transform) {
    const auto shape = ring.shape_at(ring.thickness);
    buffer.add_border(ring.expanded(ring.thickness), ring.color,
                      ring.roundness_at(ring.thickness), ring.segments,
                      ring.corners, ring.thickness, paint.layer,
                      paint.entity_id, BorderEdge::All, 0.f, 0.f, 0.f,
                      shape ? &*shape : nullptr);
    buffer.add_transform_end(paint.layer, paint.entity_id);
  } else {
    outline(ring.rect, 0.f, ring.color, ring.thickness);
  }
  collect_clip_end(buffer, clip, paint.layer, paint.entity_id);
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

inline DrawSpace on_draw_space(const Entity &entity) {
  return draw_space(entity, entity.get<UIComponent>().rect());
}

inline void draw_over_paint(const OverPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasOnDraw>() ||
      !opt->template get<HasOnDraw>().over)
    return;
  const Entity &entity = opt.asE();
  EntityClip clip = entity_clip(entity);
  if (entity.has<HasScrollView>())
    clip = EntityClip{};
  with_entity_clip(clip, [&] {
    capture::Scope attribute(paint.entity_id, paint.layer);
    const DrawSpace space = on_draw_space(entity);
    with_draw_space(space, [&] { entity.get<HasOnDraw>().over(space.rect); });
  });
}

inline void collect_over_paint(RenderCommandBuffer &buffer, const OverPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasOnDraw>() ||
      !opt->template get<HasOnDraw>().over)
    return;
  const Entity &entity = opt.asE();
  EntityClip clip = entity_clip(entity);
  if (entity.has<HasScrollView>())
    clip = EntityClip{};
  collect_clip_start(buffer, clip, paint.layer, paint.entity_id);
  const DrawSpace space = on_draw_space(entity);
  if (space.matrix)
    buffer.add_transform_start(*space.matrix, paint.layer, paint.entity_id, space.clips);
  buffer.add_custom(space.rect, &entity.get<HasOnDraw>().over, paint.layer,
                    paint.entity_id, space.rotation, space.center.x,
                    space.center.y);
  if (space.matrix)
    buffer.add_transform_end(paint.layer, paint.entity_id);
  collect_clip_end(buffer, clip, paint.layer, paint.entity_id);
}

// Which commands paint inside which clip. A command belongs to the
// nearest ancestor that is itself painting and either clips its
// children to rounded corners or captures its whole subtree for
// a polygon; a nested card is its outer card's
// content and its own children's container. Commands are already in
// paint order, and each clip keeps that order inside itself, in its
// container's place in the frame rather than at the end of it.
struct RoundedClipTree {
  std::unordered_map<size_t, RoundedClipShape> shapes;
  std::unordered_set<size_t> captures;
  std::unordered_map<size_t, std::vector<size_t>> content;
  std::unordered_set<size_t> claimed;
  [[nodiscard]] bool empty() const {
    return shapes.empty() && captures.empty();
  }
  [[nodiscard]] bool special(size_t index) const {
    return shapes.contains(index) || captures.contains(index);
  }
};

template <typename InputAction>
inline RoundedClipTree prepare_rounded_clips(const UIContext<InputAction> &context,
                                             bool world_pass = false) {
  RoundedClipTree tree;
  for (size_t i = 0; i < context.render_cmds.size(); ++i) {
    auto opt = UICollectionHolder::getEntityForID(context.render_cmds[i].id);
    if (!opt.valid() || is_hidden_for_render(opt.asE()) ||
        in_world_panel(opt.asE()) != world_pass)
      continue;
    // Before the shape, not during the container's own paint: an
    // auto-overflow view only knows it clips once its content is measured.
    update_scroll_view_content_size(opt.asE());
    if (auto shape = rounded_clip_shape(opt.asE()))
      tree.shapes.emplace(i, *shape);
    if (opt.asE().template has<HasClipPath>())
      tree.captures.insert(i);
  }
  if (tree.empty())
    return tree;
  std::unordered_map<EntityID, size_t> index_of;
  for (size_t i = 0; i < context.render_cmds.size(); ++i)
    index_of.emplace(context.render_cmds[i].id, i);
  for (size_t i = 0; i < context.render_cmds.size(); ++i) {
    auto opt = UICollectionHolder::getEntityForID(context.render_cmds[i].id);
    if (!opt.valid() || !opt.asE().template has<UIComponent>())
      continue;
    EntityID pid = opt.asE().template get<UIComponent>().parent;
    for (int guard = 0; pid >= 0 && guard < 64; ++guard) {
      if (const auto found = index_of.find(pid);
          found != index_of.end() && tree.special(found->second)) {
        tree.content[found->second].push_back(i);
        tree.claimed.insert(i);
        break;
      }
      auto parent = UICollectionHolder::getEntityForID(pid);
      if (!parent.valid() || !parent.asE().template has<UIComponent>())
        break;
      pid = parent.asE().template get<UIComponent>().parent;
    }
  }
  // A card with nothing painting inside it needs no target.
  for (auto it = tree.shapes.begin(); it != tree.shapes.end();)
    if (!tree.content.contains(it->first))
      it = tree.shapes.erase(it);
    else
      ++it;
  return tree;
}

// A polygon is the one capture left. Perspective is in the matrix
// chain, so its content paints transformed into this target and the
// mapped polygon composites it.
struct CaptureSpec {
  CapturedSubtree data;
  std::vector<Vector2Type> points;
};
template <typename InputAction>
inline std::vector<CaptureSpec>
captured_specs(const UIContext<InputAction> &context, Entity &entity) {
  std::vector<CaptureSpec> out;
  if (!entity.has<HasClipPath>())
    return out;
  auto &has = entity.get<HasClipPath>();
  if (!has.target)
    has.target = std::make_shared<RenderTarget>();
  (void)context;
  out.push_back({CapturedSubtree{entity.id, has.target.get()},
                 clip_path_screen_points(entity)});
  return out;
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

// Explicit override, else auto-contrast, else theme font; disabled in each.
// Shared by RenderImm and RenderBatched, which had identical copies.
// Disabled text darkens by 0.5 while disabled backgrounds use
// Theme::disabled_variant -- kept as-is, see todo.md D14b.
inline Color resolve_label_color(const HasLabel &hasLabel, const Theme &theme) {
  if (hasLabel.explicit_text_color.has_value()) {
    const Color c = hasLabel.explicit_text_color.value();
    return hasLabel.is_disabled ? colors::darken(c, 0.5f) : c;
  }
  if (hasLabel.background_hint.has_value()) {
    const Color c = colors::auto_text_color(hasLabel.background_hint.value(),
                                            theme.font, theme.darkfont);
    return hasLabel.is_disabled ? colors::darken(c, 0.5f) : c;
  }
  return theme.from_usage(Theme::Usage::Font, hasLabel.is_disabled);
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
                                  float screen_height,
                                  float screen_width = -1.f) {
  if (!label.line_height.has_value())
    return 0.f;
  const auto &theme = imm::ThemeDefaults::get().theme;
  return resolve_font_size(*label.line_height, screen_height,
                           cmp.resolved_scaling_mode, theme.ui_scale,
                           theme.text_scale, screen_height, screen_width);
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
  return effects.transformed_bounds(rect, stroke);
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
                     float screen_height, float screen_width = -1.f) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>())
    return std::nullopt;
  const HasLabel &hasLabel = entity.get<HasLabel>();
  const UIComponent &cmp = entity.get<UIComponent>();
  float explicit_fs = 0.f;
  if (cmp.font_size_explicitly_set) {
    const float uis = imm::ThemeDefaults::get().theme.ui_scale;
    explicit_fs = resolve_to_pixels(cmp.font_size, screen_height,
                                    cmp.resolved_scaling_mode, uis,
                                    screen_height, screen_width);
  }
  const Vector2Type inset = resolve_text_inset(theme, hasLabel.text_inset);
  RectangleType label_rect = detail::apply_text_offset(
      cmp.rect(), hasLabel.alignment, hasLabel.text_x_offset,
      hasLabel.text_y_offset);
  const TextPositionResult pos = position_text_ex(
      fm, hasLabel.label.c_str(), label_rect, hasLabel.alignment, inset,
      explicit_fs, hasLabel.letter_spacing, hasLabel.text_overflow, false,
      detail::resolved_line_height(hasLabel, cmp, screen_height, screen_width),
      hasLabel.effects());
  return ResolvedTextOrigin{
      .origin = Vector2Type{pos.rect.x, pos.rect.y},
      .font_size = pos.rect.height,
      .inset = inset,
      .laid_out_rect = cmp.rect(),
      .text_fits = pos.text_fits,
  };
}

// Draw the first `t` of a polyline, measured along its length rather than
// per segment, so a check mark's long arm takes longer than its short one.
// Both renderers pass their own line sink, exactly as they do for HasLine.
template <typename DrawLine>
void draw_partial(std::span<const Vector2Type> path, float t, float thickness,
                  Color color, DrawLine draw) {
  if (path.size() < 2 || t <= 0.f)
    return;
  float total = 0.f;
  for (size_t i = 1; i < path.size(); ++i)
    total += std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
  float left = total * std::clamp(t, 0.f, 1.f);
  for (size_t i = 1; i < path.size() && left > 0.f; ++i) {
    const float length =
        std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
    if (length <= 0.f)
      continue;
    const float take = std::min(left, length);
    const float u = take / length;
    draw(path[i - 1],
         Vector2Type{path[i - 1].x + (path[i].x - path[i - 1].x) * u,
                     path[i - 1].y + (path[i].y - path[i - 1].y) * u},
         thickness, color);
    left -= take;
  }
}

template <typename DrawLine>
void render_checkbox_mark(RectangleType rect, const HasLabel &style,
                          const HasCheckboxMark &mark, const Theme &theme,
                          float opacity, DrawLine draw) {
  const auto inset = resolve_text_inset(theme, style.text_inset);
  // The inset still bounds the mark whatever fraction the caller asked for,
  // so a heavy check can't run off the indicator it belongs to.
  const float fraction = std::max(0.f, mark.size_fraction);
  const float size = std::max(0.f, std::min({rect.width * fraction,
                                          rect.height * fraction,
                                          rect.width - 2.f * inset.x,
                                          rect.height - 2.f * inset.y}));
  if (size <= 0.f) return;
  float x = rect.x + (rect.width - size) * .5f;
  if (style.alignment == TextAlignment::Left) x = rect.x + inset.x;
  if (style.alignment == TextAlignment::Right) x = rect.x + rect.width - inset.x - size;
  const float y = rect.y + (rect.height - size) * .5f;
  const auto color = colors::opacity_pct(
      mark.color.value_or(detail::resolve_label_color(style, theme)), opacity);
  const Vector2Type start{x + size * .20f, y + size * .50f};
  const Vector2Type joint{x + size * .43f, y + size * .73f};
  const Vector2Type end{x + size * .82f, y + size * .25f};
  const float thickness = std::max(0.f, mark.thickness.value_or(size / 11.f));
  if (thickness <= 0.f) return;
  const Vector2Type path[] = {start, joint, end};
  draw_partial(path, mark.progress, thickness, color, draw);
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

// The bottom-right corner of where the texture paints, not the top-left.
// Both renderers pass the whole size as draw_texture_pro's origin, so the
// destination rect's x/y are that corner and the painted top-left is
// (x - size.x, y - size.y).
//
// Left and Right used to be written as if this returned the top-left,
// which put a texture one full texture width outside its div on whichever
// side it named. with_texture() defaults to Alignment::None and None is
// Left, so a plain div.with_texture(tex) painted left of the box layout
// had given it — the div centred fine in a Column, the picture didn't.
// Left's y came from size.x besides, so a non-square texture sat low too.
// Center was right all along, which is why image() and sprite() looked
// fine: they pass Center explicitly.
static inline Vector2Type
position_texture(texture_manager::Texture, Vector2Type size,
                 RectangleType container,
                 texture_manager::HasTexture::Alignment alignment,
                 Vector2Type margin_px = {0.f, 0.f}) {
  switch (alignment) {
  case texture_manager::HasTexture::Alignment::Center:
    return {
        .x = container.x + margin_px.x + (container.width / 2) + (size.x / 2),
        .y = container.y + margin_px.y + (container.height / 2) + (size.y / 2),
    };
  case texture_manager::HasTexture::Alignment::Right:
    return {
        .x = container.x + container.width - margin_px.x,
        .y = container.y + margin_px.y + size.y,
    };
  case texture_manager::HasTexture::Alignment::Left:
  default:
    return {
        .x = container.x + margin_px.x + size.x,
        .y = container.y + margin_px.y + size.y,
    };
  }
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

static inline bool id_in_world(EntityID id) {
  auto opt = UICollectionHolder::getEntityForID(id);
  return opt.valid() && in_world_panel(opt.asE());
}

template <typename InputAction, typename Draw, typename Skip>
void draw_layer_scrollbars(UIContext<InputAction> &context, size_t begin,
                           size_t end, Draw draw, Skip skip, EntityID panel = -1) {
  for (size_t index = begin; index < end; ++index) {
    if (skip(index))
      continue;
    const auto &cmd = context.render_cmds[index];
    auto owner = UICollectionHolder::getEntityForID(cmd.id);
    if (!owner.valid()) continue;
    Entity &entity = owner.asE();
    if (!entity.has<HasScrollView>() || !entity.has<UIComponent>()) continue;
    if (world_placement(entity).panel != panel) continue;
    const auto &cmp = entity.get<UIComponent>();
    if (!cmp.was_rendered_to_screen || detail::is_hidden_for_render(entity)) continue;
    const auto &scroll = entity.get<HasScrollView>();
    // Ride an outer view's scroll the same way the frame around us does.
    // A scaled view's bar scales with it, so the geometry comes from the
    // layout rect and the draw runs under the matrix.
    const auto matrix = detail::resolve_matrix_transform(entity);
    const std::vector<ClipMask> clips =
        matrix ? detail::clip_masks(entity) : std::vector<ClipMask>{};
    const RectangleType view =
        matrix ? cmp.rect()
               : detail::apply_ancestor_transform(entity, cmp.rect());
    const auto metrics = scrollbar_metrics(
        scroll, cmp.resolved_scaling_mode, context.screen_height,
        context.theme.ui_scale, context.screen_width);
    const detail::EntityClip clip = detail::entity_clip(entity);
    const float opacity = detail::compute_effective_opacity(entity);
    const auto draw_axis = [&](bool vertical) {
      const auto geometry = scrollbar_geometry(
          scroll, view, vertical, metrics.thickness, metrics.min_thumb);
      if (!geometry.visible) return;
      const Theme &theme = theme_for(entity, context.theme);
      const auto track = colors::opacity_pct(scroll.scrollbar_track_color.value_or(
          theme.from_usage(scroll.scrollbar_track_usage)), opacity);
      const auto thumb = colors::opacity_pct(scroll.scrollbar_thumb_color.value_or(
          theme.from_usage(scroll.scrollbar_thumb_usage)), opacity);
      // Fully rounded: at 6px wide that is a capsule, which reads as a bar.
      draw(cmd, geometry.track, track, clip, matrix, clips);
      draw(cmd, geometry.thumb, thumb, clip, matrix, clips);
    };
    if (scroll.vertical_enabled) draw_axis(true);
    if (scroll.horizontal_enabled) draw_axis(false);
  }
}

template <typename InputAction, typename Draw>
void draw_layer_scrollbars(UIContext<InputAction> &context, size_t begin,
                           size_t end, Draw draw, EntityID panel = -1) {
  draw_layer_scrollbars(context, begin, end, draw,
                        [](size_t) { return false; }, panel);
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
                     int segments = 8,
                     std::optional<CornerShape> shape = std::nullopt) {
    if (!entity.has<HasShadow>())
      return;

    Shadow shadow = entity.get<HasShadow>().shadow;
    if (shadow.style == ShadowStyle::Gaussian) {
      if (const auto prepared = detail::prepare_gaussian_shadow(
              shadow, draw_rect, corner_settings, roundness,
              effective_opacity, shape)) {
        shadow_raster::draw(prepared->raster, prepared->dest, prepared->color);
        return;
      }
      if (shadow.color.a == 0)
        return;
      // A live GPU refused the upload, or spread ate the card. Layers will
      // not match the token, and a visible shadow beats a disappearing edge.
      warn_once(0, "gaussian shadow could not rasterise, so it draws as "
                   "layers: the blur will not match the token");
      shadow.style = ShadowStyle::Soft;
      shadow.layered_spread = 2.f * shadow.sigma();
    }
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
      if (shape) {
        draw_rectangle_corners(shadow_rect, *shape, segments, shadow_color);
      } else if (corner_settings.any()) {
        draw_rectangle_rounded(shadow_rect, roundness, segments, shadow_color,
                               corner_settings);
      } else {
        draw_rectangle(shadow_rect, shadow_color);
      }
    } else {
      // Soft shadow: layered rectangles for blur effect
      int layers = static_cast<int>(shadow.layered_spread / 2.0f);
      layers = std::max(3, std::min(layers, 8)); // Clamp between 3-8 layers

      for (int i = layers; i >= 0; --i) {
        float spread = shadow.layered_spread *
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

        if (const auto layer_shape = detail::shape_offset(shape, spread * .5f)) {
          draw_rectangle_corners(shadow_rect, *layer_shape, segments, layer_color);
        } else if (corner_settings.any()) {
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
                   int segments = 8,
                   std::optional<CornerShape> shape = std::nullopt) {
    if (!entity.has<HasGlow>())
      return;
    for_each_glow_layer(entity.get<HasGlow>().glow, draw_rect,
                        effective_opacity,
                        [&](RectangleType rect, Color layer) {
                          if (const auto layer_shape = detail::shape_offset(
                                  shape, (rect.width - draw_rect.width) * .5f)) {
                            draw_rectangle_corners(rect, *layer_shape, segments,
                                                   layer);
                          } else if (corner_settings.any()) {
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

    const BevelBorder &bevel = entity.get<HasBevelBorder>().bevel;
    if (!bevel.has_bevel())
      return;

    Color light = bevel.light_color;
    Color dark = bevel.dark_color;
    if (effective_opacity < 1.0f) {
      light = colors::opacity_pct(light, effective_opacity);
      dark = colors::opacity_pct(dark, effective_opacity);
    }

    Color base_fill = colors::UI_WHITE;
    if (entity.has<HasColor>()) {
      base_fill = entity.get<HasColor>().color();
    }
    if (effective_opacity < 1.0f) {
      base_fill = colors::opacity_pct(base_fill, effective_opacity);
    }

    const Color strong_light = light;
    const Color strong_dark = dark;
    const Color mid_light = colors::lighten(base_fill, 0.35f);
    const Color mid_dark = colors::darken(base_fill, 0.35f);

    const Color base_top_left =
        bevel.style == BevelStyle::Raised ? strong_light : strong_dark;
    const Color base_bottom_right =
        bevel.style == BevelStyle::Raised ? strong_dark : strong_light;
    const Color inner_top_left =
        bevel.style == BevelStyle::Raised ? mid_light : mid_dark;
    const Color inner_bottom_right =
        bevel.style == BevelStyle::Raised ? mid_dark : mid_light;

    int layers = std::max(1, static_cast<int>(std::ceil(bevel.thickness)));
    for (int i = 0; i < layers; ++i) {
      bool inner = i > 0;
      Color top_left = inner ? inner_top_left : base_top_left;
      Color bottom_right = inner ? inner_bottom_right : base_bottom_right;

      float inset = static_cast<float>(i);
      float w = draw_rect.width - (inset * 2.0f);
      float h = draw_rect.height - (inset * 2.0f);
      if (w <= 0.0f || h <= 0.0f)
        break;

      RectangleType top = {draw_rect.x + inset, draw_rect.y + inset, w, 1.0f};
      RectangleType left = {draw_rect.x + inset, draw_rect.y + inset, 1.0f, h};
      RectangleType bottom = {draw_rect.x + inset,
                              draw_rect.y + inset + h - 1.0f, w, 1.0f};
      RectangleType right = {draw_rect.x + inset + w - 1.0f,
                             draw_rect.y + inset, 1.0f, h};

      draw_rectangle(top, top_left);
      draw_rectangle(left, top_left);
      draw_rectangle(bottom, bottom_right);
      draw_rectangle(right, bottom_right);
    }
  }

  void render_me(UIContext<InputAction> &context, FontManager &font_manager,
                 Entity &entity) {
    // Defensive check: entity must have UIComponent
    if (!entity.has<UIComponent>())
      return;
    const UIComponent &cmp = entity.get<UIComponent>();
    const float effective_opacity = detail::compute_effective_opacity(entity);
    // A matrix chain draws the layout rect itself: snapping its origin
    // first would move it away from the pivot the matrix was built round,
    // and a scaled panel can't land on whole pixels anyway.
    const auto space = detail::draw_space(
        entity, cmp.rect(),
        detail::snap_origin(cmp.rect(), cmp.resolved_scaling_mode,
                            context.theme.ui_scale));
    RectangleType draw_rect = space.rect;
    float rotation = space.rotation;

    // Box corners for border/shadow/glow, fill corners for the fill: a
    // pixel radius (or four radii) describes the inset chip, not the box.
    const detail::CornerState corner = detail::corner_state(entity, draw_rect);
    const RectangleType fill_rect = detail::fill_rect_for(
        entity, cmp, draw_rect, context.screen_width, context.screen_height,
        context.theme.ui_scale);
    const detail::CornerState fill_corner =
        detail::corner_state(entity, fill_rect);
    const std::bitset<4> corner_settings = corner.corners;
    const float roundness = corner.roundness;
    const float fill_roundness = fill_corner.roundness;
    const int segments = corner.segments;

    const Vector2Type rot_center = space.center;
    float centerX = rot_center.x;
    float centerY = rot_center.y;
    if (space.matrix)
      push_transform(*space.matrix, space.clips);
    else
      push_rotation(centerX, centerY, rotation);

    // Draw shadow first (behind the element)
    render_shadow(entity, draw_rect, corner_settings, effective_opacity,
                  roundness, segments, corner.shape);
    render_glow(entity, draw_rect, corner_settings, effective_opacity,
                roundness, segments, corner.shape);
    // Shadow and glow painted under the ancestor clip; the rest of the
    // widget takes its own clip too.
    if (const detail::EntityClip clip = detail::entity_clip(entity);
        !clip.rotated() && clip.plan.differs())
      begin_scissor_mode(static_cast<int>(clip.plan.full->x),
                         static_cast<int>(clip.plan.full->y),
                         static_cast<int>(clip.plan.full->width),
                         static_cast<int>(clip.plan.full->height));

    // Glass after the shadow and before the fill: the shadow belongs on
    // the backdrop, and the fill is the tint a caller may be using
    // instead of the material's.
    if (const auto glass = detail::backdrop_blur_shape(
            entity, fill_rect, corner_settings, fill_roundness, segments,
            rotation, fill_corner.shape, space.matrix, space.clips)) {
      // The blur samples screen pixels, so it runs outside the matrix
      // and maps its own fan back through it.
      if (space.matrix)
        pop_transform();
      draw_backdrop_blur(*glass, entity.get<HasBackdropBlur>().material,
                         effective_opacity);
      if (space.matrix)
        push_transform(*space.matrix, space.clips);
    }

    // Custom draw (behind): drawn before the widget's own fill.
    if (entity.has<HasOnDraw>() && entity.get<HasOnDraw>().bg)
      entity.get<HasOnDraw>().bg(detail::draw_context(
          draw_rect, cmp, context.theme.ui_scale, context.screen_width,
          context.screen_height));

    if (const auto fill =
            detail::gradient_fill_for(context, entity, effective_opacity)) {
      // The fill rect and corners a flat fill gets, background inset
      // included: the gradient is the fill, not a rectangle near it.
      if (fill_corner.shape)
        draw_rectangle_corners_gradient(fill_rect, *fill_corner.shape, segments,
                                        fill->stops(), fill->horizontal);
      else if (fill->inner_stops.empty())
        draw_rectangle_rounded_gradient(fill_rect, fill_roundness, segments,
                                        corner_settings, fill->from, fill->to,
                                        fill->horizontal);
      else
        draw_rectangle_rounded_gradient(fill_rect, fill_roundness, segments,
                                        corner_settings, fill->stops(),
                                        fill->horizontal);
    }
    if (entity.has<HasColor>() && !entity.has<HasGradient>()) {
      Color col = detail::background_for(context, entity);

      if (effective_opacity < 1.0f) {
        col = colors::opacity_pct(col, effective_opacity);
      }

      if (col.a > 0) {
        if (fill_corner.shape)
          draw_rectangle_corners(fill_rect, *fill_corner.shape, segments, col);
        else
          draw_rectangle_rounded(fill_rect, fill_roundness, segments, col,
                                 corner_settings);
      }
    }

    detail::for_each_line(
        entity, draw_rect, effective_opacity,
        [](Vector2Type from, Vector2Type to, float thickness, Color color) {
          draw_line_ex(from, to, thickness, color);
        });

    detail::for_each_path(
        entity, draw_rect, effective_opacity,
        [](FlatPath flat, const PathPaint &paint, Color color) {
          if (paint.filled)
            draw_flat_path_filled(flat, color);
          else
            draw_flat_path_stroked(flat, paint.width, color, paint.dash);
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
            cmp.resolved_scaling_mode, context.theme.ui_scale,
            context.screen_height, context.screen_width));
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
        if (auto stroke = detail::border_stroke(border, roundness, corner_settings, corner.shape.has_value())) {
          const auto &[edge, side] = *stroke;
          if (corner.shape)
            draw_uniform_border(draw_rect, *corner.shape, segments,
                                side.thickness.value, colors::opacity_pct(side.color, effective_opacity), edge);
          else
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

    // Compound widget sub-parts, over the owner's border and under its
    // label. Rotation is already pushed.
    detail::for_each_widget_part(
        context, entity, draw_rect, effective_opacity,
        [](RectangleType rect, Color color, float roundness, int segments,
           std::bitset<4> corners, const std::optional<CornerShape> &shape) {
          if (shape)
            draw_rectangle_corners(rect, *shape, segments, color);
          else
            draw_rectangle_rounded(rect, roundness, segments, color, corners);
        },
        [](RectangleType rect, float roundness, int segments,
           std::bitset<4> corners, float thickness, Color color,
           BorderEdge edge, const std::optional<CornerShape> &shape) {
          if (shape)
            draw_uniform_border(rect, *shape, segments, thickness, color,
                                edge);
          else
            draw_uniform_border(rect, roundness, segments, corners,
                                thickness, color, edge);
        },
        [](RectangleType rect, Color color) { draw_rectangle(rect, color); });

    if (entity.has<HasCheckboxMark>()) {
      render_checkbox_mark(draw_rect, entity.get<HasLabel>(), entity.get<HasCheckboxMark>(), detail::theme_for(entity, context.theme),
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
                                        theme.text_scale,
                                        context.screen_height,
                                        context.screen_width);
      }
      const float label_line_h = detail::resolved_line_height(
          hasLabel, cmp, context.screen_height, context.screen_width);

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
      const detail::EntityClip entity_clip = detail::entity_clip(entity);
      // Inside a rotated clip the ancestor rectangle is not a clip any
      // more, and restoring it would square off the rest of the run. The
      // full plan also carries an element shader's mask, which a label
      // scissor built from ancestors alone would drop.
      const bool has_clip = !entity_clip.rotated() && entity_clip.plan.full.has_value();
      const RectangleType clip_rect = entity_clip.plan.full.value_or(RectangleType{});
      if (has_clip) {
        ancestor_clip = clip_rect;
        label_clip = detail::intersect_rects(label_clip, clip_rect);
      }
      // A matrix label is exempt for the same reason a rotated one is,
      // and one more: its box is in layout space, so an axis-aligned
      // scissor built from it would clip somewhere else entirely. Any
      // ancestor clip is already scissored in screen space around us.
      const bool clip_label = !space.matrix && rotation == 0.f &&
                              label_clip.width > 0.f &&
                              label_clip.height > 0.f;
      if (clip_label)
        begin_scissor_mode(static_cast<int>(label_clip.x),
                           static_cast<int>(label_clip.y),
                           static_cast<int>(label_clip.width),
                           static_cast<int>(label_clip.height));
      // The glyphs lean, the box doesn't. The clip above already grew
      // by the lean, so the scissor isn't what cuts the top off.
      if (effects.skew_x != 0.f)
        push_transform(effects.skew_transform(text_rect));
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
      if (effects.skew_x != 0.f)
        pop_transform();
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
      entity.get<HasOnDraw>().fg(detail::draw_context(
          draw_rect, cmp, context.theme.ui_scale, context.screen_width,
          context.screen_height));

    if (space.matrix)
      pop_transform();
    else
      pop_rotation();
  }

  void render(UIContext<InputAction> &context, FontManager &font_manager,
              Entity &entity, detail::ClipSession *session = nullptr,
              bool world_pass = false) {
    if (detail::is_hidden_for_render(entity)) return;
    if (!world_pass && detail::in_world_panel(entity)) return;
    if (entity.has<HasDragPreview>()) {
      if (session) session->close();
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

    detail::ClipSession own_session;
    const detail::EntityClip clip = detail::entity_clip(entity);
    bool needs_scissor = !clip.rotated() && clip.plan.full.has_value();
    bool in_detour = false;
    if (clip.rotated()) {
      detail::ClipSession *active = session ? session : &own_session;
      in_detour = active->enter(clip.chain);
      if (in_detour && active->detour.empty)
        return;
      needs_scissor = !in_detour && clip.plan.full.has_value();
    } else if (session) {
      session->close();
    }
    if (!in_detour && clip.plan.ancestor.has_value()) {
      const RectangleType clip_rect = *clip.plan.ancestor;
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
        const RectangleType er = detail::screen_bounds(
            entity, detail::decoration_rect(entity, cmp.rect()));
        RectangleType vis = detail::intersect_rects(er, clip_rect);
        if (vis.width <= 0.0f || vis.height <= 0.0f)
          return;
      }
      begin_scissor_mode(static_cast<int>(clip_rect.x),
                         static_cast<int>(clip_rect.y),
                         static_cast<int>(clip_rect.width),
                         static_cast<int>(clip_rect.height));
    }

    // Update scroll view content size before rendering (after layout is done)
    if (entity.has<HasScrollView>()) {
      detail::update_scroll_view_content_size(entity);
    }

    if (entity.has_any<HasColor, HasGradient, HasLine, HasPath, HasLabel, HasBorder, HasShadow, HasGlow,
                       HasNineSliceBorder, HasBevelBorder, ui::HasImage,
                       texture_manager::HasTexture, FocusClusterRoot, HasOnDraw,
                       HasCircularProgressState, HasScrollView,
                       HasBackdropBlur, HasWidgetParts>() ||
        context.visual_focus_id == entity.id) {
      const bool shaded = entity.has<HasShader>() && entity.get<HasShader>().shader &&
                          entity.get<HasShader>().shader->id != 0 &&
                          !detail::transform_takes_shader(entity);
      if (shaded && entity.get<HasShader>().effect)
        entity.get<HasShader>().effect->apply();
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
    shadow_raster::begin_frame();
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
    paint_commands(context, font_manager);
    context.render_cmds.clear();
  }

  // The commands in the context, through the one clip tree. A world
  // panel swaps its own commands in and names itself, so it gets the
  // same rounded, rotated and captured clips, scrollbars and focus
  // the screen pass has instead of a flat loop of its own.
  void paint_commands(UIContext<InputAction> &context,
                      FontManager &font_manager, EntityID world_panel = -1) {
    const auto focus_paint = detail::prepare_focus_paint(context);
    const auto over_paints = detail::prepare_over_paints(context);
    const auto clips =
        detail::prepare_rounded_clips(context, world_panel >= 0);
    const auto scrollbar = [](const RenderInfo &cmd, RectangleType rect,
                              ColorType color,
                              const detail::EntityClip &clip,
                              const std::optional<Transform2D> &matrix,
                              const std::vector<ClipMask> &clips) {
      capture::Scope attribute(cmd.id, cmd.layer);
      detail::with_entity_clip(clip, [&] {
        if (matrix) push_transform(*matrix, clips);
        draw_rectangle_rounded(rect, 1.f, 6, color, std::bitset<4>().set());
        if (matrix) pop_transform();
      });
    };
    int cursor_to_set = 0; // Default cursor
    // One command, its clipped content, then what paints over it. The
    // container's own focus ring and over-paint stay outside its clip --
    // a ring is around the card -- while a descendant's are inside, where
    // the corners can cut them. Each nesting level gets its own rotated
    // session, closed before the rounded target around it composites.
    const std::function<void(size_t, detail::ClipSession &)> paint =
        [&](size_t index, detail::ClipSession &clip_session) {
      const auto &cmd = context.render_cmds[index];
      const auto own_and_content = [&](detail::ClipSession &session) {
        if (auto opt = UICollectionHolder::getEntityForID(cmd.id); opt.valid()) {
          Entity &ent = opt.asE();
          capture::Scope attribute(ent.id, cmd.layer);
          render(context, font_manager, ent, &session, world_panel >= 0);
          if (context.is_hot(ent.id) && ent.has<HasCursor>())
            cursor_to_set = to_cursor_id(ent.get<HasCursor>().cursor);
        }
        const auto children = clips.content.find(index);
        if (children == clips.content.end())
          return;
        const auto paint_children = [&] {
          detail::ClipSession inner_session;
          for (const size_t child : children->second)
            paint(child, inner_session);
          inner_session.close();
          // The bars belong to the content they scroll, corners included.
          detail::draw_layer_scrollbars(context, index, index + 1, scrollbar, world_panel);
          for (const size_t child : children->second)
            if (!clips.special(child))
              detail::draw_layer_scrollbars(context, child, child + 1,
                                            scrollbar, world_panel);
        };
        if (const auto shape = clips.shapes.find(index);
            shape != clips.shapes.end()) {
          session.close();
          with_rounded_clip(shape->second, paint_children);
        } else {
          paint_children();
        }
      };
      if (clips.captures.contains(index)) {
        clip_session.close();
        auto opt = UICollectionHolder::getEntityForID(cmd.id);
        const auto specs =
            opt.valid() ? detail::captured_specs(context, opt.asE())
                        : std::vector<detail::CaptureSpec>{};
        const std::function<void(size_t)> captured = [&](size_t at) {
          if (at == specs.size()) {
            detail::ClipSession inner_session;
            own_and_content(inner_session);
            inner_session.close();
            return;
          }
          detail::CapturedSubtreeScope scope(specs[at].data, specs[at].points);
          if (!scope.empty())
            captured(at + 1);
          scope.end();
        };
        captured(0);
      } else {
        own_and_content(clip_session);
      }
      const bool focus_here = focus_paint && !focus_paint->travelling &&
                              focus_paint->after_command == index &&
                              (world_panel >= 0 ||
                               !detail::id_in_world(focus_paint->entity_id));
      const bool over_here = std::any_of(
          over_paints.begin(), over_paints.end(), [&](const auto &o) {
            return o.after_command == index &&
                   (world_panel >= 0 || !detail::id_in_world(o.entity_id));
          });
      if (focus_here || over_here)
        clip_session.close();
      if (focus_here)
        detail::draw_focus_paint(*focus_paint);
      for (const auto &over : over_paints)
        if (over.after_command == index &&
            (world_panel >= 0 || !detail::id_in_world(over.entity_id)))
          detail::draw_over_paint(over);
    };
    const auto in_clip = [&](size_t index) {
      return clips.claimed.contains(index) || clips.special(index);
    };
    const auto travelling_focus = [&](int layer) {
      if (focus_paint && focus_paint->travelling &&
          focus_paint->layer == layer &&
          (world_panel >= 0 || !detail::id_in_world(focus_paint->entity_id)))
        detail::draw_focus_paint(*focus_paint);
    };
    size_t layer_begin = 0;
    detail::ClipSession clip_session;
    for (size_t index = 0; index < context.render_cmds.size(); ++index) {
      const auto &cmd = context.render_cmds[index];
      if (cmd.layer != context.render_cmds[layer_begin].layer) {
        clip_session.close();
        detail::draw_layer_scrollbars(context, layer_begin, index, scrollbar,
                                      in_clip, world_panel);
        travelling_focus(context.render_cmds[layer_begin].layer);
        layer_begin = index;
      }
      if (!clips.claimed.contains(index))
        paint(index, clip_session);
    }
    clip_session.close();
    detail::draw_layer_scrollbars(context, layer_begin, context.render_cmds.size(), scrollbar, in_clip, world_panel);
    if (!context.render_cmds.empty())
      travelling_focus(context.render_cmds[layer_begin].layer);
    if (world_panel < 0)
      set_mouse_cursor(cursor_to_set);
  }
};

// Render one subtree into rt with the subtree root at the texture origin.
//
// The subtree is detached for the pass, the way draw_drag_preview detaches
// its source: the root's parent is cut, its visibility forced, and its
// effective opacity baked into the root. Ancestor clip, scroll, hidden
// state and world transforms therefore cannot leak into the texture (a
// hidden subtree still renders), while transforms, clips and scrolls
// inside the subtree keep working. Painting goes through
// RenderImm::for_each_with_derived over the subtree's own render_cmds, so
// render-layer ordering, focus and over-paints, and scrollbars match the
// main frame instead of plain document order. The texture is cleared
// transparent and painted with separate blend factors, so no stale pixels
// from a previous occupant survive and translucent content keeps its alpha
// instead of squaring it. Everything detached or moved is restored before
// returning, including the context's render_cmds.
template <typename InputAction>
void render_subtree_to_texture(RenderImm<InputAction> &renderer,
                               UIContext<InputAction> &context,
                               FontManager &font_manager, Entity &root,
                               graphics::RenderTextureType &rt) {
  if (!root.has<UIComponent>())
    return;
  const RectangleType root_rect = root.get<UIComponent>().rect();
  const Vector2Type offset{-root_rect.x, -root_rect.y};

  // Collect the subtree in document (pre-order) order.
  std::vector<EntityID> subtree_ids;
  std::set<EntityID> in_subtree;
  const auto collect = [&](auto &&self, Entity &entity) -> void {
    if (!in_subtree.insert(entity.id).second)
      return;
    subtree_ids.push_back(entity.id);
    for (auto id : entity.get<UIComponent>().children) {
      auto child = UICollectionHolder::getEntityForID(id);
      if (child && child.asE().has<UIComponent>())
        self(self, child.asE());
    }
  };
  collect(collect, root);

  // The subtree's paint commands: the context's, filtered to the subtree,
  // carrying the layers layout assigned. After a main render the context
  // list is drained, so fall back to document order at each entity's
  // render_layer -- the order queue_render would have produced.
  std::vector<RenderInfo> subtree_cmds;
  for (const auto &cmd : context.render_cmds) {
    if (in_subtree.contains(cmd.id))
      subtree_cmds.push_back(cmd);
  }
  if (subtree_cmds.empty()) {
    for (auto id : subtree_ids) {
      auto ent = UICollectionHolder::getEntityForID(id);
      subtree_cmds.push_back(
          RenderInfo{id, ent.asE().get<UIComponent>().render_layer});
    }
  }

  TextureModeScope target(rt);
  if (!target.active())
    return;
  ::afterhours::detail::clear_layer_background(colors::transparent());

  // Detach the root (preserving its effective opacity, which the parent
  // chain contributed) and shift the subtree to the texture origin.
  const float effective_opacity = detail::compute_effective_opacity(root);
  const bool had_opacity = root.has<HasOpacity>();
  const float original_opacity =
      had_opacity ? root.get<HasOpacity>().value : 1.f;
  root.addComponentIfMissing<HasOpacity>().value = effective_opacity;
  auto &root_cmp = root.get<UIComponent>();
  const EntityID parent = root_cmp.parent;
  const bool root_should_hide = root_cmp.should_hide;
  const bool root_had_should_hide = root.has<ShouldHide>();
  if (root_had_should_hide)
    root.removeComponent<ShouldHide>();
  root_cmp.parent = -1;
  root_cmp.should_hide = false;

  struct SavedLayout {
    EntityID id;
    decltype(UIComponent::computed_rel) position;
    bool was_rendered_to_screen;
  };
  std::vector<SavedLayout> saved;
  saved.reserve(subtree_ids.size());
  for (auto id : subtree_ids) {
    auto ent = UICollectionHolder::getEntityForID(id);
    auto &cmp = ent.asE().get<UIComponent>();
    saved.push_back(SavedLayout{id, cmp.computed_rel,
                                cmp.was_rendered_to_screen});
    cmp.computed_rel[Axis::X] += offset.x;
    cmp.computed_rel[Axis::Y] += offset.y;
    // A hidden or never-screen-rendered subtree has this clear, which
    // would make draw_layer_scrollbars skip its scrollbars.
    cmp.was_rendered_to_screen = true;
  }

  std::vector<RenderInfo> saved_cmds;
  saved_cmds.swap(context.render_cmds);
  context.render_cmds = std::move(subtree_cmds);
  {
    blend_separate_scope layer_blend(blend::Separate{});
    renderer.for_each_with_derived(root, context, font_manager, 0.f);
  }
  context.render_cmds.swap(saved_cmds);

  for (const auto &entry : saved) {
    auto ent = UICollectionHolder::getEntityForID(entry.id);
    if (!ent)
      continue;
    Entity &entity = ent.asE();
    auto &cmp = entity.get<UIComponent>();
    cmp.computed_rel = entry.position;
    cmp.was_rendered_to_screen = entry.was_rendered_to_screen;
  }
  root_cmp.parent = parent;
  root_cmp.should_hide = root_should_hide;
  if (root_had_should_hide)
    root.addComponent<ShouldHide>();
  if (had_opacity)
    root.get<HasOpacity>().value = original_opacity;
  else
    root.removeComponent<HasOpacity>();
}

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
                      float rotation = 0.f, Vector2Type rot_center = {},
                      std::optional<CornerShape> shape = std::nullopt) {
    if (!entity.has<HasShadow>())
      return;

    Shadow shadow = entity.get<HasShadow>().shadow;
    if (shadow.style == ShadowStyle::Gaussian) {
      if (const auto prepared = detail::prepare_gaussian_shadow(
              shadow, draw_rect, corner_settings, roundness,
              effective_opacity, shape)) {
        buffer.add_gaussian_shadow(prepared->raster, prepared->dest,
                                   prepared->color, layer, entity.id,
                                   rotation, rot_center.x, rot_center.y);
        return;
      }
      if (shadow.color.a == 0)
        return;
      shadow.style = ShadowStyle::Soft;
      shadow.layered_spread = 2.f * shadow.sigma();
    }
    Color shadow_color = shadow.color;
    if (effective_opacity < 1.0f) {
      shadow_color.a =
          static_cast<unsigned char>(shadow_color.a * effective_opacity);
    }

    if (shadow.style == ShadowStyle::Hard) {
      RectangleType shadow_rect = {draw_rect.x + shadow.offset_x,
                                   draw_rect.y + shadow.offset_y,
                                   draw_rect.width, draw_rect.height};
      if (shape.has_value() || corner_settings.any()) {
        buffer.add_rounded_rectangle(shadow_rect, shadow_color, roundness,
                                     segments, corner_settings, layer,
                                     entity.id, rotation, rot_center.x,
                                     rot_center.y,
                                     shape ? &*shape : nullptr);
      } else {
        buffer.add_rectangle(shadow_rect, shadow_color, layer, entity.id,
                             rotation, rot_center.x, rot_center.y);
      }
    } else {
      int layers = static_cast<int>(shadow.layered_spread / 2.0f);
      layers = std::max(3, std::min(layers, 8));

      for (int i = layers; i >= 0; --i) {
        float spread = shadow.layered_spread *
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

        const std::optional<CornerShape> layer_shape =
            detail::shape_offset(shape, spread * .5f);
        if (layer_shape.has_value() || corner_settings.any()) {
          buffer.add_rounded_rectangle(shadow_rect, layer_color, roundness,
                                       segments, corner_settings, layer,
                                       entity.id, rotation, rot_center.x,
                                       rot_center.y,
                                       layer_shape ? &*layer_shape : nullptr);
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
                    float rotation = 0.f, Vector2Type rot_center = {},
                    std::optional<CornerShape> shape = std::nullopt) {
    if (!entity.has<HasGlow>())
      return;
    for_each_glow_layer(entity.get<HasGlow>().glow, draw_rect,
                        effective_opacity,
                        [&](RectangleType rect, Color lc) {
                          const std::optional<CornerShape> layer_shape =
                              detail::shape_offset(
                                  shape, (rect.width - draw_rect.width) * .5f);
                          if (layer_shape.has_value() || corner_settings.any()) {
                            buffer.add_rounded_rectangle(
                                rect, lc, roundness, segments, corner_settings,
                                layer, entity.id, rotation, rot_center.x,
                                rot_center.y,
                                layer_shape ? &*layer_shape : nullptr);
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

    const BevelBorder &bevel = entity.get<HasBevelBorder>().bevel;
    if (!bevel.has_bevel())
      return;

    Color light = bevel.light_color;
    Color dark = bevel.dark_color;
    if (effective_opacity < 1.0f) {
      light = colors::opacity_pct(light, effective_opacity);
      dark = colors::opacity_pct(dark, effective_opacity);
    }

    Color base_fill = colors::UI_WHITE;
    if (entity.has<HasColor>()) {
      base_fill = entity.get<HasColor>().color();
    }
    if (effective_opacity < 1.0f) {
      base_fill = colors::opacity_pct(base_fill, effective_opacity);
    }

    const Color strong_light = light;
    const Color strong_dark = dark;
    const Color mid_light = colors::lighten(base_fill, 0.35f);
    const Color mid_dark = colors::darken(base_fill, 0.35f);

    const Color base_top_left =
        bevel.style == BevelStyle::Raised ? strong_light : strong_dark;
    const Color base_bottom_right =
        bevel.style == BevelStyle::Raised ? strong_dark : strong_light;
    const Color inner_top_left =
        bevel.style == BevelStyle::Raised ? mid_light : mid_dark;
    const Color inner_bottom_right =
        bevel.style == BevelStyle::Raised ? mid_dark : mid_light;

    int layers = std::max(1, static_cast<int>(std::ceil(bevel.thickness)));
    for (int i = 0; i < layers; ++i) {
      bool inner = i > 0;
      Color top_left = inner ? inner_top_left : base_top_left;
      Color bottom_right = inner ? inner_bottom_right : base_bottom_right;

      float inset = static_cast<float>(i);
      float w = draw_rect.width - (inset * 2.0f);
      float h = draw_rect.height - (inset * 2.0f);
      if (w <= 0.0f || h <= 0.0f)
        break;

      RectangleType top = {draw_rect.x + inset, draw_rect.y + inset, w, 1.0f};
      RectangleType left = {draw_rect.x + inset, draw_rect.y + inset, 1.0f, h};
      RectangleType bottom = {draw_rect.x + inset,
                              draw_rect.y + inset + h - 1.0f, w, 1.0f};
      RectangleType right = {draw_rect.x + inset + w - 1.0f,
                             draw_rect.y + inset, 1.0f, h};

      buffer.add_rectangle(top, top_left, layer, entity.id, rotation,
                           rot_center.x, rot_center.y);
      buffer.add_rectangle(left, top_left, layer, entity.id, rotation,
                           rot_center.x, rot_center.y);
      buffer.add_rectangle(bottom, bottom_right, layer, entity.id, rotation,
                           rot_center.x, rot_center.y);
      buffer.add_rectangle(right, bottom_right, layer, entity.id, rotation,
                           rot_center.x, rot_center.y);
    }
  }

  void collect_me(RenderCommandBuffer &buffer, UIContext<InputAction> &context,
                  FontManager &font_manager, Entity &entity, int layer) {
    // Defensive check: entity must have UIComponent
    if (!entity.has<UIComponent>())
      return;
    const UIComponent &cmp = entity.get<UIComponent>();

    const float effective_opacity = detail::compute_effective_opacity(entity);
    const auto space = detail::draw_space(
        entity, cmp.rect(),
        detail::snap_origin(cmp.rect(), cmp.resolved_scaling_mode,
                            context.theme.ui_scale));
    RectangleType draw_rect = space.rect;
    float rotation = space.rotation;
    const float world_center_x = space.center.x;
    const float world_center_y = space.center.y;
    // The pair wraps this entity's commands and nothing else. A scissor
    // for its label would sit inside, which is why a matrix label doesn't
    // emit one: scissors are screen space and the label isn't.
    if (space.matrix)
      buffer.add_transform_start(*space.matrix, layer, entity.id, space.clips);

    // Box corners for border/shadow/glow, fill corners for the fill: a
    // pixel radius (or four radii) describes the inset chip, not the box.
    const detail::CornerState corner = detail::corner_state(entity, draw_rect);
    const RectangleType fill_rect = detail::fill_rect_for(
        entity, cmp, draw_rect, context.screen_width, context.screen_height,
        context.theme.ui_scale);
    const detail::CornerState fill_corner =
        detail::corner_state(entity, fill_rect);
    const std::bitset<4> corner_settings = corner.corners;
    const float roundness = corner.roundness;
    const float fill_roundness = fill_corner.roundness;
    const int segments = corner.segments;

    // Shadow first
    collect_shadow(buffer, entity, draw_rect, corner_settings,
                   effective_opacity, layer, roundness, segments, rotation,
                   space.center, corner.shape);
    collect_glow(buffer, entity, draw_rect, corner_settings,
                 effective_opacity, layer, roundness, segments, rotation,
                 space.center, corner.shape);
    // A new ScissorStart replaces the active clip at dispatch, so no end
    // command is needed in the middle. Shadow and glow stay under the
    // ancestor clip; glass and the rest take the widget's own too.
    if (const detail::EntityClip clip = detail::entity_clip(entity);
        !clip.rotated() && clip.plan.differs())
      buffer.add_scissor_start(static_cast<int>(clip.plan.full->x),
                               static_cast<int>(clip.plan.full->y),
                               static_cast<int>(clip.plan.full->width),
                               static_cast<int>(clip.plan.full->height), layer,
                               entity.id);

    if (const auto glass = detail::backdrop_blur_shape(
            entity, fill_rect, corner_settings, fill_roundness, segments,
            rotation, fill_corner.shape, space.matrix, space.clips)) {
      if (space.matrix)
        buffer.add_transform_end(layer, entity.id);
      buffer.add_backdrop_blur(*glass,
                               entity.get<HasBackdropBlur>().material,
                               effective_opacity, layer, entity.id);
      if (space.matrix)
        buffer.add_transform_start(*space.matrix, layer, entity.id,
                                   space.clips);
    }

    // Custom draw (behind): enqueued before the fill so it renders under the
    // widget; the fn pointer is stable on the HasOnDraw component for the frame.
    if (entity.has<HasOnDraw>() && entity.get<HasOnDraw>().bg) {
      const auto draw = detail::draw_context(
          draw_rect, cmp, context.theme.ui_scale, context.screen_width,
          context.screen_height);
      buffer.add_custom(draw_rect, &entity.get<HasOnDraw>().bg.fn,
                        draw.scale, layer, entity.id, rotation,
                        world_center_x, world_center_y, draw.design_scale);
    }

    if (const auto fill =
            detail::gradient_fill_for(context, entity, effective_opacity))
      buffer.add_gradient_rectangle(
          fill_rect, fill->from, fill->to, fill->horizontal, layer, entity.id,
          rotation, world_center_x, world_center_y, fill_roundness, segments,
          corner_settings, fill->inner_stops,
          fill_corner.shape ? &*fill_corner.shape : nullptr);

    // Background color
    if (entity.has<HasColor>() && !entity.has<HasGradient>()) {
      Color col = detail::background_for(context, entity);

      if (effective_opacity < 1.0f) {
        col = colors::opacity_pct(col, effective_opacity);
      }

      if (col.a > 0) {
        buffer.add_rounded_rectangle(
            fill_rect, col, fill_roundness, segments,
            corner_settings, layer, entity.id, rotation, world_center_x,
            world_center_y, fill_corner.shape ? &*fill_corner.shape : nullptr);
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

    detail::for_each_path(
        entity, draw_rect, effective_opacity,
        [&](FlatPath flat, const PathPaint &paint, Color color) {
          const Vector2Type pivot{world_center_x, world_center_y};
          for (FlatSubpath &sub : flat.subpaths)
            for (Vector2Type &point : sub.points)
              point = detail::rotate_point_around(point, pivot, rotation);
          buffer.add_path(flat, paint.filled, paint.width, color, paint.dash,
                          layer, entity.id);
        });

    // Over the fill: filled panel art would otherwise be hidden by it, and a
    // transparent-center border still lets the fill show through.
    if (entity.has<HasNineSliceBorder>()) {
      collect_nine_slice(buffer, entity, draw_rect, effective_opacity, layer,
                         rotation, space.center);
    }

    // Bevel border
    collect_bevel(buffer, entity, draw_rect, effective_opacity, layer,
                  rotation, space.center);

    // Circular progress
    collect_circular_progress(buffer, entity, draw_rect, effective_opacity,
                              layer, rotation);

    // Border
    if (entity.has<HasBorder>()) {
      Border border = entity.template get<HasBorder>().border;
      for (auto *side : {&border.top, &border.right, &border.bottom, &border.left}) {
        side->thickness = pixels(resolve_to_pixels(side->thickness, context.screen_height,
            cmp.resolved_scaling_mode, context.theme.ui_scale,
            context.screen_height, context.screen_width));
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
        if (auto stroke = detail::border_stroke(border, roundness, corner_settings, corner.shape.has_value())) {
          const auto &[edge, side] = *stroke;
          buffer.add_border(draw_rect, colors::opacity_pct(side.color, effective_opacity), roundness,
                            segments, corner_settings, side.thickness.value, layer, entity.id, edge,
                            rotation, world_center_x, world_center_y,
                            corner.shape ? &*corner.shape : nullptr);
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

    // Compound widget sub-parts, in the same place RenderImm puts them.
    detail::for_each_widget_part(
        context, entity, draw_rect, effective_opacity,
        [&](RectangleType rect, Color color, float roundness, int segments,
            std::bitset<4> corners,
            const std::optional<CornerShape> &shape) {
          buffer.add_rounded_rectangle(rect, color, roundness, segments,
                                       corners, layer, entity.id, rotation,
                                       world_center_x, world_center_y,
                                       shape ? &*shape : nullptr);
        },
        [&](RectangleType rect, float roundness, int segments,
            std::bitset<4> corners, float thickness, Color color,
            BorderEdge edge, const std::optional<CornerShape> &shape) {
          buffer.add_border(rect, color, roundness, segments, corners,
                            thickness, layer, entity.id, edge, rotation,
                            world_center_x, world_center_y,
                            shape ? &*shape : nullptr);
        },
        [&](RectangleType rect, Color color) {
          buffer.add_rounded_rectangle(rect, color, 0.f, 1, corner_settings,
                                       layer, entity.id, rotation,
                                       world_center_x, world_center_y);
        });

    // Label/text
    if (entity.has<HasCheckboxMark>()) {
      render_checkbox_mark(draw_rect, entity.get<HasLabel>(), entity.get<HasCheckboxMark>(), detail::theme_for(entity, context.theme),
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
                                        theme.text_scale,
                                        context.screen_height,
                                        context.screen_width);
      }
      const float label_line_h = detail::resolved_line_height(
          hasLabel, cmp, context.screen_height, context.screen_width);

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
      const detail::EntityClip entity_clip = detail::entity_clip(entity);
      // Inside a rotated clip the ancestor rectangle is not a clip any
      // more, and restoring it would square off the rest of the run. The
      // full plan also carries an element shader's mask, which a label
      // scissor built from ancestors alone would drop.
      const bool has_clip = !entity_clip.rotated() && entity_clip.plan.full.has_value();
      const RectangleType clip_rect = entity_clip.plan.full.value_or(RectangleType{});
      if (has_clip) {
        ancestor_clip = clip_rect;
        label_clip = detail::intersect_rects(label_clip, clip_rect);
      }
      // A matrix label is exempt for the same reason a rotated one is,
      // and one more: its box is in layout space, so an axis-aligned
      // scissor built from it would clip somewhere else entirely. Any
      // ancestor clip is already scissored in screen space around us.
      const bool clip_label = !space.matrix && rotation == 0.f &&
                              label_clip.width > 0.f &&
                              label_clip.height > 0.f;

      // See render_me: effectively zero, not the readability floor.
      if (result.rect.height >= 1.f) {
        if (clip_label)
          buffer.add_scissor_start(
              static_cast<int>(label_clip.x), static_cast<int>(label_clip.y),
              static_cast<int>(label_clip.width),
              static_cast<int>(label_clip.height), layer, entity.id);
        if (effects.skew_x != 0.f)
          buffer.add_transform_start(effects.skew_transform(text_rect), layer,
                                     entity.id);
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

        if (effects.skew_x != 0.f)
          buffer.add_transform_end(layer, entity.id);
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
      blur_requests().push_back(
          {space.matrix ? space.matrix->bounds(draw_rect) : draw_rect,
           entity.get<HasBlur>().radius});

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
      const auto draw = detail::draw_context(
          draw_rect, cmp, context.theme.ui_scale, context.screen_width,
          context.screen_height);
      buffer.add_custom(draw_rect, &entity.get<HasOnDraw>().fg.fn,
                        draw.scale, layer, entity.id, rotation,
                        world_center_x, world_center_y, draw.design_scale);
    }
    if (space.matrix)
      buffer.add_transform_end(layer, entity.id);
  }

  void collect(RenderCommandBuffer &buffer, UIContext<InputAction> &context,
               FontManager &font_manager, Entity &entity, int layer) {
    if (detail::is_hidden_for_render(entity)) return;
    if (detail::in_world_panel(entity)) return;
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

    const detail::EntityClip clip = detail::entity_clip(entity);
    detail::collect_clip_start(buffer, clip, layer, entity.id,
                               /*ancestors_first=*/true);

    // Update scroll view content size
    if (entity.has<HasScrollView>()) {
      detail::update_scroll_view_content_size(entity);
    }

    if (entity.has_any<HasColor, HasGradient, HasLine, HasPath, HasLabel, HasBorder, HasShadow, HasGlow,
                       HasNineSliceBorder, HasBevelBorder, ui::HasImage,
                       texture_manager::HasTexture, FocusClusterRoot, HasOnDraw,
                       HasCircularProgressState, HasScrollView,
                       HasBackdropBlur, HasWidgetParts>() ||
        context.visual_focus_id == entity.id) {
      const bool shaded = entity.has<HasShader>() && entity.get<HasShader>().shader &&
                          !detail::transform_takes_shader(entity);
      if (shaded)
        buffer.add_shader_start(entity.get<HasShader>().shader, layer, entity.id,
                                entity.get<HasShader>().effect.get());
      const bool blended = entity.has<HasBlend>();
      if (blended)
        buffer.add_blend_start(entity.get<HasBlend>().mode, layer, entity.id);
      collect_me(buffer, context, font_manager, entity, layer);
      if (blended)
        buffer.add_blend_end(layer, entity.id);
      if (shaded)
        buffer.add_shader_end(layer, entity.id);
    }

    detail::collect_clip_end(buffer, clip, layer, entity.id);
  }

  virtual void for_each_with_derived(Entity &, UIContext<InputAction> &context,
                                     FontManager &font_manager,
                                     float) override {
    // Before collection, never at execution: a shadow texture chosen while
    // collecting is queued in a command.
    shadow_raster::begin_frame();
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
    const auto clips = detail::prepare_rounded_clips(context);
    // The layer is the caller's, not the command's: everything inside a
    // clip carries its container's, or sorting the buffer by layer would
    // lift content out from between the clip's two commands.
    const auto scrollbar_at = [&](int layer) {
      return [&, layer](const RenderInfo &cmd, RectangleType rect,
                        ColorType color, const detail::EntityClip &clip,
                        const std::optional<Transform2D> &matrix,
                        const std::vector<ClipMask> &masks) {
        detail::collect_clip_start(buffer, clip, layer, cmd.id);
        if (matrix) buffer.add_transform_start(*matrix, layer, cmd.id, masks);
        buffer.add_rounded_rectangle(rect, color, 1.f, 6, std::bitset<4>().set(),
                                     layer, cmd.id);
        if (matrix) buffer.add_transform_end(layer, cmd.id);
        detail::collect_clip_end(buffer, clip, layer, cmd.id);
      };
    };
    int cursor_to_set = 0;
    const std::function<void(size_t, int)> collect_at = [&](size_t index,
                                                            int layer) {
      const auto &cmd = context.render_cmds[index];
      std::vector<detail::CaptureSpec> specs;
      if (clips.captures.contains(index))
        if (auto opt = UICollectionHolder::getEntityForID(cmd.id); opt.valid())
          specs = detail::captured_specs(context, opt.asE());
      for (const auto &spec : specs)
        buffer.add_captured_start(spec.data, spec.points, layer, cmd.id);
      if (auto opt = UICollectionHolder::getEntityForID(cmd.id); opt.valid()) {
        Entity &ent = opt.asE();
        collect(buffer, context, font_manager, ent, layer);
        if (context.is_hot(ent.id) && ent.has<HasCursor>())
          cursor_to_set = to_cursor_id(ent.get<HasCursor>().cursor);
      }
      if (const auto children = clips.content.find(index);
          children != clips.content.end()) {
        const auto shape = clips.shapes.find(index);
        if (shape != clips.shapes.end())
          buffer.add_rounded_clip_start(shape->second, layer, cmd.id);
        for (const size_t child : children->second)
          collect_at(child, layer);
        detail::draw_layer_scrollbars(context, index, index + 1,
                                      scrollbar_at(layer));
        for (const size_t child : children->second)
          if (!clips.special(child))
            detail::draw_layer_scrollbars(context, child, child + 1,
                                          scrollbar_at(layer));
        if (shape != clips.shapes.end())
          buffer.add_rounded_clip_end(layer, cmd.id);
      }
      for (size_t i = 0; i < specs.size(); ++i)
        buffer.add_captured_end(layer, cmd.id);
      if (focus_paint && !focus_paint->travelling &&
          focus_paint->after_command == index &&
          !detail::id_in_world(focus_paint->entity_id)) {
        auto paint = *focus_paint;
        paint.layer = layer;
        detail::collect_focus_paint(buffer, paint);
      }
      for (const auto &over : over_paints)
        if (over.after_command == index &&
            !detail::id_in_world(over.entity_id)) {
          auto paint = over;
          paint.layer = layer;
          detail::collect_over_paint(buffer, paint);
        }
    };
    const auto in_clip = [&](size_t index) {
      return clips.claimed.contains(index) || clips.special(index);
    };
    const auto travelling_focus = [&](int layer) {
      if (focus_paint && focus_paint->travelling &&
          focus_paint->layer == layer &&
          !detail::id_in_world(focus_paint->entity_id))
        detail::collect_focus_paint(buffer, *focus_paint);
    };
    size_t layer_begin = 0;
    for (size_t index = 0; index < context.render_cmds.size(); ++index) {
      const auto &cmd = context.render_cmds[index];
      if (cmd.layer != context.render_cmds[layer_begin].layer) {
        detail::draw_layer_scrollbars(
            context, layer_begin, index,
            scrollbar_at(context.render_cmds[layer_begin].layer), in_clip);
        travelling_focus(context.render_cmds[layer_begin].layer);
        layer_begin = index;
      }
      if (!clips.claimed.contains(index))
        collect_at(index, cmd.layer);
    }
    if (!context.render_cmds.empty()) {
      detail::draw_layer_scrollbars(
          context, layer_begin, context.render_cmds.size(),
          scrollbar_at(context.render_cmds[layer_begin].layer), in_clip);
      travelling_focus(context.render_cmds[layer_begin].layer);
    }
    set_mouse_cursor(cursor_to_set);
    context.render_cmds.clear();

    if (imm::UIStylingDefaults::get().sort_draws_by_layer)
      buffer.sort();

    // Execute all commands with batching
    BatchedRenderer renderer;
    renderer.render(buffer, font_manager);
  }
};


namespace detail {
// The matrix moves ordinary draws and the recorded transform moves
// scissors, which are device rectangles and cannot ride a matrix. Both
// come from the one camera, so a clipped panel stays clipped at any zoom.
struct WorldCameraScope {
  graphics::detail::ScissorTransform previous;
  explicit WorldCameraScope(const WorldCamera &camera)
      : previous(graphics::detail::scissor_transform()) {
    const float zoom = camera.zoom == 0.f ? 1.f : camera.zoom;
    ::afterhours::detail::push_world_transform(camera.offset, camera.target,
                                               zoom);
    detail_transform::push(camera.transform());
    graphics::detail::scissor_transform() = {
        zoom, camera.offset.x - camera.target.x * zoom,
        camera.offset.y - camera.target.y * zoom};
  }
  ~WorldCameraScope() {
    detail_transform::pop();
    graphics::detail::scissor_transform() = previous;
    ::afterhours::detail::pop_world_transform();
  }
  WorldCameraScope(const WorldCameraScope &) = delete;
  WorldCameraScope &operator=(const WorldCameraScope &) = delete;
};

static inline std::set<EntityID> subtree_ids(EntityID root) {
  std::set<EntityID> ids{root};
  std::vector<EntityID> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    auto opt = UICollectionHolder::getEntityForID(id);
    if (!opt.valid() || !opt->template has<UIComponent>())
      continue;
    for (const auto child : opt->template get<UIComponent>().children)
      if (ids.insert(child).second)
        pending.push_back(child);
  }
  return ids;
}
} // namespace detail

// One queue for the world, fed by the game's own draws and by imm panels,
// so the two sort against each other instead of the UI always landing on
// top. Panels paint through the immediate renderer even when the screen
// pass is batched, because painting at a z is the whole point and a buffer
// executed later has already lost its place in the order.
//
// Text rides the camera like everything else. Zoomed in, glyphs come from
// the same atlas and get softer; zoomed out, nothing holds a readable
// floor or swaps in a placeholder. That policy belongs to the game, which
// can hide a panel or rebuild it simpler below a zoom it chooses.
template <typename InputAction> struct WorldQueue {
  WorldCamera camera;

  explicit WorldQueue(WorldCamera camera = {}) : camera(camera) {}

  template <typename Fn> void draw(float z, Fn &&fn) {
    items.push_back(
        {z, items.size(), std::function<void()>(std::forward<Fn>(fn)), -1});
  }
  void panel(EntityID id) {
    auto opt = UICollectionHolder::getEntityForID(id);
    if (!opt.valid() || !opt->template has<HasWorldAnchor>()) {
      log_error("WorldQueue::panel: entity {} has no world anchor", id);
      return;
    }
    items.push_back(
        {opt->template get<HasWorldAnchor>().z, items.size(), nullptr, id});
  }
  void panel(const Entity &entity) { panel(entity.id); }

  // Call from the world pass, before the screen renderer runs and clears
  // the frame's render commands.
  void flush(UIContext<InputAction> &context, FontManager &fonts) {
    std::stable_sort(items.begin(), items.end(),
                     [](const Item &a, const Item &b) { return a.z < b.z; });
    for (const auto &item : items) {
      if (item.panel >= 0) {
        render_panel(context, fonts, item.panel);
      } else if (item.draw) {
        detail::WorldCameraScope scope(camera);
        item.draw();
      }
    }
    items.clear();
  }

private:
  struct Item {
    float z = 0.f;
    size_t order = 0;
    std::function<void()> draw;
    EntityID panel = -1;
  };
  std::vector<Item> items;

  void render_panel(UIContext<InputAction> &context, FontManager &fonts,
                    EntityID panel_id) {
    auto opt = UICollectionHolder::getEntityForID(panel_id);
    if (!opt.valid() || !opt->template has<HasWorldAnchor>())
      return;
    const WorldAnchor anchor =
        static_cast<const WorldAnchor &>(opt->template get<HasWorldAnchor>());
    const auto ids = detail::subtree_ids(panel_id);
    std::vector<RenderInfo> commands;
    for (const auto &cmd : context.render_cmds)
      if (ids.contains(cmd.id))
        commands.push_back(cmd);
    if (commands.empty()) {
      warn_once(static_cast<int>(panel_id),
                "world panel {} has no render commands; flush the queue "
                "before the screen renderer clears them",
                panel_id);
      return;
    }
    std::stable_sort(commands.begin(), commands.end(),
                     [](RenderInfo a, RenderInfo b) {
                       return a.layer < b.layer;
                     });
    detail::WorldCameraScope scope(anchor.camera);
    std::vector<RenderInfo> saved;
    saved.swap(context.render_cmds);
    context.render_cmds = std::move(commands);
    RenderImm<InputAction> renderer;
    renderer.paint_commands(context, fonts, panel_id);
    context.render_cmds.swap(saved);
  }
};

} // namespace ui

} // namespace afterhours
