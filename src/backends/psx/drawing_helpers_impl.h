#pragma once

// stb_image here only: file header.

#include "drawing_helpers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "budget.h"
#include "image_decode.h"

namespace afterhours {


AH_DEF void draw_text_ex(const afterhours::Font, const char *text,
                         const Vector2Type position, const float font_size,
                         const float, const Color color, const float,
                         const float, const float) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
  psx::budget::add_primitives(text ? std::strlen(text) : 0);
}
AH_DEF void draw_text(const char *text, const float x, const float y,
                      const float font_size, const Color color) {
  capture::record("text", RectangleType{x, y, 0.f, font_size}, color,
                  text ? text : "");
  psx::budget::add_primitives(text ? std::strlen(text) : 0);
}
AH_DEF void draw_rectangle(const RectangleType rect, const Color color) {
  capture::record("rectangle", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_outline(const RectangleType rect,
                                   const Color color) {
  capture::record("rectangle_outline", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_outline(const RectangleType rect, const Color color,
                                   const float) {
  capture::record("rectangle_outline", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_rounded(const RectangleType rect, const float,
                                   const int, const Color color,
                                   const std::bitset<4>) {
  capture::record("rectangle_rounded", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_rounded_rotated(const RectangleType rect, const float,
                                           const int, const Color color,
                                           const std::bitset<4>, const float) {
  capture::record("rectangle_rounded", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_rounded_lines(const RectangleType rect, const float,
                                         const int, const Color color,
                                         const std::bitset<4>) {
  capture::record("rectangle_rounded_lines", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                            const float, const int,
                                            const float, const Color color) {
  capture::record("rectangle_rounded_lines", rect, color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_rectangle_gradient_v(const RectangleType, const Color,
                                      const Color) {
  log_error("@notimplemented draw_rectangle_gradient_v");
}
AH_DEF void draw_rectangle_gradient_h(const RectangleType, const Color,
                                      const Color) {
  log_error("@notimplemented draw_rectangle_gradient_h");
}
AH_DEF void draw_ring_lines(float centerX, float centerY, float,
                            float outerRadius, float, float, int,
                            Color color) {
  capture::record("ring_lines",
                  RectangleType{centerX - outerRadius, centerY - outerRadius,
                                2 * outerRadius, 2 * outerRadius},
                  color, "");
  psx::budget::add_primitives(2);
}
AH_DEF void draw_rectangle_pro(const RectangleType rect,
                               const Vector2Type origin, const float rotation,
                               const Color color) {
  const float rad = rotation * DEG2RAD;
  const float c = std::cos(rad), s = std::sin(rad);
  const Vector2Type local[4] = {{0.f, 0.f},
                                {rect.width, 0.f},
                                {rect.width, rect.height},
                                {0.f, rect.height}};
  float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
  for (const auto &pt : local) {
    const float dx = pt.x - origin.x, dy = pt.y - origin.y;
    const float x = rect.x + origin.x + dx * c - dy * s;
    const float y = rect.y + origin.y + dx * s + dy * c;
    min_x = std::min(min_x, x);
    min_y = std::min(min_y, y);
    max_x = std::max(max_x, x);
    max_y = std::max(max_y, y);
  }
  capture::record("rectangle_pro",
                  RectangleType{min_x, min_y, max_x - min_x, max_y - min_y},
                  color, "");
  psx::budget::add_primitives(1);
}
AH_DEF void draw_text_pro(const afterhours::Font, const char *text,
                          const Vector2Type position, const Vector2Type,
                          const float, const float font_size, const float,
                          const Color color) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
  psx::budget::add_primitives(text ? std::strlen(text) : 0);
}



AH_DEF void begin_shader_mode(graphics::ShaderType &) {}
AH_DEF void end_shader_mode() {}

AH_DEF void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                         Color color) {
  capture::record("line", RectangleType{start.x, start.y, end.x - start.x,
                                        end.y - start.y},
                  color, "");
  psx::budget::add_primitives(1);
  (void)thickness;
}
AH_DEF void draw_circle_lines_v(Vector2Type center, float radius,
                                Color color) {
  capture::record("circle_lines",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
  psx::budget::add_primitives(1);
}
AH_DEF void draw_quad(const Vector2Type (&)[4], Color) {
  psx::budget::add_primitives(1);
}
AH_DEF void draw_texture_quad(TextureType, const Vector2Type (&)[4], Color) {
  psx::budget::add_primitives(1);
}

AH_DEF void draw_triangle(Vector2Type a, Vector2Type b, Vector2Type c,
                          Color color) {
  const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x});
  const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
  capture::record("triangle", RectangleType{x0, y0, x1 - x0, y1 - y0}, color);
  psx::budget::add_primitives(1);
}
namespace detail {
// Budget still pays for triangles.
AH_DEF void draw_vertex_colored_triangles(const Vector2Type *, const Color *,
                                          size_t count) {
  psx::budget::add_primitives(count / 3);
}
}
AH_DEF void set_mouse_cursor(int) {}



AH_DEF graphics::RenderTextureType load_render_texture(int w, int h) {
  graphics::RenderTextureType rt;
  rt.width = w;
  rt.height = h;
  const psx::budget::TextureAlloc alloc =
      psx::budget::alloc_render_target(w, h, "render texture");
  rt.budget_id = alloc.id;
  return rt;
}

AH_DEF void unload_render_texture(graphics::RenderTextureType &rt) {
  psx::budget::free_texture(rt.budget_id);
  rt = {};
}






AH_DEF void draw_texture_rec(TextureType, RectangleType source,
                             Vector2Type position, Color color) {
  capture::record("texture",
                  RectangleType{position.x, position.y, source.width,
                                source.height},
                  color);
  psx::budget::add_primitives(1);
}
AH_DEF void draw_texture_pro(TextureType, RectangleType, RectangleType dest,
                             Vector2Type, float, Color color, int) {
  capture::record("texture", dest, color);
  psx::budget::add_primitives(1);
}



AH_DEF std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &) { return std::nullopt; }

AH_DEF std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &) { return std::nullopt; }



AH_DEF TextureType make_budgeted_texture(int w, int h, const char *name) {
  const psx::budget::TextureAlloc alloc =
      psx::budget::alloc_texture(w, h, name);
  if (psx::budget::config().strict && !alloc.ok)
    return TextureType{};
  TextureType tex;
  tex.width = static_cast<float>(w);
  tex.height = static_cast<float>(h);
  tex.budget_id = alloc.id;
  return tex;
}

AH_DEF TextureType load_texture(const char *path) {
  int w = 0, h = 0, comp = 0;
  if (path == nullptr || !stbi_info(path, &w, &h, &comp)) {
    log_warn("psx load_texture: cannot read image header for '{}'",
             path ? path : "<null>");
    return TextureType{};
  }
  return make_budgeted_texture(w, h, path);
}

AH_DEF TextureType load_texture_from_rgba(const std::uint8_t *, int w, int h,
                                          int) {
  const std::string label =
      "<rgba " + std::to_string(w) + "x" + std::to_string(h) + ">";
  return make_budgeted_texture(w, h, label.c_str());
}

AH_DEF bool update_texture_rgba(TextureType, std::span<const uint8_t>,
                                std::optional<RectangleType>) {
  log_error("@notimplemented update_texture_rgba (no console equivalent)");
  return false;
}

AH_DEF std::optional<RGBACapture>
read_texture_rgba(TextureType, std::optional<RectangleType>,
                  bool) {
  log_error("@notimplemented read_texture_rgba (no console equivalent)");
  return std::nullopt;
}

AH_DEF void unload_texture(TextureType &tex) {
  psx::budget::free_texture(tex.budget_id);
  tex = TextureType{};
}

AH_DEF void gen_texture_mipmaps(TextureType &) {
  log_error("@notimplemented gen_texture_mipmaps (no console equivalent)");
}

AH_DEF void set_texture_filter(TextureType &, int) {
  log_error("@notimplemented set_texture_filter (no console equivalent)");
}

AH_DEF void set_texture_wrap(TextureType &, int) {}

AH_DEF void draw_fps(int, int) {}

AH_DEF TextureType load_texture_with_color_key(const char *path, const Color,
                                               const Color, int) {
  return load_texture(path);
}

}
