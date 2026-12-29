#pragma once

#include "../../graphics_common.h"
#include "../../backdrop_blur.h"

#include "../../capture.h"
#include "../../blend.h"

#include <algorithm>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "../../memory/arena.h"
#include "../../render_counters.h"
#include "../profiling.h"
#include "captured_subtree.h"
#include "components.h"
#include "border_rendering.h"
#include "shadow_raster.h"
#include "text_effects.h"
#include "text_stroke.h"

namespace afterhours {
namespace ui {

struct TextUnitInstance {
  const char *text;
  float x;
  float y;
  float font_size;
  Color color;
  float rotation = 0.f;
  // This unit's slice of a line gradient. Plain fields rather than an
  // optional, because units are copied into uninitialized arena memory.
  bool has_gradient = false;
  Color gradient_from{};
  Color gradient_to{};
  bool gradient_horizontal = true;
};

// TextEffects flattened for the command buffer. A text command carries a
// pointer to one of these only when it has an effect worth rasterising,
// because putting it in the union would grow every rectangle in the frame
// by the size of a decoration almost none of them have. The shadow's colour
// and offset keep their old fields; only the blur is new here.
struct TextEffectData {
  float horizontal_scale;
  float shadow_blur;
  bool has_gradient;
  Color gradient_from;
  Color gradient_to;
  bool gradient_horizontal;
  bool has_chromatic;
  Color chromatic_first;
  Color chromatic_second;
  float chromatic_offset_x;
  float chromatic_offset_y;
};

namespace detail {
inline TextEffectData pack_text_effects(const TextEffects &effects) {
  TextEffectData out{};
  out.horizontal_scale = effects.scale_x();
  out.shadow_blur = effects.has_shadow() ? effects.shadow->blur_radius : 0.f;
  out.has_gradient = effects.has_gradient();
  if (out.has_gradient) {
    out.gradient_from = effects.gradient->from;
    out.gradient_to = effects.gradient->to;
    out.gradient_horizontal = effects.gradient->horizontal;
  }
  out.has_chromatic = effects.has_chromatic();
  if (out.has_chromatic) {
    out.chromatic_first = effects.chromatic->first;
    out.chromatic_second = effects.chromatic->second;
    out.chromatic_offset_x = effects.chromatic->offset_x;
    out.chromatic_offset_y = effects.chromatic->offset_y;
  }
  return out;
}

inline TextEffects unpack_text_effects(const TextEffectData *packed,
                                       bool has_shadow, Color shadow_color,
                                       float shadow_x, float shadow_y) {
  TextEffects out;
  if (!packed) {
    if (has_shadow)
      out.shadow = TextShadow{shadow_color, shadow_x, shadow_y};
    return out;
  }
  const TextEffectData &data = *packed;
  out.horizontal_scale = data.horizontal_scale;
  if (has_shadow)
    out.shadow = TextShadow{shadow_color, shadow_x, shadow_y, data.shadow_blur};
  if (data.has_gradient)
    out.gradient =
        TextGradient{data.gradient_from, data.gradient_to, data.gradient_horizontal};
  if (data.has_chromatic)
    out.chromatic = TextChromatic{data.chromatic_first, data.chromatic_second,
                                  data.chromatic_offset_x,
                                  data.chromatic_offset_y};
  return out;
}
} // namespace detail

enum class RenderPrimitiveType {
  Line,
  Border,
  Rectangle,
  RoundedRectangle,
  GradientRectangle,
  RectangleOutline,
  RoundedRectangleOutline,
  Text,
  TextUnits,
  Image,
  ScissorStart,
  ScissorEnd,
  RoundedClipStart,
  RoundedClipEnd,
  BackdropBlur,
  RotatedClipStart,
  RotatedClipEnd,
  CapturedStart,
  CapturedEnd,
  ShaderStart,
  ShaderEnd,
  BlendStart,
  BlendEnd,
  Ring,
  RingSegment,
  NineSlice,
  Path,
  GaussianShadow,
  Custom,
  TransformStart,
  TransformEnd
};

// One subpath of a path command: where its points start in the command's
// arena array, how many, and whether the last joins the first.
struct PathSpan {
  size_t offset;
  size_t count;
  bool closed;
};

// Render primitive struct with union for different primitive data
struct RenderPrimitive {
  // A per-widget custom-draw callback. Receives the widget's final on-screen
  // rect and draws with the raw afterhours::draw_* primitives. Owned by the
  // widget's HasOnDraw component (below); a Custom command holds a pointer to
  // it so RenderPrimitive stays trivially destructible for the arena.
  using CustomDrawFn = std::function<void(RectangleType)>;

  struct DrawContext {
    // The space to draw in. Without a matrix that's screen pixels, and a
    // design-unit widget doesn't get design units back, because then the
    // painter and the pointer would be looking at different boxes. With
    // one it's layout space, and the callback already runs under the
    // transform, so a 10px square in a 2x panel paints 20px without the
    // callback knowing anything about it; screen_rect() is there for the
    // painter that does need the screen box.
    RectangleType rect;
    float scale = 1.f; // Adaptive ui_scale, 1 otherwise
    // Screen pixels per design unit for this widget, so a painter's own
    // insets can stay in the units the box was written in. This is the
    // design stage's scale, before any transform below.
    float design_scale = 1.f;
    // Layout to screen, for the callback that does need to know: one
    // placing something in screen space, or handing a point back to game
    // code. Identity when nothing transformed the widget.
    Transform2D transform{};
    [[nodiscard]] Vector2Type to_screen(Vector2Type p) const {
      return transform.map(p);
    }
    [[nodiscard]] RectangleType screen_rect() const {
      return transform.bounds(rect);
    }
  };
  using CustomDrawContextFn = std::function<void(const DrawContext &)>;

  struct DrawCallback {
    CustomDrawContextFn fn;
    DrawCallback() = default;
    DrawCallback(std::nullptr_t) : fn(nullptr) {}
    template <typename F>
      requires std::invocable<F &, const DrawContext &>
    DrawCallback(F f) : fn(std::move(f)) {}
    template <typename F>
      requires(!std::invocable<F &, const DrawContext &> &&
               std::invocable<F &, RectangleType>)
    DrawCallback(F f)
        : fn([f = std::move(f)](const DrawContext &d) mutable { f(d.rect); }) {}
    explicit operator bool() const { return static_cast<bool>(fn); }
    void operator()(const DrawContext &d) const { fn(d); }
    void operator()(RectangleType r) const { fn(DrawContext{r, 1.f}); }
  };

  RenderPrimitiveType type;
  int layer = 0;
  EntityID entity_id = -1; // For debugging

  // Union of all primitive data types
  union PrimitiveData {
    struct {
      Vector2Type start, end;
      float thickness;
      Color color;
    } line;

    struct {
      RectangleType rect;
      Color fill_color;
      float roundness;
      int segments;
      std::bitset<4> corners;
      CornerShape corner_shape;
      bool custom_corners;
      float rotation; // Rotation in degrees (clockwise, around center)
      float rot_center_x;
      float rot_center_y;
    } rectangle;

    struct {
      RectangleType rect;
      Color color;
      float roundness;
      int segments;
      std::bitset<4> corners;
      BorderEdge edge;
      CornerShape corner_shape;
      bool custom_corners;
      float thickness; // Line thickness for outline (0 = default thin line)
      // An on/off pattern in arena memory; null is solid. Eight floats
      // inline would grow the union past the text arm, so every rectangle in
      // the frame would pay for a decoration almost none of them have.
      const float *dash;
      size_t dash_count;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } outline;

    struct {
      RectangleType rect;
      // Stops between the ends, in arena memory; empty for a two-stop fill.
      const GradientStop *inner_stops;
      size_t inner_stop_count;
      Color from;
      Color to;
      float roundness;
      int segments;
      std::bitset<4> corners;
      CornerShape corner_shape;
      bool custom_corners;
      bool horizontal;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } gradient;
    struct {
      RectangleType rect;
      const char *text; // Points into arena memory
      const char *font_name;
      float font_size;
      Color color;
      TextAlignment alignment;
      // Rotation data (for rotating text with its parent component)
      float rotation;     // Rotation angle in degrees
      float rot_center_x; // Rotation center X (component center)
      float rot_center_y; // Rotation center Y (component center)
      // Optional stroke/shadow data
      bool has_stroke;
      float stroke_thickness;
      Color stroke_color;
      bool has_shadow;
      float shadow_offset_x;
      float shadow_offset_y;
      Color shadow_color;
      float letter_spacing;
      bool tabular_numbers;
      const TextEffectData *effects;
    } text;

    struct {
      RectangleType rect;
      const char *font_name;
      const TextUnitInstance *units;
      size_t count;
      float letter_spacing;
      float rotation;
      float rot_center_x;
      float rot_center_y;
      bool has_stroke;
      float stroke_thickness;
      Color stroke_color;
      bool has_shadow;
      float shadow_offset_x;
      float shadow_offset_y;
      Color shadow_color;
      const TextEffectData *effects;
    } text_units;

    struct {
      RectangleType dest_rect;
      RectangleType source_rect;
      TextureType texture;
      Color tint;
      int filter = -1; // Per-draw filter override; -1 = texture's own
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } image;

    struct {
      // A true top-left destination, unlike Image, whose callers supply a
      // bottom-right one because the origin travels with it.
      RectangleType dest_rect;
      TextureType texture;
      bool has_texture;
      Color tint;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } gaussian_shadow;

    struct {
      int x;
      int y;
      int width;
      int height;
    } scissor;

    struct {
      const RotatedClipShape *shapes;
      size_t count;
      RectangleType fallback;
    } rotated_clip;

    struct {
      graphics::ShaderType *shader;
      // The element's uniforms/progress, or null for a plain with_shader.
      // Owned by the widget's HasShader, which outlives the pass.
      const ElementShader *effect;
    } shader;

    struct {
      blend::Mode mode;
    } blend;

    struct {
      float center_x;
      float center_y;
      float inner_radius;
      float outer_radius;
      int segments;
      Color color;
    } ring;

    struct {
      float center_x;
      float center_y;
      float inner_radius;
      float outer_radius;
      float start_angle;
      float end_angle;
      int segments;
      Color color;
    } ring_segment;

    struct {
      RectangleType rect;
      TextureType texture;
      int left, top, right, bottom;
      Color tint;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } nine_slice;

    struct {
      // Flattened and already in screen space, in arena memory. A command
      // that carried curves would re-flatten them at replay and could not
      // have been rotated when it was collected.
      const Vector2Type *points;
      const PathSpan *spans;
      size_t span_count;
      const float *dash;
      size_t dash_count;
      float dash_phase;
      float width;
      Color color;
      bool filled;
    } path;

    struct {
      // Inline rather than arena-held: nine floats fit in the union the
      // text command already sets the size of.
      float m[9];
      const ClipMask *clips; // arena-held, like gradient stops
      int clip_count;
    } transform;

    struct {
      RectangleType rect;
      const CustomDrawContextFn *fn_ctx;
      const CustomDrawFn *fn;
      float scale;
      float design_scale;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } custom;

    struct {
      RectangleType rect;
      float radius;
      std::bitset<4> corners;
      int segments;
      CornerShape corner_shape;
      bool custom_corners;
      Transform2D transform;
      std::array<ClipMask, 4> masks;
      int mask_count;
    } rounded_clip;

    struct {
      RectangleType rect;
      float radius;
      std::bitset<4> corners;
      int segments;
      CornerShape corner_shape;
      bool custom_corners;
      Transform2D transform;
      std::array<ClipMask, 4> masks;
      int mask_count;
      ::afterhours::BackdropBlur material;
      float opacity;
    } backdrop_blur;

    struct {
      detail::CapturedSubtree data;
      const Vector2Type *points;
      size_t count;
    } captured;

    // Default constructor for union
    PrimitiveData() { std::memset(this, 0, sizeof(PrimitiveData)); }
  } data;

  RenderPrimitive()
      : type(RenderPrimitiveType::Rectangle), layer(0), entity_id(-1), data() {}

private:
  // Helper constructor for factory methods
  RenderPrimitive(RenderPrimitiveType t, int l, EntityID eid)
      : type(t), layer(l), entity_id(eid), data() {}

public:
  static RenderPrimitive line(Vector2Type start, Vector2Type end,
                              float thickness, Color color, int layer,
                              EntityID entity_id) {
    RenderPrimitive p(RenderPrimitiveType::Line, layer, entity_id);
    p.data.line = {start, end, thickness, color};
    return p;
  }

  // Factory methods for cleaner construction
  static RenderPrimitive rectangle(const RectangleType &rect, Color fill,
                                   int layer, EntityID entity_id = -1,
                                   float rotation = 0.0f,
                                   float rot_center_x = 0.f,
                                   float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::Rectangle, layer, entity_id);
    cmd.data.rectangle.rect = rect;
    cmd.data.rectangle.fill_color = fill;
    cmd.data.rectangle.roundness = 0.0f;
    cmd.data.rectangle.segments = 0;
    cmd.data.rectangle.corners.reset();
    cmd.data.rectangle.rotation = rotation;
    cmd.data.rectangle.rot_center_x = rot_center_x;
    cmd.data.rectangle.rot_center_y = rot_center_y;
    return cmd;
  }

