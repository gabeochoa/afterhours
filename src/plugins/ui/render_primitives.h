#pragma once

#include "../../config.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

#include "../../memory/arena.h"
#include "render_types.h"

// The command buffer and the renderer that executes it, declared over
// render_types.h. Collecting text into an arena, batching, scissors,
// shaders, blends and the text, image, ring and nine-slice draws are
// bodies in render_primitives_impl.h, and capture, the render counters,
// profiling and the text effect rasteriser are only included there.
//
// The buffer's constructor and its size, empty, clear and commands
// accessors stay inline, with the renderer's stats and the rotation
// template. Everything that adds a command moved, thin forwards to a
// factory included, so a compiled unit that only collects commands does
// not parse the factories either.

namespace afterhours {
namespace ui {

// Render command buffer using arena allocation for zero-allocation rendering
class RenderCommandBuffer {
private:
  ArenaVector<RenderPrimitive> commands_;
  Arena *arena_;

  // Null when nothing needs a raster, and also when the arena is out of
  // room; the caller tells those apart by asking the effects.
  const TextEffectData *store_effects(const TextEffects &effects);

  void log_arena_exhausted(const char *what, size_t bytes);

public:
  explicit RenderCommandBuffer(Arena &arena, size_t initial_capacity = 512)
      : commands_(arena, initial_capacity), arena_(&arena) {}

  void add_line(Vector2Type start, Vector2Type end, float thickness,
                Color color, int layer, EntityID entity_id);

  // Add a filled rectangle
  void add_rectangle(const RectangleType &rect, Color fill, int layer,
                     EntityID entity_id = -1, float rotation = 0.0f,
                     float rot_center_x = 0.f, float rot_center_y = 0.f);

  void add_gradient_rectangle(
      const RectangleType &rect, Color from, Color to, bool horizontal,
      int layer, EntityID entity_id = -1, float rotation = 0.0f,
      float rot_center_x = 0.0f, float rot_center_y = 0.0f,
      float roundness = 0.0f, int segments = 8,
      const std::bitset<4> &corners = std::bitset<4>().reset(),
      std::span<const GradientStop> inner_stops = {});

  // Add a rounded rectangle
  void add_rounded_rectangle(const RectangleType &rect, Color fill,
                             float roundness, int segments,
                             const std::bitset<4> &corners, int layer,
                             EntityID entity_id = -1, float rotation = 0.0f,
                             float rot_center_x = 0.f,
                             float rot_center_y = 0.f);

  void add_border(RectangleType rect, Color color, float roundness, int segments,
                  std::bitset<4> corners, float thickness, int layer, EntityID id, BorderEdge edge = BorderEdge::All,
                  float rotation = 0.f, float rot_center_x = 0.f,
                  float rot_center_y = 0.f);

  // Add rectangle outline
  void add_rectangle_outline(const RectangleType &rect, Color color, int layer,
                             EntityID entity_id = -1, float thickness = 0.0f,
                             float rotation = 0.f, float rot_center_x = 0.f,
                             float rot_center_y = 0.f);

  // Add rounded rectangle outline
  void add_rounded_rectangle_outline(const RectangleType &rect, Color color,
                                     float roundness, int segments,
                                     const std::bitset<4> &corners, int layer,
                                     EntityID entity_id = -1,
                                     float thickness = 0.0f, float rotation = 0.f,
                                     float rot_center_x = 0.f,
                                     float rot_center_y = 0.f);

  // Add text with optional stroke and shadow
  void add_text(const RectangleType &rect, const std::string &text,
                const std::string &font_name, float font_size, Color color,
                TextAlignment alignment, int layer, EntityID entity_id = -1,
                const std::optional<TextStroke> &stroke = std::nullopt,
                const std::optional<TextShadow> &shadow = std::nullopt,
                float rotation = 0.0f, float rot_center_x = 0.0f,
                float rot_center_y = 0.0f, float letter_spacing = 0.0f,
                TextEffects effects = {});

  void add_text_units(const RectangleType &rect, const TextUnitInstance *units, size_t count,
                      const std::string &font_name, int layer, EntityID entity_id = -1,
                      const std::optional<TextStroke> &stroke = std::nullopt,
                      const std::optional<TextShadow> &shadow = std::nullopt,
                      float rotation = 0.0f, float rot_center_x = 0.0f,
                      float rot_center_y = 0.0f, float letter_spacing = 0.0f,
                      TextEffects effects = {});

