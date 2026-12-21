#pragma once

#include "../../graphics_common.h"
#include "../../backdrop_blur.h"

#include "../../capture.h"
#include "../../blend.h"

#include <algorithm>
#include <atomic>
#include <bitset>
#include <cstring>
#include <functional>
#include <optional>

#include "../../memory/arena.h"
#include "../../render_counters.h"
#include "../profiling.h"
#include "components.h"
#include "border_rendering.h"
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
};

enum class RenderPrimitiveType {
  Line,
  Border,
  Rectangle,
  RoundedRectangle,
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
  ShaderStart,
  ShaderEnd,
  BlendStart,
  BlendEnd,
  Ring,
  RingSegment,
  NineSlice,
  Custom
};

// Render primitive struct with union for different primitive data
struct RenderPrimitive {
  // A per-widget custom-draw callback. Receives the widget's final on-screen
  // rect and draws with the raw afterhours::draw_* primitives. Owned by the
  // widget's HasOnDraw component (below); a Custom command holds a pointer to
  // it so RenderPrimitive stays trivially destructible for the arena.
  using CustomDrawFn = std::function<void(RectangleType)>;

  struct DrawContext {
    RectangleType rect;
    float scale = 1.f;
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
      float thickness; // Line thickness for outline (0 = default thin line)
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } outline;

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
      int x;
      int y;
      int width;
      int height;
    } scissor;

    struct {
      graphics::ShaderType *shader;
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
    } nine_slice;

    struct {
      RectangleType rect;
      const CustomDrawContextFn *fn_ctx;
      const CustomDrawFn *fn;
      float scale;
    } custom;

    struct {
      RectangleType rect;
      float radius;
      std::bitset<4> corners;
      int segments;
    } rounded_clip;

    struct {
      RectangleType rect;
      float radius;
      std::bitset<4> corners;
      int segments;
      ::afterhours::BackdropBlur material;
      float opacity;
    } backdrop_blur;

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
    cmd.data.backdrop_blur.material = material;
    cmd.data.backdrop_blur.opacity = opacity;
    return cmd;
  }

  static RenderPrimitive shader_start(graphics::ShaderType *shader, int layer,
                                      EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::ShaderStart, layer, entity_id);
    cmd.data.shader.shader = shader;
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
                                    int layer, EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::NineSlice, layer, entity_id);
    cmd.data.nine_slice.rect = rect;
    cmd.data.nine_slice.texture = texture;
    cmd.data.nine_slice.left = left;
    cmd.data.nine_slice.top = top;
    cmd.data.nine_slice.right = right;
    cmd.data.nine_slice.bottom = bottom;
    cmd.data.nine_slice.tint = tint;
    return cmd;
  }

  static RenderPrimitive custom(const RectangleType &rect,
                                const CustomDrawFn *fn, int layer,
                                EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::Custom, layer, entity_id);
    cmd.data.custom.rect = rect;
    cmd.data.custom.fn_ctx = nullptr;
    cmd.data.custom.fn = fn;
    cmd.data.custom.scale = 1.f;
    return cmd;
  }

  static RenderPrimitive custom(const RectangleType &rect,
                                const CustomDrawContextFn *fn, float scale,
                                int layer, EntityID entity_id = -1) {
    RenderPrimitive cmd(RenderPrimitiveType::Custom, layer, entity_id);
    cmd.data.custom.rect = rect;
    cmd.data.custom.fn_ctx = fn;
    cmd.data.custom.fn = nullptr;
    cmd.data.custom.scale = scale;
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

// Render command buffer using arena allocation for zero-allocation rendering
class RenderCommandBuffer {
private:
  ArenaVector<RenderPrimitive> commands_;
  Arena *arena_;

  void log_arena_exhausted(const char *what, size_t bytes) {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true, std::memory_order_relaxed))
      log_error("render arena exhausted allocating {} ({} bytes); skipping "
                "text command",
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

  // Add a filled rectangle
  void add_rectangle(const RectangleType &rect, Color fill, int layer,
                     EntityID entity_id = -1, float rotation = 0.0f,
                     float rot_center_x = 0.f, float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::rectangle(
        rect, fill, layer, entity_id, rotation, rot_center_x, rot_center_y));
  }

  // Add a rounded rectangle
  void add_rounded_rectangle(const RectangleType &rect, Color fill,
                             float roundness, int segments,
                             const std::bitset<4> &corners, int layer,
                             EntityID entity_id = -1, float rotation = 0.0f,
                             float rot_center_x = 0.f,
                             float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::rounded_rectangle(
        rect, fill, roundness, segments, corners, layer, entity_id, rotation,
        rot_center_x, rot_center_y));
  }

  void add_border(RectangleType rect, Color color, float roundness, int segments,
                  std::bitset<4> corners, float thickness, int layer, EntityID id, BorderEdge edge = BorderEdge::All) {
    auto command = RenderPrimitive::rounded_rectangle_outline(
        rect, color, roundness, segments, corners, layer, id, thickness);
    command.type = RenderPrimitiveType::Border;
    command.data.outline.edge = edge;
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
                                     float rot_center_y = 0.f) {
    commands_.push_back(RenderPrimitive::rounded_rectangle_outline(
        rect, color, roundness, segments, corners, layer, entity_id,
        thickness, rotation, rot_center_x, rot_center_y));
  }

  // Add text with optional stroke and shadow
  void add_text(const RectangleType &rect, const std::string &text,
                const std::string &font_name, float font_size, Color color,
                TextAlignment alignment, int layer, EntityID entity_id = -1,
                const std::optional<TextStroke> &stroke = std::nullopt,
                const std::optional<TextShadow> &shadow = std::nullopt,
                float rotation = 0.0f, float rot_center_x = 0.0f,
                float rot_center_y = 0.0f, float letter_spacing = 0.0f) {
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

    // Shadow data
    cmd.data.text.has_shadow = shadow.has_value() && shadow->has_shadow();
    if (cmd.data.text.has_shadow) {
      cmd.data.text.shadow_offset_x = shadow->offset_x;
      cmd.data.text.shadow_offset_y = shadow->offset_y;
      cmd.data.text.shadow_color = shadow->color;
    }
    cmd.data.text.letter_spacing = letter_spacing;
  }

  void add_text_units(const RectangleType &rect, const TextUnitInstance *units, size_t count,
                      const std::string &font_name, int layer, EntityID entity_id = -1,
                      const std::optional<TextStroke> &stroke = std::nullopt,
                      const std::optional<TextShadow> &shadow = std::nullopt,
                      float rotation = 0.0f, float rot_center_x = 0.0f,
                      float rot_center_y = 0.0f, float letter_spacing = 0.0f) {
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
    cmd.data.text_units.has_shadow = shadow.has_value() && shadow->has_shadow();
    if (cmd.data.text_units.has_shadow) {
      cmd.data.text_units.shadow_offset_x = shadow->offset_x;
      cmd.data.text_units.shadow_offset_y = shadow->offset_y;
      cmd.data.text_units.shadow_color = shadow->color;
    }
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

  // Add a custom draw callback. `fn` must outlive the render pass (it lives on
  // the widget's HasOnDraw component). Executed in z-order at flush time.
  void add_custom(const RectangleType &rect,
                  const RenderPrimitive::CustomDrawFn *fn, int layer,
                  EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::custom(rect, fn, layer, entity_id));
  }

  void add_custom(const RectangleType &rect,
                  const RenderPrimitive::CustomDrawContextFn *fn, float scale,
                  int layer, EntityID entity_id = -1) {
    commands_.push_back(
        RenderPrimitive::custom(rect, fn, scale, layer, entity_id));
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

  void add_shader_start(graphics::ShaderType *shader, int layer, EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::shader_start(shader, layer, entity_id));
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
                      EntityID entity_id = -1) {
    commands_.push_back(RenderPrimitive::nine_slice(
        rect, texture, left, top, right, bottom, tint, layer, entity_id));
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
  };

  void render(const RenderCommandBuffer &buffer, FontManager &fonts) {
    statistics = {}; // Reset stats
    const auto &commands = buffer.commands();
    statistics.total_commands = commands.size();

    std::optional<std::array<int, 4>> active_clip;
    blend::Mode active_blend = blend::current();
    std::optional<graphics::ShaderType> active_shader;
    // Open rounded clips, with the scissor each suspended. A fresh target
    // starts unclipped, and the outer scissor is still the outer pass's.
    struct OpenClip {
      std::unique_ptr<RoundedClipScope> scope;
      std::optional<std::array<int, 4>> scissor;
    };
    std::vector<OpenClip> clips;
    size_t i = 0;
    while (i < commands.size()) {
      const auto &cmd = commands[i];
      capture::Scope attribute(cmd.entity_id, cmd.layer);

      switch (cmd.type) {
      case RenderPrimitiveType::Border: {
        const auto &border = cmd.data.outline;
        draw_uniform_border(border.rect, border.roundness, border.segments,
                            border.corners, border.thickness, border.color, border.edge);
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
        const auto &clip = cmd.data.rounded_clip;
        auto scope = std::make_unique<RoundedClipScope>(RoundedClipShape{
            clip.rect, clip.radius, clip.corners, clip.segments});
        if (scope->active()) {
          clips.push_back(OpenClip{std::move(scope), active_clip});
          active_clip.reset();
          active_blend = blend::current();
        } else {
          // No target: content draws square, and the matching end finds
          // no clip of its own to close.
          clips.push_back(OpenClip{nullptr, active_clip});
        }
        i++;
        break;
      }

      case RenderPrimitiveType::RoundedClipEnd: {
        if (!clips.empty()) {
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
                                 glass.segments},
                glass.material, glass.opacity))
          note_draw(true);
        active_blend = blend::current();
        i++;
        break;
      }

      case RenderPrimitiveType::ShaderStart: {
        auto *shader = cmd.data.shader.shader;
        if (!shader || shader->id == 0 ||
            (active_shader && active_shader->id == shader->id)) {
          i++;
          break;
        }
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
            commands[i + 1].data.shader.shader->id == active_shader->id) {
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
                        [](const OpenClip &c) { return c.scope != nullptr; })) {
          // Back to the layer's separate factors, not alpha: the rest of
          // the card would square its translucent alpha.
          set_blend_mode_separate(blend::Separate{});
          active_blend = blend::Mode::CustomSeparate;
        } else if (active_blend != blend::Mode::Alpha) {
          set_blend_mode(blend::Mode::Alpha);
          active_blend = blend::Mode::Alpha;
          statistics.blend_operations++;
        }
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

      case RenderPrimitiveType::Custom:
        if (cmd.data.custom.fn_ctx && *cmd.data.custom.fn_ctx) {
          (*cmd.data.custom.fn_ctx)(RenderPrimitive::DrawContext{
              cmd.data.custom.rect, cmd.data.custom.scale});
          note_draw();
        } else if (cmd.data.custom.fn && *cmd.data.custom.fn) {
          (*cmd.data.custom.fn)(cmd.data.custom.rect);
          note_draw();
        }
        i++;
        break;

      default:
        i++;
        break;
      }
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
#endif
  }

  [[nodiscard]] const Stats &stats() const { return statistics; }