  static RenderPrimitive
  rounded_rectangle(const RectangleType &rect, Color fill, float roundness,
                    int segments, const std::bitset<4> &corners, int layer,
                    EntityID entity_id = -1, float rotation = 0.0f,
                    float rot_center_x = 0.f, float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::RoundedRectangle, layer,
                        entity_id);
    cmd.data.rectangle.rect = rect;
    cmd.data.rectangle.fill_color = fill;
    cmd.data.rectangle.roundness = roundness;
    cmd.data.rectangle.segments = segments;
    cmd.data.rectangle.corners = corners;
    cmd.data.rectangle.rotation = rotation;
    cmd.data.rectangle.rot_center_x = rot_center_x;
    cmd.data.rectangle.rot_center_y = rot_center_y;
    return cmd;
  }

  static RenderPrimitive rectangle_outline(const RectangleType &rect,
                                           Color color, int layer,
                                           EntityID entity_id = -1,
                                           float thickness = 0.0f,
                                           float rotation = 0.f,
                                           float rot_center_x = 0.f,
                                           float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::RectangleOutline, layer,
                        entity_id);
    cmd.data.outline.rect = rect;
    cmd.data.outline.color = color;
    cmd.data.outline.roundness = 0.0f;
    cmd.data.outline.segments = 0;
    cmd.data.outline.corners.reset();
    cmd.data.outline.thickness = thickness;
    cmd.data.outline.rotation = rotation;
    cmd.data.outline.rot_center_x = rot_center_x;
    cmd.data.outline.rot_center_y = rot_center_y;
    return cmd;
  }

  static RenderPrimitive
  rounded_rectangle_outline(const RectangleType &rect, Color color,
                            float roundness, int segments,
                            const std::bitset<4> &corners, int layer,
                            EntityID entity_id = -1, float thickness = 0.0f,
                            float rotation = 0.f, float rot_center_x = 0.f,
                            float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::RoundedRectangleOutline, layer,
                        entity_id);
    cmd.data.outline.rect = rect;
    cmd.data.outline.color = color;
    cmd.data.outline.roundness = roundness;
    cmd.data.outline.segments = segments;
    cmd.data.outline.corners = corners;
    cmd.data.outline.thickness = thickness;
    cmd.data.outline.rotation = rotation;
    cmd.data.outline.rot_center_x = rot_center_x;
    cmd.data.outline.rot_center_y = rot_center_y;
    return cmd;
  }

  // `inner_stops` must outlive the render pass; the command buffer copies
  // them into its arena, the way it already does for text units.
  static RenderPrimitive gradient_rectangle(
      const RectangleType &rect, Color from, Color to, bool horizontal,
      int layer, EntityID entity_id = -1, float rotation = 0.0f,
      float rot_center_x = 0.0f, float rot_center_y = 0.0f,
      float roundness = 0.0f, int segments = 8,
      const std::bitset<4> &corners = std::bitset<4>().reset(),
      const GradientStop *inner_stops = nullptr, size_t inner_stop_count = 0) {
    RenderPrimitive cmd(RenderPrimitiveType::GradientRectangle, layer,
                        entity_id);
    cmd.data.gradient.rect = rect;
    cmd.data.gradient.inner_stops = inner_stops;
    cmd.data.gradient.inner_stop_count = inner_stops ? inner_stop_count : 0;
    cmd.data.gradient.from = from;
    cmd.data.gradient.to = to;
    cmd.data.gradient.roundness = roundness;
    cmd.data.gradient.segments = segments;
    cmd.data.gradient.corners = corners;
    cmd.data.gradient.horizontal = horizontal;
    cmd.data.gradient.rotation = rotation;
    cmd.data.gradient.rot_center_x = rot_center_x;
    cmd.data.gradient.rot_center_y = rot_center_y;
    return cmd;
  }
  static RenderPrimitive image(const RectangleType &dest_rect,
                               const RectangleType &source_rect,
                               TextureType texture, Color tint, int layer,
                               EntityID entity_id = -1, int filter = -1,
                               float rotation = 0.f, float rot_center_x = 0.f,
                               float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::Image, layer, entity_id);
    cmd.data.image.dest_rect = dest_rect;
    cmd.data.image.source_rect = source_rect;
    cmd.data.image.texture = texture;
    cmd.data.image.tint = tint;
    cmd.data.image.filter = filter;
    cmd.data.image.rotation = rotation;
    cmd.data.image.rot_center_x = rot_center_x;
    cmd.data.image.rot_center_y = rot_center_y;
    return cmd;
  }

  static RenderPrimitive scissor_start(int x, int y, int width, int height,
                                       int layer, EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::ScissorStart, layer, entity_id);
    cmd.data.scissor.x = x;
    cmd.data.scissor.y = y;
    cmd.data.scissor.width = width;
    cmd.data.scissor.height = height;
    return cmd;
  }

  static RenderPrimitive scissor_end(int layer, EntityID entity_id = -1) {
    return RenderPrimitive(RenderPrimitiveType::ScissorEnd, layer, entity_id);
  }

  static RenderPrimitive rounded_clip_start(RoundedClipShape shape, int layer,
                                            EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::RoundedClipStart, layer, entity_id);
    cmd.data.rounded_clip.rect = shape.rect;
    cmd.data.rounded_clip.radius = shape.radius;
    cmd.data.rounded_clip.corners = shape.corners;
    cmd.data.rounded_clip.segments = shape.segments;
    cmd.data.rounded_clip.custom_corners = shape.corner_shape.has_value();
    if (shape.corner_shape)
      cmd.data.rounded_clip.corner_shape = *shape.corner_shape;
    cmd.data.rounded_clip.transform = shape.transform;
    cmd.data.rounded_clip.masks = shape.masks;
    cmd.data.rounded_clip.mask_count = shape.mask_count;
    return cmd;
  }

  static RenderPrimitive rounded_clip_end(int layer, EntityID entity_id = -1) {
    return RenderPrimitive(RenderPrimitiveType::RoundedClipEnd, layer, entity_id);
  }

  static RenderPrimitive backdrop_blur(RoundedClipShape shape,
                                       ::afterhours::BackdropBlur material,
                                       float opacity, int layer,
                                       EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::BackdropBlur, layer, entity_id);
    cmd.data.backdrop_blur.rect = shape.rect;
    cmd.data.backdrop_blur.radius = shape.radius;
    cmd.data.backdrop_blur.corners = shape.corners;
    cmd.data.backdrop_blur.segments = shape.segments;
    cmd.data.backdrop_blur.custom_corners = shape.corner_shape.has_value();
    if (shape.corner_shape)
      cmd.data.backdrop_blur.corner_shape = *shape.corner_shape;
    cmd.data.backdrop_blur.transform = shape.transform;
    cmd.data.backdrop_blur.masks = shape.masks;
    cmd.data.backdrop_blur.mask_count = shape.mask_count;
    cmd.data.backdrop_blur.material = material;
    cmd.data.backdrop_blur.opacity = opacity;
    return cmd;
  }
  static RenderPrimitive rotated_clip_start(const RotatedClipShape *shapes,
                                            size_t count,
                                            RectangleType fallback, int layer,
                                            EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::RotatedClipStart, layer,
                        entity_id);
    cmd.data.rotated_clip = {shapes, count, fallback};
    return cmd;
  }
  static RenderPrimitive rotated_clip_end(int layer,
                                          EntityID entity_id = -1) {
    return RenderPrimitive(RenderPrimitiveType::RotatedClipEnd, layer,
                           entity_id);
  }

  static RenderPrimitive shader_start(graphics::ShaderType *shader, int layer,
                                      EntityID entity_id = -1,
                                      const ElementShader *effect = nullptr) {
    RenderPrimitive cmd(RenderPrimitiveType::ShaderStart, layer, entity_id);
    cmd.data.shader.shader = shader;
    cmd.data.shader.effect = effect;
    return cmd;
  }

  static RenderPrimitive shader_end(int layer, EntityID entity_id = -1) {
    return RenderPrimitive(RenderPrimitiveType::ShaderEnd, layer, entity_id);
  }

  static RenderPrimitive blend_start(blend::Mode mode, int layer,
                                     EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::BlendStart, layer, entity_id);
    cmd.data.blend.mode = mode;
    return cmd;
  }

  static RenderPrimitive blend_end(int layer, EntityID entity_id = -1) {
    return RenderPrimitive(RenderPrimitiveType::BlendEnd, layer, entity_id);
  }

  // Everything until the matching end draws in layout coordinates under
  // this matrix. The pair carries the entity's layer, so the stable
  // layer sort can't move another widget's draws inside it.
  static RenderPrimitive transform_start(const Transform2D &t, int layer,
                                         EntityID entity_id = -1,
                                         const ClipMask *clips = nullptr,
                                         int clip_count = 0) {
    RenderPrimitive cmd(RenderPrimitiveType::TransformStart, layer, entity_id);
    for (int i = 0; i < 9; ++i)
      cmd.data.transform.m[i] = t.m[i];
    cmd.data.transform.clips = clips;
    cmd.data.transform.clip_count = clip_count;
    return cmd;
  }
  static RenderPrimitive transform_end(int layer, EntityID entity_id = -1) {
    return RenderPrimitive(RenderPrimitiveType::TransformEnd, layer, entity_id);
  }

  static RenderPrimitive ring(float center_x, float center_y,
                              float inner_radius, float outer_radius,
                              int segments, Color color, int layer,
                              EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::Ring, layer, entity_id);
    cmd.data.ring.center_x = center_x;
    cmd.data.ring.center_y = center_y;
    cmd.data.ring.inner_radius = inner_radius;
    cmd.data.ring.outer_radius = outer_radius;
    cmd.data.ring.segments = segments;
    cmd.data.ring.color = color;
    return cmd;
  }

  static RenderPrimitive ring_segment(float center_x, float center_y,
                                      float inner_radius, float outer_radius,
                                      float start_angle, float end_angle,
                                      int segments, Color color, int layer,
                                      EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::RingSegment, layer, entity_id);
    cmd.data.ring_segment.center_x = center_x;
    cmd.data.ring_segment.center_y = center_y;
    cmd.data.ring_segment.inner_radius = inner_radius;
    cmd.data.ring_segment.outer_radius = outer_radius;
    cmd.data.ring_segment.start_angle = start_angle;
    cmd.data.ring_segment.end_angle = end_angle;
    cmd.data.ring_segment.segments = segments;
    cmd.data.ring_segment.color = color;
    return cmd;
  }

  static RenderPrimitive nine_slice(const RectangleType &rect,
                                    TextureType texture, int left, int top,
                                    int right, int bottom, Color tint,
                                    int layer, EntityID entity_id = -1,
                                    float rotation = 0.f,
                                    float rot_center_x = 0.f,
                                    float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::NineSlice, layer, entity_id);
    cmd.data.nine_slice.rect = rect;
    cmd.data.nine_slice.texture = texture;
    cmd.data.nine_slice.left = left;
    cmd.data.nine_slice.top = top;
    cmd.data.nine_slice.right = right;
    cmd.data.nine_slice.bottom = bottom;
    cmd.data.nine_slice.tint = tint;
    cmd.data.nine_slice.rotation = rotation;
    cmd.data.nine_slice.rot_center_x = rot_center_x;
    cmd.data.nine_slice.rot_center_y = rot_center_y;
    return cmd;
  }

  static RenderPrimitive custom(const RectangleType &rect,
                                const CustomDrawFn *fn, int layer,
                                EntityID entity_id = -1,
                                float rotation = 0.f,
                                float rot_center_x = 0.f,
                                float rot_center_y = 0.f) {
    RenderPrimitive cmd(RenderPrimitiveType::Custom, layer, entity_id);
    cmd.data.custom.rect = rect;
    cmd.data.custom.fn_ctx = nullptr;
    cmd.data.custom.fn = fn;
    cmd.data.custom.scale = 1.f;
    cmd.data.custom.design_scale = 1.f;
    cmd.data.custom.rotation = rotation;
    cmd.data.custom.rot_center_x = rot_center_x;
    cmd.data.custom.rot_center_y = rot_center_y;
    return cmd;
  }

  static RenderPrimitive custom(const RectangleType &rect,
                                const CustomDrawContextFn *fn, float scale,
                                int layer, EntityID entity_id = -1,
                                float rotation = 0.f,
                                float rot_center_x = 0.f,
                                float rot_center_y = 0.f,
                                float design_scale = 1.f) {
    RenderPrimitive cmd(RenderPrimitiveType::Custom, layer, entity_id);
    cmd.data.custom.rect = rect;
    cmd.data.custom.fn_ctx = fn;
    cmd.data.custom.fn = nullptr;
    cmd.data.custom.scale = scale;
    cmd.data.custom.design_scale = design_scale;
    cmd.data.custom.rotation = rotation;
    cmd.data.custom.rot_center_x = rot_center_x;
    cmd.data.custom.rot_center_y = rot_center_y;
    return cmd;
  }
};

// Static assertion to ensure RenderPrimitive is trivially destructible for
// ArenaVector
static_assert(std::is_trivially_destructible_v<RenderPrimitive>,
              "RenderPrimitive must be trivially destructible for ArenaVector");

