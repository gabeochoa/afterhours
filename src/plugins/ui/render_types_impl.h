#pragma once

// The render command factories, a gradient's stops, and the colour
// auto-contrast judges a gradient by. Included by render_types.h in
// header-only mode, and by src/lib/render_types.cpp in compiled mode.
// The bodies are the ones that were in render_primitives.h, in the same
// order.

#include "render_types.h"

#include <algorithm>

namespace afterhours::ui {

AH_DEF RenderPrimitive RenderPrimitive::line(Vector2Type start, Vector2Type end,
                            float thickness, Color color, int layer,
                            EntityID entity_id) {
  RenderPrimitive p(RenderPrimitiveType::Line, layer, entity_id);
  p.data.line = {start, end, thickness, color};
  return p;
}

AH_DEF RenderPrimitive RenderPrimitive::rectangle(const RectangleType &rect, Color fill,
                                 int layer, EntityID entity_id,
                                 float rotation,
                                 float rot_center_x,
                                 float rot_center_y) {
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

AH_DEF RenderPrimitive
RenderPrimitive::rounded_rectangle(const RectangleType &rect, Color fill, float roundness,
                  int segments, const std::bitset<4> &corners, int layer,
                  EntityID entity_id, float rotation,
                  float rot_center_x, float rot_center_y) {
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

AH_DEF RenderPrimitive RenderPrimitive::rectangle_outline(const RectangleType &rect,
                                         Color color, int layer,
                                         EntityID entity_id,
                                         float thickness,
                                         float rotation,
                                         float rot_center_x,
                                         float rot_center_y) {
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

AH_DEF RenderPrimitive
RenderPrimitive::rounded_rectangle_outline(const RectangleType &rect, Color color,
                          float roundness, int segments,
                          const std::bitset<4> &corners, int layer,
                          EntityID entity_id, float thickness,
                          float rotation, float rot_center_x,
                          float rot_center_y) {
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

AH_DEF RenderPrimitive RenderPrimitive::gradient_rectangle(
    const RectangleType &rect, Color from, Color to, bool horizontal,
    int layer, EntityID entity_id, float rotation,
    float rot_center_x, float rot_center_y,
    float roundness, int segments,
    const std::bitset<4> &corners,
    const GradientStop *inner_stops, size_t inner_stop_count) {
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

AH_DEF RenderPrimitive RenderPrimitive::image(const RectangleType &dest_rect,
                             const RectangleType &source_rect,
                             TextureType texture, Color tint, int layer,
                             EntityID entity_id, int filter,
                             float rotation, float rot_center_x,
                             float rot_center_y) {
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

AH_DEF RenderPrimitive RenderPrimitive::scissor_start(int x, int y, int width, int height,
                                     int layer, EntityID entity_id) {
  RenderPrimitive cmd(RenderPrimitiveType::ScissorStart, layer, entity_id);
  cmd.data.scissor.x = x;
  cmd.data.scissor.y = y;
  cmd.data.scissor.width = width;
  cmd.data.scissor.height = height;
  return cmd;
}

AH_DEF RenderPrimitive RenderPrimitive::scissor_end(int layer, EntityID entity_id) {
  return RenderPrimitive(RenderPrimitiveType::ScissorEnd, layer, entity_id);
}

AH_DEF RenderPrimitive RenderPrimitive::shader_start(graphics::ShaderType *shader, int layer,
                                    EntityID entity_id) {
  RenderPrimitive cmd(RenderPrimitiveType::ShaderStart, layer, entity_id);
  cmd.data.shader.shader = shader;
  return cmd;
}

AH_DEF RenderPrimitive RenderPrimitive::shader_end(int layer, EntityID entity_id) {
  return RenderPrimitive(RenderPrimitiveType::ShaderEnd, layer, entity_id);
}

AH_DEF RenderPrimitive RenderPrimitive::blend_start(blend::Mode mode, int layer,
                                   EntityID entity_id) {
  RenderPrimitive cmd(RenderPrimitiveType::BlendStart, layer, entity_id);
  cmd.data.blend.mode = mode;
  return cmd;
}

AH_DEF RenderPrimitive RenderPrimitive::blend_end(int layer, EntityID entity_id) {
  return RenderPrimitive(RenderPrimitiveType::BlendEnd, layer, entity_id);
}

AH_DEF RenderPrimitive RenderPrimitive::ring(float center_x, float center_y,
                            float inner_radius, float outer_radius,
                            int segments, Color color, int layer,
                            EntityID entity_id) {
  RenderPrimitive cmd(RenderPrimitiveType::Ring, layer, entity_id);
  cmd.data.ring.center_x = center_x;
  cmd.data.ring.center_y = center_y;
  cmd.data.ring.inner_radius = inner_radius;
  cmd.data.ring.outer_radius = outer_radius;
  cmd.data.ring.segments = segments;
  cmd.data.ring.color = color;
  return cmd;
}

AH_DEF RenderPrimitive RenderPrimitive::ring_segment(float center_x, float center_y,
                                    float inner_radius, float outer_radius,
                                    float start_angle, float end_angle,
                                    int segments, Color color, int layer,
                                    EntityID entity_id) {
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

AH_DEF RenderPrimitive RenderPrimitive::nine_slice(const RectangleType &rect,
                                  TextureType texture, int left, int top,
                                  int right, int bottom, Color tint,
                                  int layer, EntityID entity_id,
                                  float rotation,
                                  float rot_center_x,
                                  float rot_center_y) {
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

AH_DEF RenderPrimitive RenderPrimitive::custom(const RectangleType &rect,
                              const CustomDrawFn *fn, int layer,
                              EntityID entity_id,
                              float rotation,
                              float rot_center_x,
                              float rot_center_y) {
  RenderPrimitive cmd(RenderPrimitiveType::Custom, layer, entity_id);
  cmd.data.custom.rect = rect;
  cmd.data.custom.fn_ctx = nullptr;
  cmd.data.custom.fn = fn;
  cmd.data.custom.scale = 1.f;
  cmd.data.custom.rotation = rotation;
  cmd.data.custom.rot_center_x = rot_center_x;
  cmd.data.custom.rot_center_y = rot_center_y;
  return cmd;
}

AH_DEF RenderPrimitive RenderPrimitive::custom(const RectangleType &rect,
                              const CustomDrawContextFn *fn, float scale,
                              int layer, EntityID entity_id,
                              float rotation,
                              float rot_center_x,
                              float rot_center_y) {
  RenderPrimitive cmd(RenderPrimitiveType::Custom, layer, entity_id);
  cmd.data.custom.rect = rect;
  cmd.data.custom.fn_ctx = fn;
  cmd.data.custom.fn = nullptr;
  cmd.data.custom.scale = scale;
  cmd.data.custom.rotation = rotation;
  cmd.data.custom.rot_center_x = rot_center_x;
  cmd.data.custom.rot_center_y = rot_center_y;
  return cmd;
}

AH_DEF std::vector<GradientStop> GradientFill::stops() const {
  std::vector<GradientStop> out;
  out.reserve(inner_stops.size() + 2);
  out.push_back(GradientStop{0.f, from});
  out.insert(out.end(), inner_stops.begin(), inner_stops.end());
  out.push_back(GradientStop{1.f, to});
  return out;
}

AH_DEF Color gradient_background_hint(const GradientFill &fill) {
  Color darkest = fill.from, lightest = fill.from;
  float worst_light = colors::contrast_ratio(colors::UI_WHITE, fill.from);
  float worst_dark = colors::contrast_ratio(colors::UI_BLACK, fill.from);
  const auto consider = [&](Color color) {
    worst_light =
        std::min(worst_light, colors::contrast_ratio(colors::UI_WHITE, color));
    worst_dark =
        std::min(worst_dark, colors::contrast_ratio(colors::UI_BLACK, color));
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

} // namespace afterhours::ui