private:
  Stats statistics;

  // A bind is the texture a draw samples; text draws bind the font texture.
  // Compiled out when profiling is off (same pattern as
  // render_counters::note_create), so disabled builds pay nothing per draw.
  void note_draw(bool binds_texture = false) {
#if AFTERHOURS_ENABLE_PROFILING
    ++statistics.draws;
    if (binds_texture) ++statistics.binds;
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
          draw_rectangle_rounded_lines(thickRect, rn, outline.segments,
                                       outline.color, outline.corners);
          note_draw();
        }
      } else {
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

    // Set font if specified
    if (cmd.data.text.font_name && cmd.data.text.font_name[0] != '\0') {
      fonts.set_active(cmd.data.text.font_name);
    }

    Font font = fonts.get_active_font();
    float fontSize = cmd.data.text.font_size;
    float spacing = 1.0f + cmd.data.text.letter_spacing;

    Vector2Type startPos = {cmd.data.text.rect.x, cmd.data.text.rect.y};

    // Vertically center text for all alignments
    {
      Vector2Type textSize =
          measure_text_utf8(font, cmd.data.text.text, fontSize, spacing);
      startPos.y = cmd.data.text.rect.y +
                   (cmd.data.text.rect.height - textSize.y) / 2.0f;

      if (cmd.data.text.alignment == TextAlignment::Center) {
        float centered_x =
            cmd.data.text.rect.x +
            (cmd.data.text.rect.width - textSize.x) / 2.0f;
        startPos.x = std::max(cmd.data.text.rect.x, centered_x);
      } else if (cmd.data.text.alignment == TextAlignment::Right) {
        float right_x =
            cmd.data.text.rect.x + cmd.data.text.rect.width - textSize.x;
        startPos.x = std::max(cmd.data.text.rect.x, right_x);
      }
    }

    // Get rotation parameters
    float rotation = cmd.data.text.rotation;
    float rot_cx = cmd.data.text.rot_center_x;
    float rot_cy = cmd.data.text.rot_center_y;

    // Draw shadow first
    if (cmd.data.text.has_shadow) {
      Vector2Type shadowPos = {startPos.x + cmd.data.text.shadow_offset_x,
                               startPos.y + cmd.data.text.shadow_offset_y};
      draw_text_ex(font, cmd.data.text.text, shadowPos, fontSize, spacing,
                   cmd.data.text.shadow_color, rotation, rot_cx, rot_cy);
      note_draw(true);
    }

    if (cmd.data.text.has_stroke) {
      text_stroke::draw(font, cmd.data.text.text, startPos, fontSize, spacing,
                         cmd.data.text.stroke_thickness, cmd.data.text.stroke_color,
                         rotation, rot_cx, rot_cy);
      note_draw(true);
    }

    // Draw main text
    draw_text_ex(font, cmd.data.text.text, startPos, fontSize, spacing,
                 cmd.data.text.color, rotation, rot_cx, rot_cy);
    note_draw(true);
  }

  void render_text_units(const RenderPrimitive &cmd, FontManager &fonts) {
    const auto &tu = cmd.data.text_units;
    if (!tu.units || tu.count == 0)
      return;
    if (tu.font_name && tu.font_name[0] != '\0')
      fonts.set_active(tu.font_name);
    Font font = fonts.get_active_font();
    const float spacing = 1.0f + tu.letter_spacing;
    for (size_t i = 0; i < tu.count; ++i) {
      const TextUnitInstance &u = tu.units[i];
      if (!u.text)
        continue;
      Vector2Type size = measure_text_utf8(font, u.text, u.font_size, spacing);
      Vector2Type pos{tu.rect.x + u.x, tu.rect.y + u.y + (tu.rect.height - size.y) / 2.0f};
      const float rotation = tu.rotation + u.rotation;
      const float center_x = u.rotation != 0.f ? pos.x + size.x / 2.f : tu.rot_center_x;
      const float center_y = u.rotation != 0.f ? pos.y + size.y / 2.f : tu.rot_center_y;
      if (tu.has_shadow) {
        draw_text_ex(font, u.text, {pos.x + tu.shadow_offset_x, pos.y + tu.shadow_offset_y},
                     u.font_size, spacing, tu.shadow_color, rotation, center_x, center_y);
        note_draw(true);
      }
      if (tu.has_stroke) {
        text_stroke::draw(font, u.text, pos, u.font_size, spacing, tu.stroke_thickness,
                          tu.stroke_color, rotation, center_x, center_y);
        note_draw(true);
      }
      draw_text_ex(font, u.text, pos, u.font_size, spacing, u.color, rotation,
                   center_x, center_y);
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
    draw_texture_npatch(cmd.data.nine_slice.texture, cmd.data.nine_slice.rect,
                        cmd.data.nine_slice.left, cmd.data.nine_slice.top,
                        cmd.data.nine_slice.right, cmd.data.nine_slice.bottom,
                        cmd.data.nine_slice.tint);
  }
};

// Global render arena for command buffering
// Reset at frame start, after previous frame's render is complete
inline Arena &get_render_arena() {
  static Arena arena(2 * 1024 * 1024); // 2MB for render commands
  return arena;
}

} // namespace ui
} // namespace afterhours