// Per-widget custom-draw callbacks, invoked during the render pass with the
// widget's final on-screen rect. `bg` draws behind the widget's own fill; `fg`
// on top of all its primitives. Lets callers draw visuals imm can't express
// (gradients, feeds, brackets) inline, without a debug-name rect lookup or
// separate BG/FG render systems. Set via ComponentConfig::with_on_draw_bg/fg.
struct HasOnDraw : BaseComponent {
  RenderPrimitive::DrawCallback bg;
  RenderPrimitive::DrawCallback fg;
  // Drawn after the widget's whole subtree, unlike fg (own primitives only).
  RenderPrimitive::CustomDrawFn over;
};

// The ends stay inline and only the stops between them live in a vector,
// so the two-stop fill every existing caller asks for still allocates
// nothing and `from`/`to` keep meaning what they always did. Interior
// stops arrive normalized (see normalized_gradient_stops), a hard edge at
// an end included.
struct GradientFill {
  Color from{0, 0, 0, 255};
  Color to{0, 0, 0, 255};
  bool horizontal = true;
  std::vector<GradientStop> inner_stops;

  std::vector<GradientStop> stops() const {
    std::vector<GradientStop> out;
    out.reserve(inner_stops.size() + 2);
    out.push_back(GradientStop{0.f, from});
    out.insert(out.end(), inner_stops.begin(), inner_stops.end());
    out.push_back(GradientStop{1.f, to});
    return out;
  }
  bool any_visible_stop() const {
    return from.a > 0 || to.a > 0 ||
           std::any_of(inner_stops.begin(), inner_stops.end(),
                       [](const GradientStop &s) { return s.color.a > 0; });
  }
};
struct LineStroke {
  Vector2Type from{0.f, 0.5f};
  Vector2Type to{1.f, 0.5f};
  Color color{255, 255, 255, 255};
  float thickness = 1.f;
};

struct HasGradient : BaseComponent, GradientFill {};
// Several lines, painted in order, so a cross or a ticks row is one widget
// rather than one widget per stroke.
struct HasLine : BaseComponent {
  std::vector<LineStroke> lines;
};

// A path a widget paints, in pixels from the widget's own top-left. Pixels
// rather than the 0..1 rect space a LineStroke uses: a fillet is authored
// against a corner radius, and normalizing it would put the division back at
// the call site this exists to empty.
struct PathPaint {
  Path path;
  Color color{255, 255, 255, 255};
  bool filled = true;
  float width = 1.f; // stroke only
  DashPattern dash;  // stroke only
  float tolerance = 0.25f;
};
struct HasPath : BaseComponent {
  std::vector<PathPaint> paths;
};
using afterhours::gradient_lerp;

// The single colour auto-contrast should judge a gradient by. Text may sit
// anywhere on the fill (left-aligned text on a horizontal gradient sits on
// the `from` stop), so the hint is the worst-case stop, not the midpoint:
// light text is judged by the lightest stop and dark text by the darkest,
// and the hint is whichever stop makes the better of those two worst cases
// win. A midpoint hint reads fine at the centre and can be illegible at an
// end the text actually covers.
inline Color gradient_background_hint(const GradientFill &fill) {
  Color darkest = fill.from, lightest = fill.from;
  float worst_light = colors::contrast_ratio(colors::AUTO_TEXT_WHITE, fill.from);
  float worst_dark = colors::contrast_ratio(colors::AUTO_TEXT_BLACK, fill.from);
  const auto consider = [&](Color color) {
    worst_light =
        std::min(worst_light, colors::contrast_ratio(colors::AUTO_TEXT_WHITE, color));
    worst_dark =
        std::min(worst_dark, colors::contrast_ratio(colors::AUTO_TEXT_BLACK, color));
    if (colors::luminance(color) < colors::luminance(darkest))
      darkest = color;
    if (colors::luminance(color) >= colors::luminance(lightest))
      lightest = color;
  };
  consider(fill.to);
  for (const auto &stop : fill.inner_stops)
    consider(stop.color);
  return worst_light >= worst_dark ? darkest : lightest;
}
inline Color gradient_background_hint(Color from, Color to) {
  return gradient_background_hint(GradientFill{from, to});
}

inline Vector2Type line_point(const RectangleType &rect, Vector2Type normalized) {
  return Vector2Type{rect.x + normalized.x * rect.width,
                     rect.y + normalized.y * rect.height};
}

// Render command buffer using arena allocation for zero-allocation rendering
class RenderCommandBuffer {
private:
  ArenaVector<RenderPrimitive> commands_;
  Arena *arena_;

  // Null when nothing needs a raster, and also when the arena is out of
  // room; the caller tells those apart by asking the effects.
  const TextEffectData *store_effects(const TextEffects &effects) {
    if (!effects.needs_raster())
      return nullptr;
    TextEffectData *out = arena_->create<TextEffectData>();
    if (out)
      *out = detail::pack_text_effects(effects);
    return out;
  }

  void log_arena_exhausted(const char *what, size_t bytes) {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true, std::memory_order_relaxed))
      log_error("render arena exhausted allocating {} ({} bytes); skipping "
                "that command",
                what, bytes);
  }

