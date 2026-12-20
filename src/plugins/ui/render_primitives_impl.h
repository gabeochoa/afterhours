#pragma once

// Collecting render commands into an arena and executing them in
// batches, with the text effect packing only those two need. Included
// by render_primitives.h in header-only mode, and by
// src/lib/render_primitives.cpp in compiled mode. The bodies are the
// ones that were in the header, in the same order, so the render loop
// still inlines its own batch helpers and its profiling counter at -O2
// and a disabled profiling build still pays nothing per draw.

#include "render_primitives.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>

#include "../../capture.h"
#include "../../render_counters.h"
#include "../profiling.h"
#include "../texture_manager.h"
#include "text_effects.h"

namespace afterhours::ui::detail {

AH_DEF TextEffectData pack_text_effects(const TextEffects &effects) {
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

AH_DEF TextEffects unpack_text_effects(const TextEffectData *packed,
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

} // namespace afterhours::ui::detail

namespace afterhours::ui {

AH_DEF const TextEffectData *RenderCommandBuffer::store_effects(const TextEffects &effects) {
  if (!effects.needs_raster())
    return nullptr;
  TextEffectData *out = arena_->create<TextEffectData>();
  if (out)
    *out = detail::pack_text_effects(effects);
  return out;
}

AH_DEF void RenderCommandBuffer::log_arena_exhausted(const char *what, size_t bytes) {
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true, std::memory_order_relaxed))
    log_error("render arena exhausted allocating {} ({} bytes); skipping "
              "that command",
              what, bytes);
}

AH_DEF void RenderCommandBuffer::add_line(Vector2Type start, Vector2Type end, float thickness,
              Color color, int layer, EntityID entity_id) {
  commands_.push_back(RenderPrimitive::line(start, end, thickness, color,
                                             layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_rectangle(const RectangleType &rect, Color fill, int layer,
                   EntityID entity_id, float rotation,
                   float rot_center_x, float rot_center_y) {
  commands_.push_back(RenderPrimitive::rectangle(
      rect, fill, layer, entity_id, rotation, rot_center_x, rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_gradient_rectangle(
    const RectangleType &rect, Color from, Color to, bool horizontal,
    int layer, EntityID entity_id, float rotation,
    float rot_center_x, float rot_center_y,
    float roundness, int segments,
    const std::bitset<4> &corners,
    std::span<const GradientStop> inner_stops) {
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
  commands_.push_back(RenderPrimitive::gradient_rectangle(
      rect, from, to, horizontal, layer, entity_id, rotation, rot_center_x,
      rot_center_y, roundness, segments, corners, copy,
      inner_stops.size()));
}

AH_DEF void RenderCommandBuffer::add_rounded_rectangle(const RectangleType &rect, Color fill,
                           float roundness, int segments,
                           const std::bitset<4> &corners, int layer,
                           EntityID entity_id, float rotation,
                           float rot_center_x,
                           float rot_center_y) {
  commands_.push_back(RenderPrimitive::rounded_rectangle(
      rect, fill, roundness, segments, corners, layer, entity_id, rotation,
      rot_center_x, rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_border(RectangleType rect, Color color, float roundness, int segments,
                std::bitset<4> corners, float thickness, int layer, EntityID id, BorderEdge edge,
                float rotation, float rot_center_x,
                float rot_center_y) {
  auto command = RenderPrimitive::rounded_rectangle_outline(
      rect, color, roundness, segments, corners, layer, id, thickness,
      rotation, rot_center_x, rot_center_y);
  command.type = RenderPrimitiveType::Border;
  command.data.outline.edge = edge;
  commands_.push_back(command);
}

AH_DEF void RenderCommandBuffer::add_rectangle_outline(const RectangleType &rect, Color color, int layer,
                           EntityID entity_id, float thickness,
                           float rotation, float rot_center_x,
                           float rot_center_y) {
  commands_.push_back(RenderPrimitive::rectangle_outline(
      rect, color, layer, entity_id, thickness, rotation, rot_center_x,
      rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_rounded_rectangle_outline(const RectangleType &rect, Color color,
                                   float roundness, int segments,
                                   const std::bitset<4> &corners, int layer,
                                   EntityID entity_id,
                                   float thickness, float rotation,
                                   float rot_center_x,
                                   float rot_center_y) {
  commands_.push_back(RenderPrimitive::rounded_rectangle_outline(
      rect, color, roundness, segments, corners, layer, entity_id,
      thickness, rotation, rot_center_x, rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_text(const RectangleType &rect, const std::string &text,
              const std::string &font_name, float font_size, Color color,
              TextAlignment alignment, int layer, EntityID entity_id,
              const std::optional<TextStroke> &stroke,
              const std::optional<TextShadow> &shadow,
              float rotation, float rot_center_x,
              float rot_center_y, float letter_spacing,
              TextEffects effects) {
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
  cmd.data.text.effects = store_effects(effects);
}

AH_DEF void RenderCommandBuffer::add_text_units(const RectangleType &rect, const TextUnitInstance *units, size_t count,
                    const std::string &font_name, int layer, EntityID entity_id,
                    const std::optional<TextStroke> &stroke,
                    const std::optional<TextShadow> &shadow,
                    float rotation, float rot_center_x,
                    float rot_center_y, float letter_spacing,
                    TextEffects effects) {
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

AH_DEF void RenderCommandBuffer::add_image(const RectangleType &dest_rect,
               const RectangleType &source_rect, TextureType texture,
               Color tint, int layer, EntityID entity_id,
               int filter, float rotation,
               float rot_center_x, float rot_center_y) {
  commands_.push_back(RenderPrimitive::image(dest_rect, source_rect, texture,
                                             tint, layer, entity_id, filter,
                                             rotation, rot_center_x,
                                             rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_custom(const RectangleType &rect,
                const RenderPrimitive::CustomDrawFn *fn, int layer,
                EntityID entity_id, float rotation,
                float rot_center_x, float rot_center_y) {
  commands_.push_back(RenderPrimitive::custom(
      rect, fn, layer, entity_id, rotation, rot_center_x, rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_custom(const RectangleType &rect,
                const RenderPrimitive::CustomDrawContextFn *fn, float scale,
                int layer, EntityID entity_id, float rotation,
                float rot_center_x, float rot_center_y) {
  commands_.push_back(RenderPrimitive::custom(rect, fn, scale, layer,
                                              entity_id, rotation,
                                              rot_center_x, rot_center_y));
}

AH_DEF void RenderCommandBuffer::add_scissor_start(int x, int y, int width, int height, int layer,
                       EntityID entity_id) {
  commands_.push_back(
      RenderPrimitive::scissor_start(x, y, width, height, layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_scissor_end(int layer, EntityID entity_id) {
  commands_.push_back(RenderPrimitive::scissor_end(layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_shader_start(graphics::ShaderType *shader, int layer, EntityID entity_id) {
  commands_.push_back(RenderPrimitive::shader_start(shader, layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_shader_end(int layer, EntityID entity_id) {
  commands_.push_back(RenderPrimitive::shader_end(layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_blend_start(blend::Mode mode, int layer, EntityID entity_id) {
  commands_.push_back(RenderPrimitive::blend_start(mode, layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_blend_end(int layer, EntityID entity_id) {
  commands_.push_back(RenderPrimitive::blend_end(layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_ring(float center_x, float center_y, float inner_radius,
              float outer_radius, int segments, Color color, int layer,
              EntityID entity_id) {
  commands_.push_back(RenderPrimitive::ring(center_x, center_y, inner_radius,
                                            outer_radius, segments, color,
                                            layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_ring_segment(float center_x, float center_y, float inner_radius,
                      float outer_radius, float start_angle, float end_angle,
                      int segments, Color color, int layer,
                      EntityID entity_id) {
  commands_.push_back(RenderPrimitive::ring_segment(
      center_x, center_y, inner_radius, outer_radius, start_angle, end_angle,
      segments, color, layer, entity_id));
}

AH_DEF void RenderCommandBuffer::add_nine_slice(const RectangleType &rect, TextureType texture, int left,
                    int top, int right, int bottom, Color tint, int layer,
                    EntityID entity_id, float rotation,
                    float rot_center_x, float rot_center_y) {
  commands_.push_back(RenderPrimitive::nine_slice(
      rect, texture, left, top, right, bottom, tint, layer, entity_id,
      rotation, rot_center_x, rot_center_y));
}

AH_DEF void RenderCommandBuffer::sort() {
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

AH_DEF void BatchedRenderer::render(const RenderCommandBuffer &buffer, FontManager &fonts) {
  text_effect::begin_frame();
  statistics = {}; // Reset stats
  const auto &commands = buffer.commands();
  statistics.total_commands = commands.size();

  std::optional<std::array<int, 4>> active_clip;
  blend::Mode active_blend = blend::current();
  std::optional<graphics::ShaderType> active_shader;
  size_t i = 0;
  while (i < commands.size()) {
    const auto &cmd = commands[i];
    capture::Scope attribute(cmd.entity_id, cmd.layer);

    switch (cmd.type) {
    case RenderPrimitiveType::Border: {
      const auto &border = cmd.data.outline;
      with_primitive_rotation(
          border.rect, border.rotation, border.rot_center_x,
          border.rot_center_y, [&] {
            draw_uniform_border(border.rect, border.roundness, border.segments,
                                border.corners, border.thickness,
                                border.color, border.edge);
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
        draw_rectangle_rounded_gradient(g.rect, g.roundness, g.segments,
                                        g.corners, g.from, g.to,
                                        g.horizontal);
      } else {
        GradientFill fill{g.from, g.to, g.horizontal};
        fill.inner_stops.assign(g.inner_stops,
                                g.inner_stops + g.inner_stop_count);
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
      if (active_blend != blend::Mode::Alpha) {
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
      with_primitive_rotation(
          cmd.data.custom.rect, cmd.data.custom.rotation,
          cmd.data.custom.rot_center_x, cmd.data.custom.rot_center_y, [&] {
            if (cmd.data.custom.fn_ctx && *cmd.data.custom.fn_ctx) {
              (*cmd.data.custom.fn_ctx)(RenderPrimitive::DrawContext{
                  cmd.data.custom.rect, cmd.data.custom.scale});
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

AH_DEF void BatchedRenderer::note_draw(bool binds_texture) {
#if AFTERHOURS_ENABLE_PROFILING
  ++statistics.draws;
  if (binds_texture) ++statistics.binds;
#else
  (void)binds_texture;
#endif
}

AH_DEF size_t BatchedRenderer::find_batch_end(const ArenaVector<RenderPrimitive> &cmds,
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

AH_DEF void BatchedRenderer::render_rectangle_batch(const ArenaVector<RenderPrimitive> &cmds,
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

AH_DEF void BatchedRenderer::render_rounded_rectangle_batch(const ArenaVector<RenderPrimitive> &cmds,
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

AH_DEF void BatchedRenderer::render_outline_batch(const ArenaVector<RenderPrimitive> &cmds,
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

AH_DEF void BatchedRenderer::render_rounded_outline_batch(const ArenaVector<RenderPrimitive> &cmds,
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

AH_DEF void BatchedRenderer::render_text(const RenderPrimitive &cmd, FontManager &fonts) {
  if (!cmd.data.text.text)
    return;
  if (cmd.data.text.font_name && cmd.data.text.font_name[0] != '\0')
    fonts.set_active(cmd.data.text.font_name);
  Font font = fonts.get_active_font();
  const float fontSize = cmd.data.text.font_size;
  const float spacing = 1.0f + cmd.data.text.letter_spacing;
  const TextEffects effects = detail::unpack_text_effects(
      cmd.data.text.effects, cmd.data.text.has_shadow,
      cmd.data.text.shadow_color, cmd.data.text.shadow_offset_x,
      cmd.data.text.shadow_offset_y);

  Vector2Type startPos = {cmd.data.text.rect.x, cmd.data.text.rect.y};
  Vector2Type textSize =
      measure_text_utf8(font, cmd.data.text.text, fontSize, spacing);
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
  const int layers = text_effect::draw_layers(
      font, cmd.data.text.text, startPos, fontSize, spacing,
      cmd.data.text.color, stroke, effects, cmd.data.text.rotation,
      cmd.data.text.rot_center_x, cmd.data.text.rot_center_y);
  for (int i = 0; i < layers; ++i)
    note_draw(true);
}

AH_DEF void BatchedRenderer::render_text_units(const RenderPrimitive &cmd, FontManager &fonts) {
  const auto &tu = cmd.data.text_units;
  if (!tu.units || tu.count == 0)
    return;
  if (tu.font_name && tu.font_name[0] != '\0')
    fonts.set_active(tu.font_name);
  Font font = fonts.get_active_font();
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
    const int layers = text_effect::draw_layers(
        font, u.text, pos, u.font_size, spacing, u.color, stroke, unit,
        rotation, center_x, center_y);
    for (int n = 0; n < layers; ++n)
      note_draw(true);
  }
}

AH_DEF void BatchedRenderer::render_image(const RenderPrimitive &cmd) {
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

AH_DEF void BatchedRenderer::render_ring(const RenderPrimitive &cmd) {
  draw_ring(cmd.data.ring.center_x, cmd.data.ring.center_y,
            cmd.data.ring.inner_radius, cmd.data.ring.outer_radius,
            cmd.data.ring.segments, cmd.data.ring.color);
}

AH_DEF void BatchedRenderer::render_ring_segment(const RenderPrimitive &cmd) {
  draw_ring_segment(
      cmd.data.ring_segment.center_x, cmd.data.ring_segment.center_y,
      cmd.data.ring_segment.inner_radius, cmd.data.ring_segment.outer_radius,
      cmd.data.ring_segment.start_angle, cmd.data.ring_segment.end_angle,
      cmd.data.ring_segment.segments, cmd.data.ring_segment.color);
}

AH_DEF void BatchedRenderer::render_nine_slice(const RenderPrimitive &cmd) {
  const auto &n = cmd.data.nine_slice;
  with_primitive_rotation(n.rect, n.rotation, n.rot_center_x,
                          n.rot_center_y, [&] {
                            draw_texture_npatch(n.texture, n.rect, n.left,
                                                n.top, n.right, n.bottom,
                                                n.tint);
                          });
}

AH_DEF Arena &get_render_arena() {
  static Arena arena(2 * 1024 * 1024); // 2MB for render commands
  return arena;
}

} // namespace afterhours::ui
