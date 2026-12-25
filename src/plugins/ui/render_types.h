#pragma once

#include "../../config.h"

#include <bitset>
#include <cstddef>
#include <cstring>
#include <functional>
#include <type_traits>
#include <vector>

#include "../../blend.h"
#include "../../graphics_common.h"
#include "border_rendering.h"
#include "ui_core_components.h"


namespace afterhours {
namespace ui {

struct TextUnitInstance {
  const char *text;
  float x;
  float y;
  float font_size;
  Color color;
  float rotation = 0.f;
  // Plain fields: uninitialized arena.
  bool has_gradient = false;
  Color gradient_from{};
  Color gradient_to{};
  bool gradient_horizontal = true;
};

// Pointer only: union stays small.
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
  ShaderStart,
  ShaderEnd,
  BlendStart,
  BlendEnd,
  Ring,
  RingSegment,
  NineSlice,
  Custom
};

struct RenderPrimitive {
  // Pointer: primitive trivially destructible.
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
  EntityID entity_id = -1;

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
      float rotation; // degrees, clockwise, centre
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
      float thickness; // 0 = default thin
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } outline;

    struct {
      RectangleType rect;
      // Arena; empty for two-stop.
      const GradientStop *inner_stops;
      size_t inner_stop_count;
      Color from;
      Color to;
      float roundness;
      int segments;
      std::bitset<4> corners;
      bool horizontal;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } gradient;
    struct {
      RectangleType rect;
      const char *text; // arena memory
      const char *font_name;
      float font_size;
      Color color;
      TextAlignment alignment;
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
      float letter_spacing;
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
      int filter = -1; // -1 = texture's own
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
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } nine_slice;

    struct {
      RectangleType rect;
      const CustomDrawContextFn *fn_ctx;
      const CustomDrawFn *fn;
      float scale;
      float rotation;
      float rot_center_x;
      float rot_center_y;
    } custom;

    PrimitiveData() { std::memset(this, 0, sizeof(PrimitiveData)); }
  } data;

  RenderPrimitive()
      : type(RenderPrimitiveType::Rectangle), layer(0), entity_id(-1), data() {}

private:
  RenderPrimitive(RenderPrimitiveType t, int l, EntityID eid)
      : type(t), layer(l), entity_id(eid), data() {}

public:
  static RenderPrimitive line(Vector2Type start, Vector2Type end,
                              float thickness, Color color, int layer,
                              EntityID entity_id);

  static RenderPrimitive rectangle(const RectangleType &rect, Color fill,
                                   int layer, EntityID entity_id = -1,
                                   float rotation = 0.0f,
                                   float rot_center_x = 0.f,
                                   float rot_center_y = 0.f);

  static RenderPrimitive
  rounded_rectangle(const RectangleType &rect, Color fill, float roundness,
                    int segments, const std::bitset<4> &corners, int layer,
                    EntityID entity_id = -1, float rotation = 0.0f,
                    float rot_center_x = 0.f, float rot_center_y = 0.f);

  static RenderPrimitive rectangle_outline(const RectangleType &rect,
                                           Color color, int layer,
                                           EntityID entity_id = -1,
                                           float thickness = 0.0f,
                                           float rotation = 0.f,
                                           float rot_center_x = 0.f,
                                           float rot_center_y = 0.f);

  static RenderPrimitive
  rounded_rectangle_outline(const RectangleType &rect, Color color,
                            float roundness, int segments,
                            const std::bitset<4> &corners, int layer,
                            EntityID entity_id = -1, float thickness = 0.0f,
                            float rotation = 0.f, float rot_center_x = 0.f,
                            float rot_center_y = 0.f);

  // Inner stops must outlive pass.
  static RenderPrimitive gradient_rectangle(
      const RectangleType &rect, Color from, Color to, bool horizontal,
      int layer, EntityID entity_id = -1, float rotation = 0.0f,
      float rot_center_x = 0.0f, float rot_center_y = 0.0f,
      float roundness = 0.0f, int segments = 8,
      const std::bitset<4> &corners = std::bitset<4>().reset(),
      const GradientStop *inner_stops = nullptr, size_t inner_stop_count = 0);
  static RenderPrimitive image(const RectangleType &dest_rect,
                               const RectangleType &source_rect,
                               TextureType texture, Color tint, int layer,
                               EntityID entity_id = -1, int filter = -1,
                               float rotation = 0.f, float rot_center_x = 0.f,
                               float rot_center_y = 0.f);

  static RenderPrimitive scissor_start(int x, int y, int width, int height,
                                       int layer, EntityID entity_id = -1);

  static RenderPrimitive scissor_end(int layer, EntityID entity_id = -1);

  static RenderPrimitive shader_start(graphics::ShaderType *shader, int layer,
                                      EntityID entity_id = -1);

  static RenderPrimitive shader_end(int layer, EntityID entity_id = -1);

  static RenderPrimitive blend_start(blend::Mode mode, int layer,
                                     EntityID entity_id = -1);

  static RenderPrimitive blend_end(int layer, EntityID entity_id = -1);

  static RenderPrimitive ring(float center_x, float center_y,
                              float inner_radius, float outer_radius,
                              int segments, Color color, int layer,
                              EntityID entity_id = -1);

  static RenderPrimitive ring_segment(float center_x, float center_y,
                                      float inner_radius, float outer_radius,
                                      float start_angle, float end_angle,
                                      int segments, Color color, int layer,
                                      EntityID entity_id = -1);

  static RenderPrimitive nine_slice(const RectangleType &rect,
                                    TextureType texture, int left, int top,
                                    int right, int bottom, Color tint,
                                    int layer, EntityID entity_id = -1,
                                    float rotation = 0.f,
                                    float rot_center_x = 0.f,
                                    float rot_center_y = 0.f);

  static RenderPrimitive custom(const RectangleType &rect,
                                const CustomDrawFn *fn, int layer,
                                EntityID entity_id = -1,
                                float rotation = 0.f,
                                float rot_center_x = 0.f,
                                float rot_center_y = 0.f);

  static RenderPrimitive custom(const RectangleType &rect,
                                const CustomDrawContextFn *fn, float scale,
                                int layer, EntityID entity_id = -1,
                                float rotation = 0.f,
                                float rot_center_x = 0.f,
                                float rot_center_y = 0.f);
};

static_assert(std::is_trivially_destructible_v<RenderPrimitive>,
              "RenderPrimitive must be trivially destructible for ArenaVector");

// bg behind fill, fg on own primitives.
struct HasOnDraw : BaseComponent {
  RenderPrimitive::DrawCallback bg;
  RenderPrimitive::DrawCallback fg;
  // After whole subtree, unlike fg.
  RenderPrimitive::CustomDrawFn over;
};

// Two-stop fill allocates nothing.
struct GradientFill {
  Color from{0, 0, 0, 255};
  Color to{0, 0, 0, 255};
  bool horizontal = true;
  std::vector<GradientStop> inner_stops;

  std::vector<GradientStop> stops() const;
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
struct HasLine : BaseComponent {
  std::vector<LineStroke> lines;
};
using afterhours::gradient_lerp;

// Worst-case stop, not midpoint.
Color gradient_background_hint(const GradientFill &fill);
inline Color gradient_background_hint(Color from, Color to) {
  return gradient_background_hint(GradientFill{from, to});
}

inline Vector2Type line_point(const RectangleType &rect, Vector2Type normalized) {
  return Vector2Type{rect.x + normalized.x * rect.width,
                     rect.y + normalized.y * rect.height};
}

}
}

#ifndef AH_COMPILED
#include "render_types_impl.h"
#endif