public:
  explicit RenderCommandBuffer(Arena &arena, size_t initial_capacity = 512)
      : commands_(arena, initial_capacity), arena_(&arena) {}

  void add_line(Vector2Type start, Vector2Type end, float thickness,
                Color color, int layer, EntityID entity_id) {
    commands_.push_back(RenderPrimitive::line(start, end, thickness, color,
                                               layer, entity_id));
  }

  // A path as one command, so it keeps its place in the order and the
  // scissor the collector opened around its widget -- the two things a fill
  // in an on_draw_fg lambda does not get.
  void add_path(const FlatPath &flat, bool filled, float width, Color color,
                const DashPattern &dash, int layer, EntityID entity_id) {
    size_t total = 0;
    for (const FlatSubpath &sub : flat.subpaths)
      total += sub.points.size();
    if (total == 0 || flat.subpaths.empty())
      return;
    Vector2Type *points =
        arena_->create_array_uninitialized<Vector2Type>(total);
    PathSpan *spans =
        arena_->create_array_uninitialized<PathSpan>(flat.subpaths.size());
    float *pattern = nullptr;
    if (!dash.on_off.empty())
      pattern = arena_->create_array_uninitialized<float>(dash.on_off.size());
    if (!points || !spans || (!dash.on_off.empty() && !pattern)) {
      log_arena_exhausted("path", total * sizeof(Vector2Type));
      return;
    }
    size_t at = 0;
    for (size_t i = 0; i < flat.subpaths.size(); ++i) {
      const FlatSubpath &sub = flat.subpaths[i];
      spans[i] = PathSpan{at, sub.points.size(), sub.closed};
      std::copy(sub.points.begin(), sub.points.end(), points + at);
      at += sub.points.size();
    }
    if (pattern)
      std::copy(dash.on_off.begin(), dash.on_off.end(), pattern);
    auto &cmd = commands_.emplace_back();
    cmd.type = RenderPrimitiveType::Path;
    cmd.layer = layer;
    cmd.entity_id = entity_id;
    cmd.data.path.points = points;
    cmd.data.path.spans = spans;
    cmd.data.path.span_count = flat.subpaths.size();
    cmd.data.path.dash = pattern;
    cmd.data.path.dash_count = dash.on_off.size();
    cmd.data.path.dash_phase = dash.phase;
    cmd.data.path.width = width;
    cmd.data.path.color = color;
    cmd.data.path.filled = filled;
  }

  // Add a filled rectangle
  void add_rectangle(const RectangleType &rect, Color fill, int layer,
                     EntityID entity_id = -1, float rotation = 0.0f,
                     float rot_center_x = 0.f, float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::rectangle(
        rect, fill, layer, entity_id, rotation, rot_center_x, rot_center_y));
  }

  void add_gradient_rectangle(
      const RectangleType &rect, Color from, Color to, bool horizontal,
      int layer, EntityID entity_id = -1, float rotation = 0.0f,
      float rot_center_x = 0.0f, float rot_center_y = 0.0f,
      float roundness = 0.0f, int segments = 8,
      const std::bitset<4> &corners = std::bitset<4>().reset(),
      std::span<const GradientStop> inner_stops = {},
      const CornerShape *shape = nullptr) {
    GradientStop *copy = nullptr;
    if (!inner_stops.empty()) {
      copy = arena_->create_array_uninitialized<GradientStop>(
          inner_stops.size());
      if (!copy) {
        log_arena_exhausted("gradient stops",
                            inner_stops.size() * sizeof(GradientStop));
        return;
      }
      std::copy(inner_stops.begin(), inner_stops.end(), copy);
    }
    auto command = RenderPrimitive::gradient_rectangle(
        rect, from, to, horizontal, layer, entity_id, rotation, rot_center_x,
        rot_center_y, roundness, segments, corners, copy, inner_stops.size());
    if (shape) {
      command.data.gradient.corner_shape = *shape;
      command.data.gradient.custom_corners = true;
    }
    commands_.push_back(command);
  }

  // Add a rounded rectangle
  void add_rounded_rectangle(const RectangleType &rect, Color fill,
                             float roundness, int segments,
                             const std::bitset<4> &corners, int layer,
                             EntityID entity_id = -1, float rotation = 0.0f,
                             float rot_center_x = 0.f,
                             float rot_center_y = 0.f,
                             const CornerShape *shape = nullptr) {
    auto command = RenderPrimitive::rounded_rectangle(
        rect, fill, roundness, segments, corners, layer, entity_id, rotation,
        rot_center_x, rot_center_y);
    if (shape) {
      command.data.rectangle.corner_shape = *shape;
      command.data.rectangle.custom_corners = true;
    }
    commands_.push_back(command);
  }

  void add_border(RectangleType rect, Color color, float roundness, int segments,
                  std::bitset<4> corners, float thickness, int layer, EntityID id, BorderEdge edge = BorderEdge::All,
                  float rotation = 0.f, float rot_center_x = 0.f,
                  float rot_center_y = 0.f,
                  std::span<const float> dash = {},
                  const CornerShape *shape = nullptr) {
    float *copy = nullptr;
    if (!dash.empty()) {
      copy = arena_->create_array_uninitialized<float>(dash.size());
      if (!copy) {
        log_arena_exhausted("border dash", dash.size() * sizeof(float));
        return;
      }
      std::copy(dash.begin(), dash.end(), copy);
    }
    auto command = RenderPrimitive::rounded_rectangle_outline(
        rect, color, roundness, segments, corners, layer, id, thickness,
        rotation, rot_center_x, rot_center_y);
    command.type = RenderPrimitiveType::Border;
    command.data.outline.edge = edge;
    command.data.outline.dash = copy;
    command.data.outline.dash_count = dash.size();
    if (shape) {
      command.data.outline.corner_shape = *shape;
      command.data.outline.custom_corners = true;
    }
    commands_.push_back(command);
  }

  // Add rectangle outline
  void add_rectangle_outline(const RectangleType &rect, Color color, int layer,
                             EntityID entity_id = -1, float thickness = 0.0f,
                             float rotation = 0.f, float rot_center_x = 0.f,
                             float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::rectangle_outline(
        rect, color, layer, entity_id, thickness, rotation, rot_center_x,
        rot_center_y));
  }

  // Add rounded rectangle outline
  void add_rounded_rectangle_outline(const RectangleType &rect, Color color,
                                     float roundness, int segments,
                                     const std::bitset<4> &corners, int layer,
                                     EntityID entity_id = -1,
                                     float thickness = 0.0f, float rotation = 0.f,
                                     float rot_center_x = 0.f,
                                     float rot_center_y = 0.f,
                                     const CornerShape *shape = nullptr) {
    auto command = RenderPrimitive::rounded_rectangle_outline(
        rect, color, roundness, segments, corners, layer, entity_id,
        thickness, rotation, rot_center_x, rot_center_y);
    if (shape) {
      command.data.outline.corner_shape = *shape;
      command.data.outline.custom_corners = true;
    }
    commands_.push_back(command);
  }

  // Add text with optional stroke and shadow
  void add_text(const RectangleType &rect, const std::string &text,
                const std::string &font_name, float font_size, Color color,
                TextAlignment alignment, int layer, EntityID entity_id = -1,
                const std::optional<TextStroke> &stroke = std::nullopt,
                const std::optional<TextShadow> &shadow = std::nullopt,
                float rotation = 0.0f, float rot_center_x = 0.0f,
                float rot_center_y = 0.0f, float letter_spacing = 0.0f,
                TextEffects effects = {}, bool tabular_numbers = false) {
    if (!effects.shadow.has_value())
      effects.shadow = shadow;
    // Copy strings to arena for stable pointers
    char *text_copy = arena_->create_array_uninitialized<char>(text.size() + 1);
    if (!text_copy) {
      log_arena_exhausted("text", text.size() + 1);
      return;
    }
    std::copy(text.begin(), text.end(), text_copy);
    text_copy[text.size()] = '\0';

    char *font_copy =
        arena_->create_array_uninitialized<char>(font_name.size() + 1);
    if (!font_copy) {
      log_arena_exhausted("font name", font_name.size() + 1);
      return;
    }
    std::copy(font_name.begin(), font_name.end(), font_copy);
    font_copy[font_name.size()] = '\0';

    auto &cmd = commands_.emplace_back();
    cmd.type = RenderPrimitiveType::Text;
    cmd.layer = layer;
    cmd.entity_id = entity_id;
    cmd.data.text.rect = rect;
    cmd.data.text.text = text_copy;
    cmd.data.text.font_name = font_copy;
    cmd.data.text.font_size = font_size;
    cmd.data.text.color = color;
    cmd.data.text.alignment = alignment;
    cmd.data.text.rotation = rotation;
    cmd.data.text.rot_center_x = rot_center_x;
    cmd.data.text.rot_center_y = rot_center_y;

    // Stroke data
    cmd.data.text.has_stroke = stroke.has_value() && stroke->has_stroke();
    if (cmd.data.text.has_stroke) {
      cmd.data.text.stroke_thickness = stroke->thickness;
      cmd.data.text.stroke_color = stroke->color;
    }

    cmd.data.text.has_shadow = effects.has_shadow();
    if (cmd.data.text.has_shadow) {
      cmd.data.text.shadow_offset_x = effects.shadow->offset_x;
      cmd.data.text.shadow_offset_y = effects.shadow->offset_y;
      cmd.data.text.shadow_color = effects.shadow->color;
    }
    cmd.data.text.letter_spacing = letter_spacing;
    cmd.data.text.tabular_numbers = tabular_numbers;
    cmd.data.text.effects = store_effects(effects);
  }

  void add_text_units(const RectangleType &rect, const TextUnitInstance *units, size_t count,
                      const std::string &font_name, int layer, EntityID entity_id = -1,
                      const std::optional<TextStroke> &stroke = std::nullopt,
                      const std::optional<TextShadow> &shadow = std::nullopt,
                      float rotation = 0.0f, float rot_center_x = 0.0f,
                      float rot_center_y = 0.0f, float letter_spacing = 0.0f,
                      TextEffects effects = {}) {
    if (!effects.shadow.has_value())
      effects.shadow = shadow;
    TextUnitInstance *copy = arena_->create_array_uninitialized<TextUnitInstance>(count);
    if (count > 0 && !copy) {
      log_arena_exhausted("text units", count * sizeof(TextUnitInstance));
      return;
    }
    if (copy)
      std::copy(units, units + count, copy);
    char *font_copy = arena_->create_array_uninitialized<char>(font_name.size() + 1);
    if (!font_copy) {
      log_arena_exhausted("font name", font_name.size() + 1);
      return;
    }
    std::copy(font_name.begin(), font_name.end(), font_copy);
    font_copy[font_name.size()] = '\0';
    auto &cmd = commands_.emplace_back();
    cmd.type = RenderPrimitiveType::TextUnits;
    cmd.layer = layer;
    cmd.entity_id = entity_id;
    cmd.data.text_units.rect = rect;
    cmd.data.text_units.font_name = font_copy;
    cmd.data.text_units.units = copy;
    cmd.data.text_units.count = count;
    cmd.data.text_units.letter_spacing = letter_spacing;
    cmd.data.text_units.rotation = rotation;
    cmd.data.text_units.rot_center_x = rot_center_x;
    cmd.data.text_units.rot_center_y = rot_center_y;
    cmd.data.text_units.has_stroke = stroke.has_value() && stroke->has_stroke();
    if (cmd.data.text_units.has_stroke) {
      cmd.data.text_units.stroke_thickness = stroke->thickness;
      cmd.data.text_units.stroke_color = stroke->color;
    }
    cmd.data.text_units.has_shadow = effects.has_shadow();
    if (cmd.data.text_units.has_shadow) {
      cmd.data.text_units.shadow_offset_x = effects.shadow->offset_x;
      cmd.data.text_units.shadow_offset_y = effects.shadow->offset_y;
      cmd.data.text_units.shadow_color = effects.shadow->color;
    }
    cmd.data.text_units.effects = store_effects(effects);
  }

  // Add image
  void add_image(const RectangleType &dest_rect,
                 const RectangleType &source_rect, TextureType texture,
                 Color tint, int layer, EntityID entity_id = -1,
                 int filter = -1, float rotation = 0.f,
                 float rot_center_x = 0.f, float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::image(dest_rect, source_rect, texture,
                                               tint, layer, entity_id, filter,
                                               rotation, rot_center_x,
                                               rot_center_y));
  }

  void add_gaussian_shadow(const shadow_raster::Raster &raster,
                           RectangleType dest, Color tint, int layer,
                           EntityID entity_id, float rotation = 0.f,
                           float rot_center_x = 0.f,
                           float rot_center_y = 0.f) {
    auto &cmd = commands_.emplace_back();
    cmd.type = RenderPrimitiveType::GaussianShadow;
    cmd.layer = layer;
    cmd.entity_id = entity_id;
    cmd.data.gaussian_shadow.dest_rect = dest;
    cmd.data.gaussian_shadow.texture = raster.texture;
    cmd.data.gaussian_shadow.has_texture = raster.has_texture;
    cmd.data.gaussian_shadow.tint = tint;
    cmd.data.gaussian_shadow.rotation = rotation;
    cmd.data.gaussian_shadow.rot_center_x = rot_center_x;
    cmd.data.gaussian_shadow.rot_center_y = rot_center_y;
  }

  // Add a custom draw callback. `fn` must outlive the render pass (it lives on
  // the widget's HasOnDraw component). Executed in z-order at flush time.
  void add_custom(const RectangleType &rect,
                  const RenderPrimitive::CustomDrawFn *fn, int layer,
                  EntityID entity_id = -1, float rotation = 0.f,
                  float rot_center_x = 0.f, float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::custom(
        rect, fn, layer, entity_id, rotation, rot_center_x, rot_center_y));
  }

  void add_custom(const RectangleType &rect,
                  const RenderPrimitive::CustomDrawContextFn *fn, float scale,
                  int layer, EntityID entity_id = -1, float rotation = 0.f,
                  float rot_center_x = 0.f, float rot_center_y = 0.f,
                  float design_scale = 1.f) {
    commands_.push_back(RenderPrimitive::custom(
        rect, fn, scale, layer, entity_id, rotation, rot_center_x,
        rot_center_y, design_scale));
  }

  // Add scissor start
  void add_scissor_start(int x, int y, int width, int height, int layer,
                         EntityID entity_id = -1) {
    commands_.push_back(
        RenderPrimitive::scissor_start(x, y, width, height, layer, entity_id));
  }

  // Add scissor end
  void add_scissor_end(int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::scissor_end(layer, entity_id));
  }

  void add_rounded_clip_start(RoundedClipShape shape, int layer,
                              EntityID entity_id = -1) {
    commands_.push_back(
        RenderPrimitive::rounded_clip_start(shape, layer, entity_id));
  }
  void add_rounded_clip_end(int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::rounded_clip_end(layer, entity_id));
  }
  void add_backdrop_blur(RoundedClipShape shape, ::afterhours::BackdropBlur material,
                         float opacity, int layer, EntityID entity_id = -1) {
    commands_.push_back(
        RenderPrimitive::backdrop_blur(shape, material, opacity, layer, entity_id));
  }
  void add_rotated_clip_start(std::span<const RotatedClipShape> shapes,
                              RectangleType fallback, int layer,
                              EntityID entity_id = -1) {
    RotatedClipShape *copy =
        arena_->create_array_uninitialized<RotatedClipShape>(shapes.size());
    if (!copy) {
      log_arena_exhausted("rotated clip shapes",
                          shapes.size() * sizeof(RotatedClipShape));
      add_scissor_start(static_cast<int>(fallback.x),
                        static_cast<int>(fallback.y),
                        static_cast<int>(fallback.width),
                        static_cast<int>(fallback.height), layer, entity_id);
      return;
    }
    std::copy(shapes.begin(), shapes.end(), copy);
    commands_.push_back(RenderPrimitive::rotated_clip_start(
        copy, shapes.size(), fallback, layer, entity_id));
  }
  void add_rotated_clip_end(int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::rotated_clip_end(layer, entity_id));
  }
  void add_captured_start(detail::CapturedSubtree data,
                          std::span<const Vector2Type> points, int layer,
                          EntityID entity_id = -1) {
    Vector2Type *copy = nullptr;
    if (!points.empty()) {
      copy = arena_->create_array_uninitialized<Vector2Type>(points.size());
      if (!copy) {
        log_arena_exhausted("captured subtree points",
                            points.size() * sizeof(Vector2Type));
        points = {};
      } else {
        std::copy(points.begin(), points.end(), copy);
      }
    }
    auto &cmd = commands_.emplace_back();
    cmd.type = RenderPrimitiveType::CapturedStart;
    cmd.layer = layer;
    cmd.entity_id = entity_id;
    cmd.data.captured = {data, copy, points.size()};
  }
  void add_captured_end(int layer, EntityID entity_id = -1) {
    auto &cmd = commands_.emplace_back();
    cmd.type = RenderPrimitiveType::CapturedEnd;
    cmd.layer = layer;
    cmd.entity_id = entity_id;
  }

  void add_shader_start(graphics::ShaderType *shader, int layer, EntityID entity_id = -1,
                        const ElementShader *effect = nullptr) {
    commands_.push_back(RenderPrimitive::shader_start(shader, layer, entity_id, effect));
  }

  void add_shader_end(int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::shader_end(layer, entity_id));
  }

  void add_blend_start(blend::Mode mode, int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::blend_start(mode, layer, entity_id));
  }

  void add_blend_end(int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::blend_end(layer, entity_id));
  }
  void add_transform_start(const Transform2D &t, int layer,
                           EntityID entity_id = -1,
                           std::span<const ClipMask> clips = {}) {
    ClipMask *copy = nullptr;
    if (!clips.empty()) {
      copy = arena_->create_array_uninitialized<ClipMask>(clips.size());
      if (!copy) {
        log_arena_exhausted("clip masks", clips.size() * sizeof(ClipMask));
        clips = {};
      } else {
        std::copy(clips.begin(), clips.end(), copy);
      }
    }
    commands_.push_back(RenderPrimitive::transform_start(
        t, layer, entity_id, copy, static_cast<int>(clips.size())));
  }
  void add_transform_end(int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::transform_end(layer, entity_id));
  }

  // Add ring (for circular progress background)
  void add_ring(float center_x, float center_y, float inner_radius,
                float outer_radius, int segments, Color color, int layer,
                EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::ring(center_x, center_y, inner_radius,
                                              outer_radius, segments, color,
                                              layer, entity_id));
  }

  // Add ring segment (for circular progress fill)
  void add_ring_segment(float center_x, float center_y, float inner_radius,
                        float outer_radius, float start_angle, float end_angle,
                        int segments, Color color, int layer,
                        EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::ring_segment(
        center_x, center_y, inner_radius, outer_radius, start_angle, end_angle,
        segments, color, layer, entity_id));
  }

  // Add nine-slice border
  void add_nine_slice(const RectangleType &rect, TextureType texture, int left,
                      int top, int right, int bottom, Color tint, int layer,
                      EntityID entity_id = -1, float rotation = 0.f,
                      float rot_center_x = 0.f, float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::nine_slice(
        rect, texture, left, top, right, bottom, tint, layer, entity_id,
        rotation, rot_center_x, rot_center_y));
  }

  // By layer only: a type tiebreak would move scissors off what they clip.
  // Stable, so emission order still decides within a layer. Opt-in via
  // UIStylingDefaults::sort_draws_by_layer.
  void sort() {
    for (size_t i = 1; i < commands_.size(); ++i) {
      RenderPrimitive key = commands_[i];
      size_t j = i;
      while (j > 0 && commands_[j - 1].layer > key.layer) {
        commands_[j] = commands_[j - 1];
        --j;
      }
      commands_[j] = key;
    }
  }

  [[nodiscard]] const ArenaVector<RenderPrimitive> &commands() const {
    return commands_;
  }

  [[nodiscard]] size_t size() const { return commands_.size(); }
  [[nodiscard]] bool empty() const { return commands_.empty(); }
  void clear() { commands_.clear(); }
};

template <typename Fn>
inline void with_primitive_rotation(RectangleType rect, float rotation,
                                    float rot_center_x, float rot_center_y,
                                    Fn &&fn) {
  if (rotation == 0.f) {
    fn();
    return;
  }
  const bool has_center = rot_center_x != 0.f || rot_center_y != 0.f;
  push_rotation(has_center ? rot_center_x : rect.x + rect.width * .5f,
                has_center ? rot_center_y : rect.y + rect.height * .5f,
                rotation);
  fn();
  pop_rotation();
}

// The matrix a batched text command needs, which only sokol does. Raylib
// turns text through the draw itself, so a matrix here would turn it twice;
// sokol's text ignores the rotation argument and takes the matrix, and a
// command has no ambient one the way the immediate renderer gives its
// entities. Without this a rotated label's fill, highlight and border all
// turned on sokol while its glyphs stayed flat.
template <typename Fn>
inline void with_batched_text_rotation(RectangleType rect, float rotation,
                                       float rot_center_x, float rot_center_y,
                                       Fn &&fn) {
#ifdef AFTER_HOURS_SOKOL
  with_primitive_rotation(rect, rotation, rot_center_x, rot_center_y,
                          std::forward<Fn>(fn));
#else
  (void)rect;
  (void)rotation;
  (void)rot_center_x;
  (void)rot_center_y;
  fn();
#endif
}