  // Add image
  void add_image(const RectangleType &dest_rect,
                 const RectangleType &source_rect, TextureType texture,
                 Color tint, int layer, EntityID entity_id = -1,
                 int filter = -1, float rotation = 0.f,
                 float rot_center_x = 0.f, float rot_center_y = 0.f);

  // Add a custom draw callback. `fn` must outlive the render pass (it lives on
  // the widget's HasOnDraw component). Executed in z-order at flush time.
  void add_custom(const RectangleType &rect,
                  const RenderPrimitive::CustomDrawFn *fn, int layer,
                  EntityID entity_id = -1, float rotation = 0.f,
                  float rot_center_x = 0.f, float rot_center_y = 0.f);

  void add_custom(const RectangleType &rect,
                  const RenderPrimitive::CustomDrawContextFn *fn, float scale,
                  int layer, EntityID entity_id = -1, float rotation = 0.f,
                  float rot_center_x = 0.f, float rot_center_y = 0.f);

  // Add scissor start
  void add_scissor_start(int x, int y, int width, int height, int layer,
                         EntityID entity_id = -1);

  // Add scissor end
  void add_scissor_end(int layer, EntityID entity_id = -1);

  void add_shader_start(graphics::ShaderType *shader, int layer, EntityID entity_id = -1);

  void add_shader_end(int layer, EntityID entity_id = -1);

  void add_blend_start(blend::Mode mode, int layer, EntityID entity_id = -1);

  void add_blend_end(int layer, EntityID entity_id = -1);

  // Add ring (for circular progress background)
  void add_ring(float center_x, float center_y, float inner_radius,
                float outer_radius, int segments, Color color, int layer,
                EntityID entity_id = -1);

  // Add ring segment (for circular progress fill)
  void add_ring_segment(float center_x, float center_y, float inner_radius,
                        float outer_radius, float start_angle, float end_angle,
                        int segments, Color color, int layer,
                        EntityID entity_id = -1);

  // Add nine-slice border
  void add_nine_slice(const RectangleType &rect, TextureType texture, int left,
                      int top, int right, int bottom, Color tint, int layer,
                      EntityID entity_id = -1, float rotation = 0.f,
                      float rot_center_x = 0.f, float rot_center_y = 0.f);

  // By layer only: a type tiebreak would move scissors off what they clip.
  // Stable, so emission order still decides within a layer. Opt-in via
  // UIStylingDefaults::sort_draws_by_layer.
  void sort();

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

  void render(const RenderCommandBuffer &buffer, FontManager &fonts);

  [[nodiscard]] const Stats &stats() const { return statistics; }

private:
  Stats statistics;

  // A bind is the texture a draw samples; text draws bind the font texture.
  // Compiled out when profiling is off (same pattern as
  // render_counters::note_create), so disabled builds pay nothing per draw.
  void note_draw(bool binds_texture = false);

  // Find the end of a batch of commands with same type and layer
  static size_t find_batch_end(const ArenaVector<RenderPrimitive> &cmds,
                               size_t start);

  void render_rectangle_batch(const ArenaVector<RenderPrimitive> &cmds,
                              size_t start, size_t end);

  void render_rounded_rectangle_batch(const ArenaVector<RenderPrimitive> &cmds,
                                      size_t start, size_t end);

  void render_outline_batch(const ArenaVector<RenderPrimitive> &cmds,
                            size_t start, size_t end);

  void render_rounded_outline_batch(const ArenaVector<RenderPrimitive> &cmds,
                                    size_t start, size_t end);

  void render_text(const RenderPrimitive &cmd, FontManager &fonts);

  void render_text_units(const RenderPrimitive &cmd, FontManager &fonts);

  void render_image(const RenderPrimitive &cmd);

  void render_ring(const RenderPrimitive &cmd);

  void render_ring_segment(const RenderPrimitive &cmd);

  void render_nine_slice(const RenderPrimitive &cmd);
};

// Global render arena for command buffering
// Reset at frame start, after previous frame's render is complete
Arena &get_render_arena();

} // namespace ui
} // namespace afterhours

#ifndef AH_COMPILED
#include "render_primitives_impl.h"
#endif
