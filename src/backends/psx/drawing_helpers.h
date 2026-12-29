
#pragma once
#include "../../render_capture.h"
#include "../../draw_transform.h"
#include "../../rounded_rect.h"

#include "../../blend.h"
#include "../../texture_sampling.h"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "../../capture.h"
#include "../../low_level_state.h"
#include "../../developer.h"
#include "../../graphics_common.h"
#include "../../plugins/color.h"
#include "../../plugins/texture_manager.h"
#include "budget.h"
#include "font_helper.h"
#include "image_decode.h"
#include "../../warn_once.h"

namespace afterhours {

using DrawCall = capture::DrawnCall;

inline std::vector<DrawCall> &draw_calls() { return capture::calls(); }

inline void clear_draw_calls() { capture::clear(); }

inline const bool capture_always_on = (capture::enable(), true);

inline void draw_text_ex(const afterhours::Font, const char *text,
                         const Vector2Type position, const float font_size,
                         const float, const Color color, const float = 0.0f,
                         const float = 0.0f, const float = 0.0f) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
  psx::budget::add_primitives(text ? std::strlen(text) : 0);
}
inline void draw_text(const char *text, const float x, const float y,
                      const float font_size, const Color color) {
  capture::record("text", RectangleType{x, y, 0.f, font_size}, color,
                  text ? text : "");
  psx::budget::add_primitives(text ? std::strlen(text) : 0);
}
inline void draw_rectangle(const RectangleType rect, const Color color) {
  capture::record("rectangle", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_outline(const RectangleType rect,
                                   const Color color) {
  capture::record("rectangle_outline", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_outline(const RectangleType rect, const Color color,
                                   const float) {
  capture::record("rectangle_outline", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_rounded(const RectangleType rect, const float,
                                   const int, const Color color,
                                   const std::bitset<4> = std::bitset<4>().set()) {
  capture::record("rectangle_rounded", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_rounded_rotated(const RectangleType rect, const float,
                                           const int, const Color color,
                                           const std::bitset<4> = std::bitset<4>().set(),
                                           const float = 0.f) {
  capture::record("rectangle_rounded", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_rounded_lines(const RectangleType rect, const float,
                                         const int, const Color color,
                                         const std::bitset<4> = std::bitset<4>().set()) {
  capture::record("rectangle_rounded_lines", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                            const float, const int,
                                            const float, const Color color) {
  capture::record("rectangle_rounded_lines", rect, color);
  psx::budget::add_primitives(1);
}
inline void draw_rectangle_gradient_v(const RectangleType, const Color,
                                      const Color) {
  log_error("@notimplemented draw_rectangle_gradient_v");
}
inline void draw_rectangle_gradient_h(const RectangleType, const Color,
                                      const Color) {
  log_error("@notimplemented draw_rectangle_gradient_h");
}
inline void draw_rectangle_gradient_ex(const RectangleType, const Color,
                                       const Color, const Color, const Color) {
  log_error("@notimplemented draw_rectangle_gradient_ex");
}
inline void draw_circle_gradient(int, int, float, Color, Color) {
  log_error("@notimplemented draw_circle_gradient");
}
inline void draw_texture_npatch(const texture_manager::Texture,
                                const RectangleType, int, int, int, int,
                                const Color) {
  log_error("@notimplemented draw_texture_npatch");
}
inline void draw_ring_segment(float, float, float, float, float, float, int,
                              Color) {
  log_error("@notimplemented draw_ring_segment");
}
inline void draw_ring(float, float, float, float, int, Color) {
  log_error("@notimplemented draw_ring");
}
inline void draw_ring_lines(float centerX, float centerY, float,
                            float outerRadius, float, float, int,
                            Color color) {
  capture::record("ring_lines",
                  RectangleType{centerX - outerRadius, centerY - outerRadius,
                                2 * outerRadius, 2 * outerRadius},
                  color, "");
  psx::budget::add_primitives(2);
}
inline void draw_rectangle_pro(const RectangleType rect,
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
inline void draw_text_pro(const afterhours::Font, const char *text,
                          const Vector2Type position, const Vector2Type,
                          const float, const float font_size, const float,
                          const Color color) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
  psx::budget::add_primitives(text ? std::strlen(text) : 0);
}
inline void set_blend_mode(blend::Mode mode) {
  if (mode == blend::detail::current_mode())
    return;
  blend::detail::current_mode() = mode;
  blend::detail::transition_count()++;
  capture::record("blend", RectangleType{}, ColorType{});
}

inline void set_blend_mode_separate(const blend::Separate &separate) {
  if (blend::detail::current_mode() == blend::Mode::CustomSeparate &&
      blend::detail::current_separate() == separate)
    return;
  blend::detail::current_separate() = separate;
  blend::detail::current_mode() = blend::Mode::CustomSeparate;
  blend::detail::transition_count()++;
  capture::record("blend_separate", RectangleType{}, ColorType{});
}

struct blend_scope {
  blend::Mode previous;
  blend::Separate previous_separate;
  explicit blend_scope(blend::Mode mode)
      : previous(blend::current()),
        previous_separate(blend::current_separate()) {
    set_blend_mode(mode);
  }
  ~blend_scope() {
    if (previous == blend::Mode::CustomSeparate)
      set_blend_mode_separate(previous_separate);
    else
      set_blend_mode(previous);
  }
  blend_scope(const blend_scope &) = delete;
  blend_scope &operator=(const blend_scope &) = delete;
};

struct blend_separate_scope {
  blend::Mode previous;
  blend::Separate previous_separate;
  explicit blend_separate_scope(const blend::Separate &separate)
      : previous(blend::current()),
        previous_separate(blend::current_separate()) {
    set_blend_mode_separate(separate);
  }
  ~blend_separate_scope() {
    if (previous == blend::Mode::CustomSeparate)
      set_blend_mode_separate(previous_separate);
    else
      set_blend_mode(previous);
  }
  blend_separate_scope(const blend_separate_scope &) = delete;
  blend_separate_scope &operator=(const blend_separate_scope &) = delete;
};

inline void begin_shader_mode(graphics::ShaderType &) {}
inline void end_shader_mode() {}

inline void begin_scissor_mode(int x, int y, int w, int h) {
  draw_transform_detail::scissor() = std::array<int, 4>{x, y, w, h};
  log_error("@notimplemented begin_scissor_mode");
}
inline void end_scissor_mode() {
  draw_transform_detail::scissor().reset();
  log_error("@notimplemented end_scissor_mode");
}
inline void push_draw_transform(float scale, float x, float y) {
  draw_transform_detail::stack().push_back({scale, x, y, true});
}
inline void pop_draw_transform() {
  if (!draw_transform_detail::stack().empty())
    draw_transform_detail::stack().pop_back();
}
// No matrix to put back.
inline void resume_draw_transform() {}
// A texture mode can be left and returned to from anywhere here.
inline bool offscreen_detour_available() { return true; }
inline float current_target_scale() { return 1.f; }

inline void push_rotation(float, float, float) {
  log_error("@notimplemented push_rotation");
}
inline void pop_rotation() { log_error("@notimplemented pop_rotation"); }

namespace detail {
// No matrix to push: recorded draws keep their world coordinates.
inline void push_world_transform(Vector2Type, Vector2Type, float) {}
inline void pop_world_transform() {}
} // namespace detail
// No GPU to transform with, but capture still records where the draw
// landed, so a test can assert on a scaled subtree's box.
inline bool clip_masks_supported() { return false; }

inline void push_transform(const Transform2D &t,
                           std::span<const ClipMask> = {}) { detail_transform::push(t); }
inline void pop_transform() { detail_transform::pop(); }
inline void draw_line(int, int, int, int, Color) {
  log_error("@notimplemented draw_line");
}
inline void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                         Color color) {
  capture::record("line", RectangleType{start.x, start.y, end.x - start.x,
                                        end.y - start.y},
                  color, "");
  psx::budget::add_primitives(1);
  (void)thickness;
}
inline void draw_line_strip(Vector2Type *, int, Color) {
  log_error("@notimplemented draw_line_strip");
}
inline bool check_collision_point_line(Vector2Type point, Vector2Type p1,
                                       Vector2Type p2, float threshold) {
  const float dx = p2.x - p1.x, dy = p2.y - p1.y;
  const float len_sq = dx * dx + dy * dy;
  float t = len_sq > 0.f
                ? ((point.x - p1.x) * dx + (point.y - p1.y) * dy) / len_sq
                : 0.f;
  t = std::clamp(t, 0.f, 1.f);
  const float nx = p1.x + t * dx - point.x;
  const float ny = p1.y + t * dy - point.y;
  // Strict < matches raylib's CheckCollisionPointLine boundary.
  return nx * nx + ny * ny < threshold * threshold;
}
inline bool check_collision_recs(RectangleType a, RectangleType b) {
  return (a.x < b.x + b.width) && (a.x + a.width > b.x) &&
         (a.y < b.y + b.height) && (a.y + a.height > b.y);
}
inline RectangleType get_collision_rec(RectangleType a, RectangleType b) {
  if (!check_collision_recs(a, b))
    return RectangleType{0, 0, 0, 0};
  const float x1 = std::max(a.x, b.x);
  const float y1 = std::max(a.y, b.y);
  const float x2 = std::min(a.x + a.width, b.x + b.width);
  const float y2 = std::min(a.y + a.height, b.y + b.height);
  return RectangleType{x1, y1, x2 - x1, y2 - y1};
}
// Recorded as the circle's bounding box, the way circle_lines already is:
// a chart that marks its points with circles has nothing else for a test to
// read, and logging an error per point made this backend noisy enough
// that nobody would notice a real one.
inline void draw_circle(int center_x, int center_y, float radius, Color color) {
  capture::record("circle",
                  RectangleType{static_cast<float>(center_x) - radius,
                                static_cast<float>(center_y) - radius,
                                2 * radius, 2 * radius},
                  color, "");
  psx::budget::add_primitives(1);
}
inline void draw_circle_v(Vector2Type center, float radius, Color color) {
  // Recorded, like circle_lines: a stroked path joins its segments with
  // these, and an error per joint is not a backend answer.
  capture::record("circle",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
  psx::budget::add_primitives(1);
}
inline void draw_circle_lines(int, int, float, Color) {
  log_error("@notimplemented draw_circle_lines");
}
inline void draw_circle_lines_v(Vector2Type center, float radius,
                                Color color) {
  capture::record("circle_lines",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
  psx::budget::add_primitives(1);
}
inline void draw_circle_sector(Vector2Type, float, float, float, int, Color) {
  log_error("@notimplemented draw_circle_sector");
}
inline void draw_circle_sector_lines(Vector2Type, float, float, float, int,
                                     Color) {
  log_error("@notimplemented draw_circle_sector_lines");
}
inline void draw_ellipse(int, int, float, float, Color) {
  log_error("@notimplemented draw_ellipse");
}
inline void draw_ellipse_lines(int, int, float, float, Color) {
  log_error("@notimplemented draw_ellipse_lines");
}
inline void draw_quad(const Vector2Type (&)[4], Color) {
  psx::budget::add_primitives(1);
}
inline void draw_texture_quad(TextureType, const Vector2Type (&)[4], Color) {
  psx::budget::add_primitives(1);
}

inline void draw_triangle(Vector2Type a, Vector2Type b, Vector2Type c,
                          Color color) {
  const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x});
  const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
  capture::record("triangle", RectangleType{x0, y0, x1 - x0, y1 - y0}, color);
  psx::budget::add_primitives(1);
}
inline void draw_triangle_lines(Vector2Type a, Vector2Type b, Vector2Type c,
                                Color color) {
  draw_triangle(a, b, c, color);
}
namespace detail {
// The rounded-gradient tessellation already recorded itself as one
// gradient call; the budget still pays for its triangles.
inline void draw_vertex_colored_triangles(const Vector2Type *, const Color *,
                                          size_t count) {
  psx::budget::add_primitives(count / 3);
}
} // namespace detail
inline void draw_poly(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly");
}
inline void draw_poly_lines(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly_lines");
}
inline void draw_poly_lines_ex(Vector2Type, int, float, float, float, Color) {
  log_error("@notimplemented draw_poly_lines_ex");
}
inline void set_mouse_cursor(int) {}

namespace detail {
inline afterhours::Font &default_font_override() {
  static afterhours::Font font{};
  return font;
}
}

inline void set_default_font(afterhours::Font font) {
  detail::default_font_override() = font;
}
inline void clear_default_font() { detail::default_font_override() = {}; }
inline afterhours::Font get_default_font() {
  return detail::default_font_override();
}
inline afterhours::Font get_unset_font() { return get_default_font(); }

inline graphics::RenderTextureType load_render_texture(int w, int h) {
  graphics::RenderTextureType rt;
  rt.width = w;
  rt.height = h;
  const psx::budget::TextureAlloc alloc =
      psx::budget::alloc_render_target(w, h, "render texture");
  rt.budget_id = alloc.id;
  return rt;
}

inline void unload_render_texture(graphics::RenderTextureType &rt) {
  psx::budget::free_texture(rt.budget_id);
  rt = {};
}

inline bool begin_texture_mode(graphics::RenderTextureType &) {
  log_error("@notimplemented begin_texture_mode");
  return false;
}

inline void end_texture_mode() {
  log_error("@notimplemented end_texture_mode");
}

namespace graphics {
// Headless record-only clear, mirroring the none backend stub.
inline void clear_background(Color c) {
  capture::record("clear", RectangleType{0, 0, 0, 0}, c, "");
}
} // namespace graphics
inline bool draw_texture_rounded(TextureType, RectangleType, RectangleType,
                                 float, std::bitset<4>, Color, int = 12) {
  log_error("@notimplemented draw_texture_rounded");
  return false;
}
inline bool draw_render_texture_rounded(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType, float,
                                        std::bitset<4>, Color, int = 12) {
  log_error("@notimplemented draw_render_texture_rounded");
  return false;
}

inline bool draw_texture_rounded(TextureType, RectangleType, RectangleType,
                                 CornerShape, Color, int = 12) {
  log_error("@notimplemented draw_texture_rounded");
  return false;
}
inline bool draw_render_texture_rounded(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType,
                                        CornerShape, Color, int = 12) {
  log_error("@notimplemented draw_render_texture_rounded");
  return false;
}

inline bool draw_render_texture_polygon(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType,
                                        const std::vector<Vector2Type> &,
                                        Color) {
  log_error("@notimplemented draw_render_texture_polygon");
  return false;
}
inline bool draw_render_texture_polygon(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType,
                                        const std::vector<Vector2Type> &,
                                        const std::vector<Vector2Type> &,
                                        Vector2Type, Color) {
  log_error("@notimplemented draw_render_texture_polygon");
  return false;
}
inline bool blur_render_texture_region(const graphics::RenderTextureType &,
                                       const graphics::RenderTextureType &,
                                       RectangleType, RectangleType,
                                       Vector2Type, float = 1.f) {
  log_error("@notimplemented blur_render_texture_region");
  return false;
}
inline graphics::RenderTextureType *active_render_texture() { return nullptr; }

// No GPU to compile a program for, so no quad either. Said out loud rather
// than recorded as a draw that happened.
inline bool draw_shader_rect(graphics::ShaderType &, RectangleType, Color) {
  log_error("@notimplemented draw_shader_rect");
  return false;
}
inline bool draw_shader_texture(graphics::ShaderType &, TextureType,
                                RectangleType, RectangleType, Color) {
  log_error("@notimplemented draw_shader_texture");
  return false;
}

inline void copy_screen_to_render_texture(graphics::RenderTextureType &, RectangleType) {
  log_error("@notimplemented copy_screen_to_render_texture");
}

inline void draw_render_texture(const graphics::RenderTextureType &, float,
                                float, Color) {
  log_error("@notimplemented draw_render_texture");
}

inline void draw_texture_rec(TextureType, RectangleType source,
                             Vector2Type position, Color color) {
  capture::record("texture",
                  RectangleType{position.x, position.y, source.width,
                                source.height},
                  color);
  psx::budget::add_primitives(1);
}
inline void draw_texture_pro(TextureType, RectangleType, RectangleType dest,
                             Vector2Type, float, Color color) {
  capture::record("texture", dest, color);
  psx::budget::add_primitives(1);
}

inline bool capture_render_texture(const graphics::RenderTextureType &,
                                   const std::filesystem::path &) {
  log_error("@notimplemented capture_render_texture");
  return false;
}

inline std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &) {
  log_error("@notimplemented capture_render_texture_to_memory");
  return {};
}

inline std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &) { return std::nullopt; }

inline std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &) { return std::nullopt; }

inline std::vector<uint8_t> capture_screen_to_memory() {
  log_error("@notimplemented capture_screen_to_memory");
  return {};
}

inline constexpr int TEXTURE_FILTER_POINT = sampling::FILTER_POINT;
inline constexpr int TEXTURE_FILTER_BILINEAR = sampling::FILTER_BILINEAR;
inline constexpr int TEXTURE_FILTER_TRILINEAR = sampling::FILTER_TRILINEAR;
inline constexpr int TEXTURE_WRAP_REPEAT = 0;
inline constexpr int TEXTURE_WRAP_CLAMP = 1;
inline constexpr int TEXTURE_WRAP_MIRROR_REPEAT = 2;

inline TextureType make_budgeted_texture(int w, int h, const char *name) {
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

inline TextureType load_texture(const char *path) {
  int w = 0, h = 0, comp = 0;
  if (path == nullptr || !stbi_info(path, &w, &h, &comp)) {
    log_warn("psx load_texture: cannot read image header for '{}'",
             path ? path : "<null>");
    return TextureType{};
  }
  return make_budgeted_texture(w, h, path);
}

inline TextureType load_texture_from_rgba(const std::uint8_t *, int w, int h,
                                          int = TEXTURE_FILTER_TRILINEAR) {
  const std::string label =
      "<rgba " + std::to_string(w) + "x" + std::to_string(h) + ">";
  return make_budgeted_texture(w, h, label.c_str());
}

inline bool update_texture_rgba(TextureType, std::span<const uint8_t>,
                                std::optional<RectangleType> = std::nullopt) {
  log_error("@notimplemented update_texture_rgba (no console equivalent)");
  return false;
}

inline std::optional<RGBACapture>
read_texture_rgba(TextureType, std::optional<RectangleType> = std::nullopt,
                  bool = false) {
  log_error("@notimplemented read_texture_rgba (no console equivalent)");
  return std::nullopt;
}

inline void unload_texture(TextureType &tex) {
  psx::budget::free_texture(tex.budget_id);
  tex = TextureType{};
}

inline void gen_texture_mipmaps(TextureType &) {
  log_error("@notimplemented gen_texture_mipmaps (no console equivalent)");
}

inline void set_texture_filter(TextureType &, int) {
  log_error("@notimplemented set_texture_filter (no console equivalent)");
}

// The console has no mip chain to sample a stretched footprint from, so this
// refuses out loud instead of pretending.
inline void set_texture_anisotropy(TextureType &, int) {
  warn_once(0, "@notimplemented set_texture_anisotropy (no console equivalent)");
}
inline int texture_anisotropy(const TextureType &) { return 1; }
inline int texture_filter(const TextureType &) { return TEXTURE_FILTER_POINT; }

inline void set_texture_wrap(TextureType &, int) {}

inline void draw_fps(int, int) {}

inline TextureType load_texture(const char *path, TextureOptions) {
  return load_texture(path);
}
inline TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w,
                                          int h, TextureOptions options) {
  return load_texture_from_rgba(rgba, w, h, static_cast<int>(options.filter));
}
inline TextureOptions texture_options(const TextureType &) {
  return TextureOptions{false, TextureFilter::Bilinear, TextureWrap::Clamp};
}
inline int texture_mip_levels(const TextureType &) { return 1; }
inline std::uint64_t texture_mip_texels_built() { return 0; }

inline TextureType load_texture_with_color_key(const char *path, const Color,
                                               const Color, int) {
  return load_texture(path);
}

}