// The other half of the same split, for a rectangle that has to land on
// immediate text: a highlight band, an underline. Raylib text applied the
// rotation argument itself, so the rectangle needs the matrix. Sokol text
// took whatever matrix was ambient -- the entity's, in the renderer -- so
// pushing one here turns the band twice and leaves it off its glyphs, which
// is exactly what the first pixel case caught.
template <typename Fn>
inline void with_text_paint_rotation(RectangleType rect, float rotation,
                                     float rot_center_x, float rot_center_y,
                                     Fn &&fn) {
#ifdef AFTER_HOURS_USE_RAYLIB
  with_primitive_rotation(rect, rotation, rot_center_x, rot_center_y,
                          std::forward<Fn>(fn));
#else
  (void)rect;
  (void)rotation;
  (void)rot_center_x;
  (void)rot_center_y;
  fn();
#endif
}
// Why one submitted draw couldn't simply continue the one before it.
//
// Packing images into an atlas didn't move the submitted draw count on the
// screens WM measured -- Cozy Cafe stayed at 66 draws and 68 binds, Images at
// 59 and 61 -- and a count alone can't say whether that's an atlas that isn't
// working or a screen where no two neighbouring draws share their state in
// the first place. Sharing a texture doesn't merge commands separated by
// render state, and painter order is what the screen looks like, so the
// question has to be answered in paint order before anyone coalesces
// anything.
//
// A submitted draw here is the unit Stats::draws has always counted: one call
// the batched renderer makes into a backend drawing helper, with text layers
// and the rings of a thick outline counted as they are. It isn't a GPU draw.
// Raylib's rlgl batches vertices underneath these calls and sokol-gl records
// a command per primitive, sometimes several per helper, so the same frame
// costs the two backends different numbers of real draws. What this names is
// the state the UI asked for, which is the part the UI can change.
//
// Reasons combine. A label after an image usually changes the texture, the
// clip and the primitive at once, and reporting only the first of those would
// make whichever reason won the tiebreak look like the whole problem.
enum class DrawBoundaryReason : std::uint32_t {
  None = 0,
  // Nothing drew before it in this render.
  First = 1u << 0,
  // What it samples changed, including between sampling nothing and
  // sampling something. An image's filter is part of this, because a
  // per-draw filter override flushes raylib's batch either side of it.
  Texture = 1u << 1,
  Scissor = 1u << 2,
  Shader = 1u << 3,
  Blend = 1u << 4,
  // The layer changed. Layers are paint order rather than device state, so
  // this is a boundary a coalescer must respect and not one the GPU asked
  // for.
  Layer = 1u << 5,
  // Another kind of primitive, which no backend helper here can record into
  // the same submission as the previous one.
  Primitive = 1u << 6,
  Transform = 1u << 7,
  // The renderer can't see what drew. A custom callback may submit anything
  // and leave state behind it, text with a stroke, shadow or rasterised
  // effect draws through textures the command doesn't name, and an image
  // with no handle has no identity to compare. The draw after an opaque one
  // carries this too, since nothing can claim it shares state with a draw
  // nobody saw.
  Opaque = 1u << 8,
};

inline DrawBoundaryReason operator|(DrawBoundaryReason a,
                                    DrawBoundaryReason b) {
  return static_cast<DrawBoundaryReason>(static_cast<std::uint32_t>(a) |
                                         static_cast<std::uint32_t>(b));
}
inline bool has_reason(DrawBoundaryReason reasons, DrawBoundaryReason reason) {
  return (static_cast<std::uint32_t>(reasons) &
          static_cast<std::uint32_t>(reason)) != 0;
}

// One submitted draw and what separated it from the previous one. `texture`
// is the identity the renderer knows -- a backend handle and filter for an
// image, a font name for text, empty where the draw samples nothing -- rather
// than a device object, because the none backend has no device and fontstash
// puts several faces in one atlas.
struct DrawBoundary {
  size_t draw = 0;
  RenderPrimitiveType type = RenderPrimitiveType::Rectangle;
  EntityID entity_id = -1;
  int layer = 0;
  DrawBoundaryReason reasons = DrawBoundaryReason::None;
  std::string texture;
  [[nodiscard]] bool same_state() const {
    return reasons == DrawBoundaryReason::None;
  }
};

struct DrawBoundaryStats {
  // Draws that shared every tracked piece of state with the draw before
  // them. These are the only candidates a coalescer could merge without
  // moving anything in paint order, and even they need a backend that can
  // record two primitives into one submission.
  size_t same_state = 0;
  size_t first = 0;
  size_t texture = 0;
  size_t scissor = 0;
  size_t shader = 0;
  size_t blend = 0;
  size_t layer = 0;
  size_t primitive = 0;
  size_t transform = 0;
  size_t opaque = 0;
  // Consecutive textured draws sampling the same thing, whatever else
  // separated them. This is the number an atlas can move, and putting it
  // beside same_state is what tells "the atlas didn't help" apart from
  // "the atlas worked and the clip changed anyway".
  size_t same_texture_as_previous = 0;
  size_t distinct_textures = 0;
  // The longest run of draws sharing their state, counting the draw that
  // started it. A screen of isolated pairs and a screen with one long run
  // can report the same same_state and want different work.
  size_t longest_same_state_run = 0;
  // Draws that had a reason, first included. The reason counts above add up
  // to more than this, because one draw can have several.
  [[nodiscard]] size_t boundaries(size_t draws) const {
    return draws >= same_state ? draws - same_state : 0;
  }
};

// Batched renderer that executes render commands
class BatchedRenderer {
public:
  // Statistics for profiling
  struct Stats {
    size_t total_commands = 0;
    size_t rectangle_batches = 0;
    size_t text_commands = 0;
    size_t image_commands = 0;
    size_t scissor_operations = 0;
    size_t blend_operations = 0;
    size_t shader_operations = 0;
    // Draw submissions issued, texture binds implied by them, and
    // texture/RT creates drained from render_counters since the last render.
    size_t draws = 0;
    size_t binds = 0;
    size_t creates = 0;
    // Why those draws are that many. See DrawBoundaryReason.
    DrawBoundaryStats boundaries;
  };

  void render(const RenderCommandBuffer &buffer, FontManager &fonts) {
    text_effect::begin_frame();
    statistics = {}; // Reset stats
    boundary_records.clear();
    current_submission = {};
    previous_submission = {};
    seen_textures.clear();
    same_state_run = 0;
    const auto &commands = buffer.commands();
    statistics.total_commands = commands.size();

    // Members, because note_draw needs the state a submission drew under and
    // the helpers that call it don't carry it. The aliases keep this loop
    // reading the way it did.
    active_clip_.reset();
    active_blend_ = blend::current();
    active_shader_.reset();
    active_masks_.clear();
    auto &active_clip = active_clip_;
    auto &active_blend = active_blend_;
    auto &active_shader = active_shader_;
    // Every open clip detour, rounded or rotated, on one stack with the
    // scissor each suspended. The commands nest (a turned card inside a
    // rounded one), so the dispatcher has to nest the same way instead
    // of keeping a detour per kind that can disagree about restore.
    struct OpenClip {
      std::unique_ptr<RoundedClipScope> scope;
      std::unique_ptr<::afterhours::detail::RotatedClipDetour> detour;
      bool rotated = false;
      std::unique_ptr<detail::CapturedSubtreeScope> capture;
      bool captured = false;
      bool fallback = false; // rotated shapes drawn under their rectangle
      bool empty = false;    // shapes that intersect to nothing
      std::optional<std::array<int, 4>> scissor;
      [[nodiscard]] bool active() const {
        return scope != nullptr || (detour && detour->active) ||
               (capture && capture->active());
      }
    };
    std::vector<OpenClip> clips;
    size_t i = 0;
    while (i < commands.size()) {
      const auto &cmd = commands[i];
      capture::Scope attribute(cmd.entity_id, cmd.layer);
      // Shapes that intersect to nothing paint nothing, nested commands
      // included; clip starts and ends still balance the stack.
      if (std::any_of(clips.begin(), clips.end(),
                      [](const OpenClip &c) { return c.empty; }) &&
          cmd.type != RenderPrimitiveType::RoundedClipStart &&
          cmd.type != RenderPrimitiveType::RoundedClipEnd &&
          cmd.type != RenderPrimitiveType::RotatedClipStart &&
          cmd.type != RenderPrimitiveType::RotatedClipEnd &&
          cmd.type != RenderPrimitiveType::CapturedStart &&
          cmd.type != RenderPrimitiveType::CapturedEnd) {
        i++;
        continue;
      }
      note_submission(cmd);

      switch (cmd.type) {
      case RenderPrimitiveType::Border: {
        const auto &border = cmd.data.outline;
        with_primitive_rotation(
            border.rect, border.rotation, border.rot_center_x,
            border.rot_center_y, [&] {
              if (border.dash_count > 0 && border.custom_corners)
                draw_dashed_border(
                    border.rect, border.corner_shape, border.segments,
                    border.thickness, border.color,
                    std::span<const float>(border.dash, border.dash_count));
              else if (border.dash_count > 0)
                draw_dashed_border(
                    border.rect, border.roundness, border.segments,
                    border.corners, border.thickness, border.color,
                    std::span<const float>(border.dash, border.dash_count));
              else if (border.custom_corners)
                draw_uniform_border(border.rect, border.corner_shape,
                                    border.segments, border.thickness,
                                    border.color, border.edge);
              else
                draw_uniform_border(border.rect, border.roundness,
                                    border.segments, border.corners,
                                    border.thickness, border.color,
                                    border.edge);
            });
        note_draw();
        ++i;
        break;
      }
      case RenderPrimitiveType::Line:
        draw_line_ex(cmd.data.line.start, cmd.data.line.end,
                     cmd.data.line.thickness, cmd.data.line.color);
        note_draw();
        ++i;
        break;

      case RenderPrimitiveType::GradientRectangle: {
        const auto &g = cmd.data.gradient;
        const bool rotated = g.rotation != 0.f;
        if (rotated)
          push_rotation(g.rot_center_x != 0.f || g.rot_center_y != 0.f
                            ? g.rot_center_x
                            : g.rect.x + g.rect.width * .5f,
                        g.rot_center_x != 0.f || g.rot_center_y != 0.f
                            ? g.rot_center_y
                            : g.rect.y + g.rect.height * .5f,
                        g.rotation);
        if (g.inner_stop_count == 0) {
          if (g.custom_corners)
            draw_rectangle_corners_gradient(g.rect, g.corner_shape, g.segments,
                                            g.from, g.to, g.horizontal);
          else
            draw_rectangle_rounded_gradient(g.rect, g.roundness, g.segments,
                                            g.corners, g.from, g.to,
                                            g.horizontal);
        } else {
          GradientFill fill{g.from, g.to, g.horizontal};
          fill.inner_stops.assign(g.inner_stops,
                                  g.inner_stops + g.inner_stop_count);
          if (g.custom_corners)
            draw_rectangle_corners_gradient(g.rect, g.corner_shape, g.segments,
                                            fill.stops(), g.horizontal);
          else
            draw_rectangle_rounded_gradient(g.rect, g.roundness, g.segments,
                                            g.corners, fill.stops(),
                                            g.horizontal);
        }
        if (rotated)
          pop_rotation();
        note_draw();
        ++i;
        break;
      }
      case RenderPrimitiveType::Rectangle: {
        size_t batch_end = find_batch_end(commands, i);
        render_rectangle_batch(commands, i, batch_end);
        statistics.rectangle_batches++;
        i = batch_end;
        break;
      }

      case RenderPrimitiveType::RoundedRectangle: {
        size_t batch_end = find_batch_end(commands, i);
        render_rounded_rectangle_batch(commands, i, batch_end);
        statistics.rectangle_batches++;
        i = batch_end;
        break;
      }

      case RenderPrimitiveType::RectangleOutline: {
        size_t batch_end = find_batch_end(commands, i);
        render_outline_batch(commands, i, batch_end);
        i = batch_end;
        break;
      }

      case RenderPrimitiveType::RoundedRectangleOutline: {
        size_t batch_end = find_batch_end(commands, i);
        render_rounded_outline_batch(commands, i, batch_end);
        i = batch_end;
        break;
      }

      case RenderPrimitiveType::Text:
        render_text(cmd, fonts);
        statistics.text_commands++;
        i++;
        break;

      case RenderPrimitiveType::TextUnits:
        render_text_units(cmd, fonts);
        statistics.text_commands++;
        i++;
        break;

      case RenderPrimitiveType::Image:
        render_image(cmd);
        statistics.image_commands++;
        i++;
        break;

      case RenderPrimitiveType::GaussianShadow: {
        const auto &shadow = cmd.data.gaussian_shadow;
        with_primitive_rotation(
            shadow.dest_rect, shadow.rotation, shadow.rot_center_x,
            shadow.rot_center_y, [&] {
              shadow_raster::draw(
                  shadow_raster::Raster{shadow.texture, shadow.has_texture,
                                        shadow.dest_rect},
                  shadow.dest_rect, shadow.tint);
            });
        note_draw(true);
        i++;
        break;
      }

      case RenderPrimitiveType::ScissorStart: {
        std::array<int, 4> clip{cmd.data.scissor.x, cmd.data.scissor.y,
                                cmd.data.scissor.width, cmd.data.scissor.height};
        if (active_clip && *active_clip == clip) {
          i++;
          break;
        }
        active_clip = clip;
        begin_scissor_mode(clip[0], clip[1], clip[2], clip[3]);
        statistics.scissor_operations++;
        i++;
        break;
      }

      case RenderPrimitiveType::ScissorEnd:
        if (active_clip && i + 1 < commands.size() &&
            commands[i + 1].type == RenderPrimitiveType::ScissorStart) {
          const auto &next = commands[i + 1].data.scissor;
          if (*active_clip == std::array<int, 4>{next.x, next.y, next.width, next.height}) {
            i += 2;
            break;
          }
        }
        if (!active_clip) {
          i++;
          break;
        }
        active_clip.reset();
        end_scissor_mode();
        statistics.scissor_operations++;
        i++;
        break;

      case RenderPrimitiveType::RoundedClipStart: {
        if (std::any_of(clips.begin(), clips.end(),
                        [](const OpenClip &c) { return c.empty; })) {
          clips.push_back(OpenClip{nullptr, nullptr, false, nullptr, false, false, true, active_clip});
          i++;
          break;
        }
        const auto &clip = cmd.data.rounded_clip;
        auto scope = std::make_unique<RoundedClipScope>(RoundedClipShape{
            clip.rect, clip.radius, clip.corners, clip.segments,
            clip.custom_corners
                ? std::optional<CornerShape>(clip.corner_shape)
                : std::nullopt,
            clip.transform, clip.masks, clip.mask_count});
        if (scope->active()) {
          clips.push_back(OpenClip{std::move(scope), nullptr, false, nullptr, false, false, false, active_clip});
          active_clip.reset();
          active_blend = blend::current();
        } else {
          // No target: content draws square, and the matching end finds
          // no clip of its own to close.
          clips.push_back(OpenClip{nullptr, nullptr, false, nullptr, false, false, false, active_clip});
        }
        i++;
        break;
      }

      case RenderPrimitiveType::RoundedClipEnd: {
        if (!clips.empty() && !clips.back().rotated && !clips.back().captured) {
          OpenClip clip = std::move(clips.back());
          clips.pop_back();
          if (clip.scope) {
            clip.scope->end();
            active_clip = clip.scissor;
            if (active_clip)
              begin_scissor_mode((*active_clip)[0], (*active_clip)[1],
                                 (*active_clip)[2], (*active_clip)[3]);
            active_blend = blend::current();
            note_draw(true);
          }
        }
        i++;
        break;
      }

      case RenderPrimitiveType::BackdropBlur: {
        const auto &glass = cmd.data.backdrop_blur;
        // Everything under the card has been executed by now, which is
        // the whole reason this is a command and not a collection-time
        // decision. The detour suspends and restores the scissor, so
        // active_clip still describes the pass.
        if (draw_backdrop_blur(
                RoundedClipShape{glass.rect, glass.radius, glass.corners,
                                 glass.segments,
                                 glass.custom_corners
                                     ? std::optional<CornerShape>(
                                           glass.corner_shape)
                                     : std::nullopt,
                                 glass.transform, glass.masks, glass.mask_count},
                glass.material, glass.opacity))
          note_draw(true);
        active_blend = blend::current();
        i++;
        break;
      }

      case RenderPrimitiveType::RotatedClipStart: {
        if (std::any_of(clips.begin(), clips.end(),
                        [](const OpenClip &c) { return c.empty; })) {
          clips.push_back(OpenClip{nullptr, nullptr, true, nullptr, false, false, true, active_clip});
          i++;
          break;
        }
        const auto &clip = cmd.data.rotated_clip;
        auto detour =
            std::make_unique<::afterhours::detail::RotatedClipDetour>();
        OpenClip open{nullptr, nullptr, true, nullptr, false, false, false, active_clip};
        if (detour->begin(std::span<const RotatedClipShape>(clip.shapes,
                                                            clip.count))) {
          open.empty = detour->empty;
          open.detour = std::move(detour);
          active_clip.reset();
          active_blend = blend::current();
        } else {
          // No detour to be had: the rectangle stays, as the immediate
          // renderer keeps it.
          open.fallback = true;
          begin_scissor_mode(static_cast<int>(clip.fallback.x),
                             static_cast<int>(clip.fallback.y),
                             static_cast<int>(clip.fallback.width),
                             static_cast<int>(clip.fallback.height));
        }
        clips.push_back(std::move(open));
        statistics.scissor_operations++;
        i++;
        break;
      }

      case RenderPrimitiveType::RotatedClipEnd: {
        // Adjacent content under the same chain is one offscreen pass, the
        // way adjacent scissors are already one scissor.
        if (!clips.empty() && clips.back().detour && clips.back().detour->active &&
            i + 1 < commands.size() &&
            commands[i + 1].type == RenderPrimitiveType::RotatedClipStart) {
          const auto &next = commands[i + 1].data.rotated_clip;
          if (next.count == clips.back().detour->shapes.size() &&
              std::equal(next.shapes, next.shapes + next.count,
                         clips.back().detour->shapes.begin())) {
            i += 2;
            break;
          }
        }
        if (!clips.empty() && clips.back().rotated) {
          OpenClip clip = std::move(clips.back());
          clips.pop_back();
          if (active_clip) {
            end_scissor_mode();
            active_clip.reset();
          }
          if (clip.fallback) {
            end_scissor_mode();
          } else if (clip.detour->active) {
            clip.detour->end(); // composites, restores scissor and blend
            note_draw(true);
          }
          active_clip = clip.scissor;
          if (active_clip && clip.fallback)
            begin_scissor_mode((*active_clip)[0], (*active_clip)[1],
                               (*active_clip)[2], (*active_clip)[3]);
          active_blend = blend::current();
        }
        statistics.scissor_operations++;
        i++;
        break;
      }

      case RenderPrimitiveType::CapturedStart: {
        if (std::any_of(clips.begin(), clips.end(),
                        [](const OpenClip &c) { return c.empty; })) {
          clips.push_back(OpenClip{nullptr, nullptr, false, nullptr, true, false, true, active_clip});
          i++;
          break;
        }
        const auto &cap = cmd.data.captured;
        auto scope = std::make_unique<detail::CapturedSubtreeScope>(
            cap.data, std::span<const Vector2Type>(cap.points, cap.count));
        OpenClip open{nullptr, nullptr, false, nullptr, true, false,
                      scope->empty(), active_clip};
        if (scope->active()) {
          active_clip.reset();
          active_blend = blend::current();
        }
        open.capture = std::move(scope);
        clips.push_back(std::move(open));
        statistics.scissor_operations++;
        i++;
        break;
      }

      case RenderPrimitiveType::CapturedEnd: {
        if (!clips.empty() && clips.back().captured) {
          OpenClip clip = std::move(clips.back());
          clips.pop_back();
          if (clip.capture && clip.capture->active()) {
            if (active_clip) {
              end_scissor_mode();
              active_clip.reset();
            }
            clip.capture->end();
            note_draw(true);
            active_clip = clip.scissor;
            active_blend = blend::current();
          }
        }
        statistics.scissor_operations++;
        i++;
        break;
      }

      case RenderPrimitiveType::ShaderStart: {
        auto *shader = cmd.data.shader.shader;
        const ElementShader *effect = cmd.data.shader.effect;
        const bool uploads = effect && effect->uploads_anything();
        if (!shader || shader->id == 0 ||
            (active_shader && active_shader->id == shader->id && !uploads)) {
          i++;
          break;
        }
        // The same program with another element's values is a new start,
        // not a redundant one. Uploads go before begin_shader_mode:
        // raylib's SetShaderValue binds the program itself, and what it
        // leaves bound afterwards is not ours to rely on.
        if (active_shader) ::afterhours::end_shader_mode();
        if (uploads) effect->apply();
        active_shader = *shader;
        ::afterhours::begin_shader_mode(*shader);
        statistics.shader_operations++;
        i++;
        break;
      }

      case RenderPrimitiveType::ShaderEnd:
        if (active_shader && i + 1 < commands.size() &&
            commands[i + 1].type == RenderPrimitiveType::ShaderStart &&
            commands[i + 1].data.shader.shader &&
            commands[i + 1].data.shader.shader->id == active_shader->id &&
            !(commands[i + 1].data.shader.effect &&
              commands[i + 1].data.shader.effect->uploads_anything())) {
          i += 2;
          break;
        }
        if (!active_shader) {
          i++;
          break;
        }
        active_shader.reset();
        ::afterhours::end_shader_mode();
        statistics.shader_operations++;
        i++;
        break;

      case RenderPrimitiveType::BlendStart:
        // set_blend_mode flushes on change, so a redundant start is not free.
        if (cmd.data.blend.mode != active_blend) {
          set_blend_mode(cmd.data.blend.mode);
          active_blend = cmd.data.blend.mode;
          statistics.blend_operations++;
        }
        i++;
        break;

      case RenderPrimitiveType::BlendEnd:
        if (i + 1 < commands.size() &&
            commands[i + 1].type == RenderPrimitiveType::BlendStart &&
            commands[i + 1].data.blend.mode == active_blend) {
          i += 2; // adjacent End/Start of the active mode draws nothing apart
          break;
        }
        if (std::any_of(clips.begin(), clips.end(),
                        [](const OpenClip &c) { return c.active(); })) {
          // Back to the layer's separate factors, not alpha: the rest of
          // the card would square its translucent alpha.
          set_blend_mode_separate(blend::Separate{});
          active_blend = blend::Mode::CustomSeparate;
          statistics.blend_operations++;
        } else if (active_blend != blend::Mode::Alpha) {
          set_blend_mode(blend::Mode::Alpha);
          active_blend = blend::Mode::Alpha;
          statistics.blend_operations++;
        }
        i++;
        break;

      case RenderPrimitiveType::TransformStart: {
        Transform2D t;
        for (int k = 0; k < 9; ++k)
          t.m[k] = cmd.data.transform.m[k];
        const std::span<const ClipMask> masks(
            cmd.data.transform.clips,
            static_cast<size_t>(std::max(cmd.data.transform.clip_count, 0)));
        active_masks_.emplace_back(masks.begin(), masks.end());
        push_transform(t, masks);
        i++;
        break;
      }
      case RenderPrimitiveType::TransformEnd:
        if (!active_masks_.empty()) active_masks_.pop_back();
        pop_transform();
        i++;
        break;

      case RenderPrimitiveType::Ring:
        render_ring(cmd);
        note_draw();
        i++;
        break;

      case RenderPrimitiveType::RingSegment:
        render_ring_segment(cmd);
        note_draw();
        i++;
        break;

      case RenderPrimitiveType::NineSlice:
        render_nine_slice(cmd);
        note_draw(true);
        i++;
        break;

      case RenderPrimitiveType::Path: {
        const auto &path = cmd.data.path;
        FlatPath flat;
        flat.subpaths.reserve(path.span_count);
        for (size_t s = 0; s < path.span_count; ++s) {
          const PathSpan &span = path.spans[s];
          flat.subpaths.push_back(FlatSubpath{
              std::vector<Vector2Type>(path.points + span.offset,
                                       path.points + span.offset + span.count),
              span.closed});
        }
        if (path.filled)
          draw_flat_path_filled(flat, path.color);
        else
          draw_flat_path_stroked(
              flat, path.width, path.color,
              DashPattern{std::vector<float>(path.dash,
                                             path.dash + path.dash_count),
                          path.dash_phase});
        note_draw();
        ++i;
        break;
      }

      case RenderPrimitiveType::Custom:
        with_primitive_rotation(
            cmd.data.custom.rect, cmd.data.custom.rotation,
            cmd.data.custom.rot_center_x, cmd.data.custom.rot_center_y, [&] {
              if (cmd.data.custom.fn_ctx && *cmd.data.custom.fn_ctx) {
                (*cmd.data.custom.fn_ctx)(RenderPrimitive::DrawContext{
                    cmd.data.custom.rect, cmd.data.custom.scale,
                    cmd.data.custom.design_scale, active_transform()});
                note_draw();
              } else if (cmd.data.custom.fn && *cmd.data.custom.fn) {
                (*cmd.data.custom.fn)(cmd.data.custom.rect);
                note_draw();
              }
            });
        i++;
        break;

      default:
        i++;
        break;
      }
    }
    // Unbalanced starts close in reverse, so no target outlives the pass.
    while (!clips.empty()) {
      OpenClip clip = std::move(clips.back());
      clips.pop_back();
      if (clip.scope)
        clip.scope->end();
      if (clip.detour)
        clip.detour->end();
      if (clip.capture)
        clip.capture->end();
      if (clip.fallback)
        end_scissor_mode();
    }
#if AFTERHOURS_ENABLE_PROFILING
    statistics.creates =
        static_cast<size_t>(render_counters::take_creates());
    auto &collector = profiling::default_collector();
    AFTERHOURS_PROFILE_COUNTER(collector, "render.draws", "count",
                               static_cast<double>(statistics.draws));
    AFTERHOURS_PROFILE_COUNTER(collector, "render.binds", "count",
                               static_cast<double>(statistics.binds));
    AFTERHOURS_PROFILE_COUNTER(collector, "render.creates", "count",
                               static_cast<double>(statistics.creates));
    const auto &b = statistics.boundaries;
    const auto boundary = [&collector](const char *name, size_t value) {
      AFTERHOURS_PROFILE_COUNTER(collector, name, "draws",
                                 static_cast<double>(value));
    };
    boundary("render.boundary.same_state", b.same_state);
    boundary("render.boundary.texture", b.texture);
    boundary("render.boundary.scissor", b.scissor);
    boundary("render.boundary.shader", b.shader);
    boundary("render.boundary.blend", b.blend);
    boundary("render.boundary.layer", b.layer);
    boundary("render.boundary.primitive", b.primitive);
    boundary("render.boundary.transform", b.transform);
    boundary("render.boundary.opaque", b.opaque);
    boundary("render.boundary.same_texture", b.same_texture_as_previous);
    boundary("render.boundary.distinct_textures", b.distinct_textures);
    boundary("render.boundary.longest_run", b.longest_same_state_run);
#endif
    last_stats_storage() = statistics;
    last_boundaries_storage() = boundary_records;
  }

  [[nodiscard]] const Stats &stats() const { return statistics; }

  // Every submitted draw of the last render, in paint order, with the
  // reasons it broke from the one before it. Empty where profiling is
  // compiled out, as the counts in Stats are zero there.
  [[nodiscard]] const std::vector<DrawBoundary> &draw_boundaries() const {
    return boundary_records;
  }

  // The last batched render in this thread, whoever ran it. RenderBatched
  // builds a renderer per frame and throws it away, so an app that wants to
  // know why its screen submitted that many draws had nowhere to ask: the
  // profiling counters were the only thing that escaped.
  static const Stats &last_stats() { return last_stats_storage(); }
  static const std::vector<DrawBoundary> &last_draw_boundaries() {
    return last_boundaries_storage();
  }

private:
  static Stats &last_stats_storage() {
    static thread_local Stats stats;
    return stats;
  }
  static std::vector<DrawBoundary> &last_boundaries_storage() {
    static thread_local std::vector<DrawBoundary> records;
    return records;
  }
  Stats statistics;
  std::optional<std::array<int, 4>> active_clip_;
  blend::Mode active_blend_ = blend::Mode::Alpha;
  std::optional<graphics::ShaderType> active_shader_;
  std::vector<std::vector<ClipMask>> active_masks_;
  std::vector<DrawBoundary> boundary_records;
  std::set<std::string> seen_textures;
  size_t same_state_run = 0;

  // The state one submission drew under. The command supplies the primitive,
  // layer, texture and transform; the renderer supplies the clip, shader and
  // blend that were active when the draw was counted, which is why this is
  // assembled in note_draw rather than read off the command buffer
  // afterwards. A redundant scissor start or an unmatched blend end is in the
  // buffer and submitted nothing, and an analysis of the buffer would charge
  // a boundary for it.
  struct Submission {
    bool present = false;
    RenderPrimitiveType type = RenderPrimitiveType::Rectangle;
    EntityID entity_id = -1;
    int layer = 0;
    std::string texture;
    std::array<float, 3> transform{0.f, 0.f, 0.f};
    Transform2D matrix{};
    std::vector<ClipMask> masks;
    bool opaque = false;
    std::optional<std::array<int, 4>> clip;
    std::uint64_t shader = 0;
    blend::Mode blend = blend::Mode::Alpha;
    blend::Separate separate;
  };
  Submission current_submission;
  Submission previous_submission;

  static std::string texture_identity(const TextureType &texture, int filter,
                                      bool &known) {
    known = true;
    std::string identity = "texture:";
#if defined(AFTER_HOURS_SOKOL)
    if (texture.img_id == 0 && texture.view_id == 0)
      known = false;
    identity += std::to_string(texture.img_id) + "/" +
                std::to_string(texture.view_id) + "/" +
                std::to_string(texture.sampler_id);
#elif defined(AFTER_HOURS_USE_PSX)
    if (texture.budget_id == 0)
      known = false;
    identity += std::to_string(texture.budget_id);
#else
    if (texture.id == 0)
      known = false;
    identity += std::to_string(texture.id);
#endif
    if (filter >= 0)
      identity += ":filter" + std::to_string(filter);
    return known ? identity : std::string("unknown texture");
  }

  // What the command itself says about the draws it will submit. Called for
  // the command at the top of the loop and again for each item of a batch,
  // since a batch is several draws that may not share a transform.
  void note_submission(const RenderPrimitive &cmd) {
#if AFTERHOURS_ENABLE_PROFILING
    Submission next;
    next.present = true;
    next.type = cmd.type;
    next.entity_id = cmd.entity_id;
    next.layer = cmd.layer;
    const auto transform = [&next](float rotation, float x, float y) {
      next.transform = {rotation, rotation != 0.f ? x : 0.f,
                        rotation != 0.f ? y : 0.f};
    };
    bool known = true;
    switch (cmd.type) {
    case RenderPrimitiveType::Rectangle:
    case RenderPrimitiveType::RoundedRectangle:
      transform(cmd.data.rectangle.rotation, cmd.data.rectangle.rot_center_x,
                cmd.data.rectangle.rot_center_y);
      break;
    case RenderPrimitiveType::Border:
    case RenderPrimitiveType::RectangleOutline:
    case RenderPrimitiveType::RoundedRectangleOutline:
      transform(cmd.data.outline.rotation, cmd.data.outline.rot_center_x,
                cmd.data.outline.rot_center_y);
      break;
    case RenderPrimitiveType::GradientRectangle:
      transform(cmd.data.gradient.rotation, cmd.data.gradient.rot_center_x,
                cmd.data.gradient.rot_center_y);
      break;
    case RenderPrimitiveType::Text:
      transform(cmd.data.text.rotation, cmd.data.text.rot_center_x,
                cmd.data.text.rot_center_y);
      // The font name lands in render_text, where an unnamed command
      // resolves against whichever face was active.
      next.opaque = cmd.data.text.has_stroke || cmd.data.text.has_shadow ||
                    cmd.data.text.effects != nullptr;
      break;
    case RenderPrimitiveType::TextUnits:
      transform(cmd.data.text_units.rotation,
                cmd.data.text_units.rot_center_x,
                cmd.data.text_units.rot_center_y);
      next.opaque = cmd.data.text_units.has_stroke ||
                    cmd.data.text_units.has_shadow ||
                    cmd.data.text_units.effects != nullptr;
      break;
    case RenderPrimitiveType::Image:
      transform(cmd.data.image.rotation, cmd.data.image.rot_center_x,
                cmd.data.image.rot_center_y);
      next.texture =
          texture_identity(cmd.data.image.texture, cmd.data.image.filter, known);
      next.opaque = !known;
      break;
    case RenderPrimitiveType::NineSlice:
      transform(cmd.data.nine_slice.rotation,
                cmd.data.nine_slice.rot_center_x,
                cmd.data.nine_slice.rot_center_y);
      next.texture = texture_identity(cmd.data.nine_slice.texture, -1, known);
      next.opaque = !known;
      break;
    case RenderPrimitiveType::Custom:
      transform(cmd.data.custom.rotation, cmd.data.custom.rot_center_x,
                cmd.data.custom.rot_center_y);
      next.opaque = true;
      break;
    default:
      break;
    }
    current_submission = std::move(next);
#else
    (void)cmd;
#endif
  }

  void note_text_texture(const std::string &font_name) {
#if AFTERHOURS_ENABLE_PROFILING
    current_submission.texture = "font:" + font_name;
#else
    (void)font_name;
#endif
  }

  void note_unit_transform(float rotation, float x, float y) {
#if AFTERHOURS_ENABLE_PROFILING
    current_submission.transform = {rotation, rotation != 0.f ? x : 0.f,
                                    rotation != 0.f ? y : 0.f};
#else
    (void)rotation;
    (void)x;
    (void)y;
#endif
  }

  // A bind is the texture a draw samples; text draws bind the font texture.
  // Compiled out when profiling is off (same pattern as
  // render_counters::note_create), so disabled builds pay nothing per draw.
  void note_draw(bool binds_texture = false) {
#if AFTERHOURS_ENABLE_PROFILING
    Submission submission = current_submission;
    submission.clip = active_clip_;
    submission.matrix = active_transform();
    for (const auto &level : active_masks_)
      submission.masks.insert(submission.masks.end(), level.begin(), level.end());
    submission.shader = active_shader_
                            ? static_cast<std::uint64_t>(active_shader_->id)
                            : 0;
    submission.blend = active_blend_;
    submission.separate = blend::current_separate();
    if (!binds_texture)
      submission.texture.clear();

    auto &stats = statistics.boundaries;
    DrawBoundary record;
    record.draw = statistics.draws;
    record.type = submission.type;
    record.entity_id = submission.entity_id;
    record.layer = submission.layer;
    record.texture = submission.texture;
    if (!previous_submission.present) {
      record.reasons = DrawBoundaryReason::First;
      if (submission.opaque)
        record.reasons = record.reasons | DrawBoundaryReason::Opaque;
    } else {
      const Submission &before = previous_submission;
      const auto add = [&record](bool changed, DrawBoundaryReason reason) {
        if (changed)
          record.reasons = record.reasons | reason;
      };
      add(submission.texture != before.texture, DrawBoundaryReason::Texture);
      const auto masks_differ = [&] {
        const auto &a = submission.masks;
        const auto &b = before.masks;
        if (a.size() != b.size()) return true;
        for (size_t i = 0; i < a.size(); ++i)
          if (a[i].feather != b[i].feather || a[i].rect.x != b[i].rect.x ||
              a[i].rect.y != b[i].rect.y ||
              a[i].rect.width != b[i].rect.width ||
              a[i].rect.height != b[i].rect.height)
            return true;
        return false;
      };
      // A feathered clip mask is still a clip, even though a shader
      // applies it rather than the scissor.
      add(submission.clip != before.clip || masks_differ(),
          DrawBoundaryReason::Scissor);
      add(submission.shader != before.shader, DrawBoundaryReason::Shader);
      add(submission.blend != before.blend ||
              (submission.blend == blend::Mode::CustomSeparate &&
               !(submission.separate == before.separate)),
          DrawBoundaryReason::Blend);
      add(submission.layer != before.layer, DrawBoundaryReason::Layer);
      add(submission.type != before.type, DrawBoundaryReason::Primitive);
      add(submission.transform != before.transform ||
              submission.matrix.m != before.matrix.m,
          DrawBoundaryReason::Transform);
      add(submission.opaque || before.opaque, DrawBoundaryReason::Opaque);
      if (!submission.texture.empty() &&
          submission.texture == before.texture)
        ++stats.same_texture_as_previous;
    }
    const auto count = [&record](DrawBoundaryReason reason, size_t &total) {
      total += has_reason(record.reasons, reason) ? 1 : 0;
    };
    count(DrawBoundaryReason::First, stats.first);
    count(DrawBoundaryReason::Texture, stats.texture);
    count(DrawBoundaryReason::Scissor, stats.scissor);
    count(DrawBoundaryReason::Shader, stats.shader);
    count(DrawBoundaryReason::Blend, stats.blend);
    count(DrawBoundaryReason::Layer, stats.layer);
    count(DrawBoundaryReason::Primitive, stats.primitive);
    count(DrawBoundaryReason::Transform, stats.transform);
    count(DrawBoundaryReason::Opaque, stats.opaque);
    if (record.same_state()) {
      ++stats.same_state;
      ++same_state_run;
    } else {
      same_state_run = 1;
    }
    stats.longest_same_state_run =
        std::max(stats.longest_same_state_run, same_state_run);
    if (!submission.texture.empty()) {
      seen_textures.insert(submission.texture);
      stats.distinct_textures = seen_textures.size();
    }
    boundary_records.push_back(std::move(record));
    previous_submission = std::move(submission);
    ++statistics.draws;
    if (binds_texture)
      ++statistics.binds;
#else
    (void)binds_texture;
#endif
  }

  // Find the end of a batch of commands with same type and layer
  static size_t find_batch_end(const ArenaVector<RenderPrimitive> &cmds,
                               size_t start) {
    if (start >= cmds.size())
      return start;
    const auto &first = cmds[start];
    size_t end = start + 1;
    while (end < cmds.size() && cmds[end].type == first.type &&
           cmds[end].layer == first.layer) {
      end++;
    }
    return end;
  }

  void render_rectangle_batch(const ArenaVector<RenderPrimitive> &cmds,
                              size_t start, size_t end) {
    for (size_t i = start; i < end; ++i) {
      capture::Scope attribute(cmds[i].entity_id, cmds[i].layer);
      note_submission(cmds[i]);
      const auto &rect = cmds[i].data.rectangle;
      const bool has_center = rect.rot_center_x != 0.f || rect.rot_center_y != 0.f;
      const float cx = has_center ? rect.rot_center_x
                                  : rect.rect.x + rect.rect.width * .5f;
      const float cy = has_center ? rect.rot_center_y
                                  : rect.rect.y + rect.rect.height * .5f;
      if (rect.rotation != 0.f && has_center &&
          (cx != rect.rect.x + rect.rect.width * .5f ||
           cy != rect.rect.y + rect.rect.height * .5f)) {
        push_rotation(cx, cy, rect.rotation);
        draw_rectangle_rounded(rect.rect, 0.0f, 0, rect.fill_color,
                               std::bitset<4>().reset());
        pop_rotation();
      } else {
        draw_rectangle_rounded_rotated(rect.rect, 0.0f, 0, rect.fill_color,
                                       std::bitset<4>().reset(), rect.rotation);
      }
      note_draw();
    }
  }

  void render_rounded_rectangle_batch(const ArenaVector<RenderPrimitive> &cmds,
                                      size_t start, size_t end) {
    for (size_t i = start; i < end; ++i) {
      capture::Scope attribute(cmds[i].entity_id, cmds[i].layer);
      note_submission(cmds[i]);
      const auto &rect = cmds[i].data.rectangle;
      const bool has_center = rect.rot_center_x != 0.f || rect.rot_center_y != 0.f;
      const float cx = has_center ? rect.rot_center_x
                                  : rect.rect.x + rect.rect.width * .5f;
      const float cy = has_center ? rect.rot_center_y
                                  : rect.rect.y + rect.rect.height * .5f;
      if (rect.custom_corners) {
        with_primitive_rotation(rect.rect, rect.rotation, rect.rot_center_x,
                                rect.rot_center_y, [&] {
                                  draw_rectangle_corners(
                                      rect.rect, rect.corner_shape,
                                      rect.segments, rect.fill_color);
                                });
      } else if (rect.rotation != 0.f && has_center &&
                 (cx != rect.rect.x + rect.rect.width * .5f ||
                  cy != rect.rect.y + rect.rect.height * .5f)) {
        push_rotation(cx, cy, rect.rotation);
        draw_rectangle_rounded(rect.rect, rect.roundness, rect.segments,
                               rect.fill_color, rect.corners);
        pop_rotation();
      } else {
        draw_rectangle_rounded_rotated(rect.rect, rect.roundness, rect.segments,
                                       rect.fill_color, rect.corners,
                                       rect.rotation);
      }
      note_draw();
    }
  }

  void render_outline_batch(const ArenaVector<RenderPrimitive> &cmds,
                            size_t start, size_t end) {
    for (size_t i = start; i < end; ++i) {
      capture::Scope attribute(cmds[i].entity_id, cmds[i].layer);
      note_submission(cmds[i]);
      const auto &outline = cmds[i].data.outline;
      const bool rotated = outline.rotation != 0.f;
      if (rotated)
        push_rotation(outline.rot_center_x != 0.f || outline.rot_center_y != 0.f
                          ? outline.rot_center_x
                          : outline.rect.x + outline.rect.width * .5f,
                      outline.rot_center_x != 0.f || outline.rot_center_y != 0.f
                          ? outline.rot_center_y
                          : outline.rect.y + outline.rect.height * .5f,
                      outline.rotation);
      if (outline.thickness > 1.0f) {
        // Draw multiple outlines for thickness effect
        for (float t = 0; t < outline.thickness; t += 1.0f) {
          RectangleType thickRect = {outline.rect.x - t, outline.rect.y - t,
                                     outline.rect.width + t * 2.0f,
                                     outline.rect.height + t * 2.0f};
          draw_rectangle_outline(thickRect, outline.color);
          note_draw();
        }
      } else {
        draw_rectangle_outline(outline.rect, outline.color);
        note_draw();
      }
      if (rotated)
        pop_rotation();
    }
  }

  void render_rounded_outline_batch(const ArenaVector<RenderPrimitive> &cmds,
                                    size_t start, size_t end) {
    for (size_t i = start; i < end; ++i) {
      capture::Scope attribute(cmds[i].entity_id, cmds[i].layer);
      note_submission(cmds[i]);
      const auto &outline = cmds[i].data.outline;
      push_rotation(outline.rot_center_x != 0.f || outline.rot_center_y != 0.f
                        ? outline.rot_center_x
                        : outline.rect.x + outline.rect.width * .5f,
                    outline.rot_center_x != 0.f || outline.rot_center_y != 0.f
                        ? outline.rot_center_y
                        : outline.rect.y + outline.rect.height * .5f,
                    outline.rotation);
      if (outline.thickness > 1.0f) {
        // roundness is a FRACTION of the shorter side, so reusing it on the
        // grown rect grows the radius too and the rings bow apart at the
        // corners. An outward offset of t keeps them concentric only if the
        // radius also grows by t.
        const float base =
            std::min(outline.rect.width, outline.rect.height);
        const float r0 = outline.roundness * 0.5f * base;
        for (float t = 0; t < outline.thickness; t += 1.0f) {
          RectangleType thickRect = {outline.rect.x - t, outline.rect.y - t,
                                     outline.rect.width + t * 2.0f,
                                     outline.rect.height + t * 2.0f};
          const float shorter =
              std::min(thickRect.width, thickRect.height);
          const float rn =
              shorter <= 0.f
                  ? 0.f
                  : std::clamp(2.f * (r0 + t) / shorter, 0.f, 1.f);
          if (outline.custom_corners)
            draw_rectangle_corners_lines(
                thickRect,
                CornerShape{outline.corner_shape.radii.offset(t),
                            outline.corner_shape.curve},
                outline.segments, outline.color);
          else
            draw_rectangle_rounded_lines(thickRect, rn, outline.segments,
                                         outline.color, outline.corners);
          note_draw();
        }
      } else {
        if (outline.custom_corners)
          draw_rectangle_corners_lines(outline.rect, outline.corner_shape,
                                       outline.segments, outline.color);
        else
          draw_rectangle_rounded_lines(outline.rect, outline.roundness,
                                       outline.segments, outline.color,
                                       outline.corners);
        note_draw();
      }
      pop_rotation();
    }
  }

  void render_text(const RenderPrimitive &cmd, FontManager &fonts) {
    if (!cmd.data.text.text)
      return;
    if (cmd.data.text.font_name && cmd.data.text.font_name[0] != '\0')
      fonts.set_active(cmd.data.text.font_name);
    Font font = fonts.get_active_font();
    note_text_texture(fonts.active_font);
    const float fontSize = cmd.data.text.font_size;
    const float spacing = 1.0f + cmd.data.text.letter_spacing;
    const TextEffects effects = detail::unpack_text_effects(
        cmd.data.text.effects, cmd.data.text.has_shadow,
        cmd.data.text.shadow_color, cmd.data.text.shadow_offset_x,
        cmd.data.text.shadow_offset_y);

    Vector2Type startPos = {cmd.data.text.rect.x, cmd.data.text.rect.y};
    // Alignment sees the tabular advance too, or a right-aligned column
    // of numbers would line up with itself and miss its own edge.
    Vector2Type textSize = detail::measure_with_tabular(
        cmd.data.text.text, cmd.data.text.tabular_numbers,
        [&](const std::string &s) {
          return measure_text_utf8(font, s.c_str(), fontSize, spacing);
        });
    // Alignment sees the squeezed advance, exactly as position_text_ex does
    // for the immediate path. Centring on the unsqueezed width here is how
    // the two renderers would drift apart.
    textSize.x *= effects.scale_x();
    startPos.y =
        cmd.data.text.rect.y + (cmd.data.text.rect.height - textSize.y) / 2.0f;
    if (cmd.data.text.alignment == TextAlignment::Center)
      startPos.x = std::max(
          cmd.data.text.rect.x,
          cmd.data.text.rect.x + (cmd.data.text.rect.width - textSize.x) / 2.0f);
    else if (cmd.data.text.alignment == TextAlignment::Right)
      startPos.x = std::max(cmd.data.text.rect.x, cmd.data.text.rect.x +
                                                       cmd.data.text.rect.width -
                                                       textSize.x);
    const std::optional<TextStroke> stroke =
        cmd.data.text.has_stroke
            ? std::optional<TextStroke>(TextStroke{cmd.data.text.stroke_color,
                                                   cmd.data.text.stroke_thickness})
            : std::nullopt;
    int layers = 0;
    with_batched_text_rotation(
        cmd.data.text.rect, cmd.data.text.rotation, cmd.data.text.rot_center_x,
        cmd.data.text.rot_center_y, [&] {
          layers = text_effect::draw_line(
              font, cmd.data.text.text, startPos, fontSize, spacing,
              cmd.data.text.color, stroke, effects,
              cmd.data.text.tabular_numbers, cmd.data.text.rotation,
              cmd.data.text.rot_center_x, cmd.data.text.rot_center_y);
        });
    for (int i = 0; i < layers; ++i)
      note_draw(true);
  }

  void render_text_units(const RenderPrimitive &cmd, FontManager &fonts) {
    const auto &tu = cmd.data.text_units;
    if (!tu.units || tu.count == 0)
      return;
    if (tu.font_name && tu.font_name[0] != '\0')
      fonts.set_active(tu.font_name);
    Font font = fonts.get_active_font();
    note_text_texture(fonts.active_font);
    const float spacing = 1.0f + tu.letter_spacing;
    const TextEffects effects = detail::unpack_text_effects(
        tu.effects, tu.has_shadow, tu.shadow_color, tu.shadow_offset_x,
        tu.shadow_offset_y);
    const std::optional<TextStroke> stroke =
        tu.has_stroke ? std::optional<TextStroke>(
                            TextStroke{tu.stroke_color, tu.stroke_thickness})
                      : std::nullopt;
    for (size_t i = 0; i < tu.count; ++i) {
      const TextUnitInstance &u = tu.units[i];
      if (!u.text)
        continue;
      Vector2Type size = measure_text_utf8(font, u.text, u.font_size, spacing);
      size.x *= effects.scale_x();
      Vector2Type pos{tu.rect.x + u.x, tu.rect.y + u.y + (tu.rect.height - size.y) / 2.0f};
      const float rotation = tu.rotation + u.rotation;
      const float center_x = u.rotation != 0.f ? pos.x + size.x / 2.f : tu.rot_center_x;
      const float center_y = u.rotation != 0.f ? pos.y + size.y / 2.f : tu.rot_center_y;
      TextEffects unit = effects;
      if (u.has_gradient)
        unit.gradient =
            TextGradient{u.gradient_from, u.gradient_to, u.gradient_horizontal};
      note_unit_transform(rotation, center_x, center_y);
#if AFTERHOURS_ENABLE_PROFILING
      current_submission.opaque = current_submission.opaque || u.has_gradient;
#endif
      int layers = 0;
      with_batched_text_rotation(tu.rect, rotation, center_x, center_y, [&] {
        layers = text_effect::draw_layers(font, u.text, pos, u.font_size,
                                          spacing, u.color, stroke, unit,
                                          rotation, center_x, center_y);
      });
      for (int n = 0; n < layers; ++n)
        note_draw(true);
    }
  }

  void render_image(const RenderPrimitive &cmd) {
    const bool rotated = cmd.data.image.rotation != 0.f;
    if (rotated)
      push_rotation(cmd.data.image.rot_center_x != 0.f ||
                            cmd.data.image.rot_center_y != 0.f
                        ? cmd.data.image.rot_center_x
                        : cmd.data.image.dest_rect.x +
                              cmd.data.image.dest_rect.width * .5f,
                    cmd.data.image.rot_center_x != 0.f ||
                            cmd.data.image.rot_center_y != 0.f
                        ? cmd.data.image.rot_center_y
                        : cmd.data.image.dest_rect.y +
                              cmd.data.image.dest_rect.height * .5f,
                    cmd.data.image.rotation);
    texture_manager::draw_texture_pro(
        cmd.data.image.texture, cmd.data.image.source_rect,
        cmd.data.image.dest_rect,
        {cmd.data.image.dest_rect.width, cmd.data.image.dest_rect.height}, 0.f,
        cmd.data.image.tint, cmd.data.image.filter);
    if (rotated)
      pop_rotation();
    note_draw(true);
  }

  void render_ring(const RenderPrimitive &cmd) {
    draw_ring(cmd.data.ring.center_x, cmd.data.ring.center_y,
              cmd.data.ring.inner_radius, cmd.data.ring.outer_radius,
              cmd.data.ring.segments, cmd.data.ring.color);
  }

  void render_ring_segment(const RenderPrimitive &cmd) {
    draw_ring_segment(
        cmd.data.ring_segment.center_x, cmd.data.ring_segment.center_y,
        cmd.data.ring_segment.inner_radius, cmd.data.ring_segment.outer_radius,
        cmd.data.ring_segment.start_angle, cmd.data.ring_segment.end_angle,
        cmd.data.ring_segment.segments, cmd.data.ring_segment.color);
  }

  void render_nine_slice(const RenderPrimitive &cmd) {
    const auto &n = cmd.data.nine_slice;
    with_primitive_rotation(n.rect, n.rotation, n.rot_center_x,
                            n.rot_center_y, [&] {
                              draw_texture_npatch(n.texture, n.rect, n.left,
                                                  n.top, n.right, n.bottom,
                                                  n.tint);
                            });
  }
};

// Global render arena for command buffering
// Reset at frame start, after previous frame's render is complete
inline Arena &get_render_arena() {
  static Arena arena(2 * 1024 * 1024, Arena::DEFAULT_ALIGNMENT, true);
  return arena;
}

} // namespace ui
} // namespace afterhours
