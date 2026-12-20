#pragma once

// The backend drawing API, declared once.
//
// Every backend used to spell this surface out again underneath its own
// bodies: 3,033 lines of sokol, 1,629 of raylib, 694 of none and 492 of
// PSX, parsed by every translation unit that wanted to draw a rectangle.
// The signatures now live here, so the four backends have to agree about
// what a draw call is, and the bodies live in each backend's
// drawing_helpers_impl.h. Header-only, a backend header includes its impl
// at the bottom as it always effectively did. Under AH_COMPILED the impl
// is one library unit (src/lib/drawing.cpp, or drawing_sokol.mm where
// sokol is Objective-C++) and a game unit sees only this file. See
// docs/compiled_mode.md.
//
// What stayed inline is backend-agnostic and trivial: the blend scopes
// and the begin/end pair over them. A backend one-liner such as
// pop_rotation compiled anyway, because inlining it would put rlgl or
// sokol_gl back in this header, and the call it saves is next to a GPU
// batch call.
//
// A function a backend does not have is not declared for it rather than
// stubbed into existence: PSX has no MSAA render texture, no
// texture_is_usable and no begin/end blend pair. Defaults are the one
// place the surface grew, because they have to live somewhere single:
// the all-corners mask, a white nine-slice tint and a bilinear colour-key
// filter now apply on the backends that used to require the argument, and
// PSX draw_texture_pro accepts the filter argument every other backend
// has and ignores it.
//
// Font measurement and loading are not here. Font is a backend type and
// measure_text is a font body, so font_helper.h is included for the type
// and keeps its own move. The 3D drawing helpers are likewise still
// headers; this is the 2D surface the UI render path emits.

#include <bitset>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "config.h"

#include "blend.h"
#include "capture.h"
// The sokol font loaders only create the fontstash context when this is
// set, and the backend header used to set it on the way through. Drawing
// is what provides that context, so drawing says so before the font type.
#ifdef AFTER_HOURS_SOKOL
#define AFTERHOURS_FONT_HELPER_HAS_ENSURE 1
#endif
#include "font_helper.h"
#include "graphics_common.h"
#include "plugins/color.h"
#include "render_capture.h"

namespace afterhours {

#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
// These backends record draw calls rather than issuing them, which is how
// the library tests assert on rendering with no window and no GPU. One
// buffer for every backend (capture.h), so a test asks the same question
// whichever it built against, and recording does not wait for a caller to
// switch capture on: recording is the whole purpose here. That switch is
// an inline variable in this header on purpose. In compiled mode a unit
// that only includes the drawing headers still gets it, where a static
// initializer in the archive would only run if the linker pulled the
// drawing object in.
using DrawCall = capture::DrawnCall;

inline std::vector<DrawCall> &draw_calls() { return capture::calls(); }

inline void clear_draw_calls() { capture::clear(); }

inline const bool capture_always_on = (capture::enable(), true);
#endif

// Texture filters and wraps, in raylib's numbering where there is a raylib
// to agree with.
#ifdef AFTER_HOURS_USE_RAYLIB
inline constexpr int TEXTURE_FILTER_BILINEAR = raylib::TEXTURE_FILTER_BILINEAR;
inline constexpr int TEXTURE_FILTER_TRILINEAR =
    raylib::TEXTURE_FILTER_TRILINEAR;
inline constexpr int TEXTURE_WRAP_REPEAT = raylib::TEXTURE_WRAP_REPEAT;
inline constexpr int TEXTURE_WRAP_CLAMP = raylib::TEXTURE_WRAP_CLAMP;
inline constexpr int TEXTURE_WRAP_MIRROR_REPEAT =
    raylib::TEXTURE_WRAP_MIRROR_REPEAT;
#else
inline constexpr int TEXTURE_FILTER_BILINEAR = 1;
inline constexpr int TEXTURE_FILTER_TRILINEAR = 2;
inline constexpr int TEXTURE_WRAP_REPEAT = 0;
inline constexpr int TEXTURE_WRAP_CLAMP = 1;
inline constexpr int TEXTURE_WRAP_MIRROR_REPEAT = 2;
#endif

// --- Text ---

void draw_text_ex(const Font font, const char *text,
                  const Vector2Type position, const float font_size,
                  const float spacing, const Color color,
                  const float rotation = 0.0f, const float center_x = 0.0f,
                  const float center_y = 0.0f);

void draw_text(const char *text, const float x, const float y,
               const float font_size, const Color color);

void draw_text_pro(const Font font, const char *text,
                   const Vector2Type position, const Vector2Type origin,
                   const float rotation, const float font_size,
                   const float spacing, const Color color);

// The face for text drawn without one. Raylib defines these in its font
// helper, beside the bundled font it falls back to; the other backends
// define them with their drawing bodies.
void set_default_font(Font font);

void clear_default_font();

Font get_default_font();

Font get_unset_font();

// --- Rectangles ---

void draw_rectangle(const RectangleType rect, const Color color);

void draw_rectangle_outline(const RectangleType rect, const Color color);

void draw_rectangle_outline(const RectangleType rect, const Color color,
                            const float thickness);

void draw_rectangle_rounded(const RectangleType rect, const float roundness,
                            const int segments, const Color color,
                            const std::bitset<4> corners =
                                std::bitset<4>().set());

void draw_rectangle_rounded_rotated(const RectangleType rect,
                                    const float roundness, const int segments,
                                    const Color color,
                                    const std::bitset<4> corners,
                                    const float rotation);

void draw_rectangle_rounded_lines(const RectangleType rect,
                                  const float roundness, const int segments,
                                  const Color color,
                                  const std::bitset<4> corners =
                                      std::bitset<4>().set());

void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                     const float roundness, const int segments,
                                     const float thickness,
                                     const Color color);

void draw_rectangle_gradient_v(const RectangleType rect, const Color top,
                               const Color bottom);

void draw_rectangle_gradient_h(const RectangleType rect, const Color left,
                               const Color right);

void draw_rectangle_gradient_ex(const RectangleType rect, const Color tl,
                                const Color bl, const Color tr,
                                const Color br);

void draw_rectangle_pro(const RectangleType rect, const Vector2Type origin,
                        const float rotation, const Color color);

// --- Lines, circles and polygons ---

void draw_line(int x1, int y1, int x2, int y2, Color color);

void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                  Color color);

void draw_line_strip(Vector2Type *points, int point_count, Color color);

void draw_circle(int center_x, int center_y, float radius, Color color);

void draw_circle_v(Vector2Type center, float radius, Color color);

void draw_circle_lines(int center_x, int center_y, float radius, Color color);

void draw_circle_lines_v(Vector2Type center, float radius, Color color);

void draw_circle_sector(Vector2Type center, float radius, float start_angle,
                        float end_angle, int segments, Color color);

void draw_circle_sector_lines(Vector2Type center, float radius,
                              float start_angle, float end_angle, int segments,
                              Color color);

void draw_circle_gradient(int center_x, int center_y, float radius,
                          Color inner, Color outer);

void draw_ellipse(int center_x, int center_y, float radius_h, float radius_v,
                  Color color);

void draw_ellipse_lines(int center_x, int center_y, float radius_h,
                        float radius_v, Color color);

void draw_ring_segment(float center_x, float center_y, float inner_radius,
                       float outer_radius, float start_angle, float end_angle,
                       int segments, Color color);

void draw_ring(float center_x, float center_y, float inner_radius,
               float outer_radius, int segments, Color color);

void draw_ring_lines(float center_x, float center_y, float inner_radius,
                     float outer_radius, float start_angle, float end_angle,
                     int segments, Color color);

void draw_quad(const Vector2Type (&points)[4], Color color);

void draw_triangle(Vector2Type v1, Vector2Type v2, Vector2Type v3,
                   Color color);

void draw_triangle_lines(Vector2Type v1, Vector2Type v2, Vector2Type v3,
                         Color color);

void draw_poly(Vector2Type center, int sides, float radius, float rotation,
               Color color);

void draw_poly_lines(Vector2Type center, int sides, float radius,
                     float rotation, Color color);

void draw_poly_lines_ex(Vector2Type center, int sides, float radius,
                        float rotation, float line_thick, Color color);

void draw_fps(int x, int y);

namespace detail {

// Triangles whose vertices carry their own colours, which is what an
// exact gradient is made of. Count is vertices, not triangles.
void draw_vertex_colored_triangles(const Vector2Type *points,
                                   const Color *colors, size_t count);

} // namespace detail

// --- Blend, shader, scissor and rotation state ---

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
// Hand the separate factors to the GPU. set_blend_mode_separate is the
// call with the bookkeeping in it.
void apply_blend_separate(const blend::Separate &separate);
#endif

void set_blend_mode(blend::Mode mode);

void set_blend_mode_separate(const blend::Separate &separate);

// Restores the previous mode, so a scope inside a matching one is free.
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

#ifndef AFTER_HOURS_USE_PSX
// The raylib-style begin/end pair over set_blend_mode; blend_scope is the
// RAII form and the one to prefer. End restores Alpha.
inline void begin_blend_mode(blend::Mode mode) { set_blend_mode(mode); }

inline void end_blend_mode() { set_blend_mode(blend::Mode::Alpha); }
#endif

void begin_shader_mode(graphics::ShaderType &shader);

void end_shader_mode();

void begin_scissor_mode(int x, int y, int width, int height);

void end_scissor_mode();

void push_rotation(float center_x, float center_y, float rotation);

void pop_rotation();

void set_mouse_cursor(int cursor_id);

// --- Collision queries the backends answer ---

bool check_collision_point_line(Vector2Type point, Vector2Type p1,
                                Vector2Type p2, float threshold);

bool check_collision_recs(RectangleType a, RectangleType b);

RectangleType get_collision_rec(RectangleType a, RectangleType b);

// --- Render textures and capture ---

graphics::RenderTextureType load_render_texture(int w, int h);

#ifndef AFTER_HOURS_USE_PSX
graphics::RenderTextureType load_render_texture_with_samples(int w, int h,
                                                             int samples);

graphics::RenderTextureType load_msaa_render_texture(int w, int h,
                                                     int samples);
#endif

void unload_render_texture(graphics::RenderTextureType &rt);

void begin_texture_mode(graphics::RenderTextureType &rt);

void end_texture_mode();

void copy_screen_to_render_texture(graphics::RenderTextureType &dst,
                                   RectangleType src);

void draw_render_texture(const graphics::RenderTextureType &rt, float x,
                         float y, Color tint);

bool capture_render_texture(const graphics::RenderTextureType &rt,
                            const std::filesystem::path &path);

std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &rt);

std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &rt);

std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &rt);

std::vector<uint8_t> capture_screen_to_memory();

#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
namespace graphics {

// Record-only clear. A real backend clears through graphics.h, whose
// clear_background takes anything colour-shaped.
void clear_background(Color c);

} // namespace graphics
#endif

// --- Textures ---

TextureType load_texture(const char *path);

#ifndef AFTER_HOURS_USE_PSX
// Whether a texture created now would have a GPU context to live in.
bool texture_is_usable();
#endif

TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w, int h,
                                   int filter = TEXTURE_FILTER_BILINEAR);

bool update_texture_rgba(TextureType texture,
                         std::span<const uint8_t> rgba,
                         std::optional<RectangleType> rect = std::nullopt);

std::optional<RGBACapture>
read_texture_rgba(TextureType texture,
                  std::optional<RectangleType> rect = std::nullopt,
                  bool flip = false);

void unload_texture(TextureType &texture);

void gen_texture_mipmaps(TextureType &texture);

void set_texture_filter(TextureType &texture, int filter);

void set_texture_wrap(TextureType &texture, int wrap);

TextureType load_texture_with_color_key(const char *path, const Color key,
                                        const Color replacement,
                                        int filter = TEXTURE_FILTER_BILINEAR);

void draw_texture_rec(TextureType tex, RectangleType src, Vector2Type pos,
                      Color tint);

// A negative filter leaves the texture's own filter alone.
void draw_texture_pro(TextureType tex, RectangleType src, RectangleType dest,
                      Vector2Type origin, float rotation, Color tint,
                      int filter = -1);

void draw_texture_quad(TextureType tex, const Vector2Type (&points)[4],
                       Color tint);

// A 9-slice texture stretched to fill dest: the corners keep their size,
// the edges stretch along one axis and the centre both ways.
void draw_texture_npatch(const TextureType tex, const RectangleType dest,
                         int left, int top, int right, int bottom,
                         const Color tint = Color{255, 255, 255, 255});

#ifdef AFTER_HOURS_SOKOL
// Sokol-only, because the callers are: effects.h blurs through the
// textured quad, and the text effects upload their own pixels. The
// pipeline, shader sources and sampler caches behind them stayed in the
// impl, along with every sgl and sg type.

void draw_circle_filled(float cx, float cy, float radius, Color color);

// The image a readback should copy, which is the resolve image where the
// target is multisampled.
uint32_t render_texture_capture_image_id(const graphics::RenderTextureType &rt);

// Textured quad with the blur weights; direction (0,0) copies exactly.
struct TexturedQuadParams {
  float direction[2];
  float dst_pos[2];
  float dst_size[2];
  float dst_extent[2];
  float src_pos[2];
  float src_size[2];
};

bool textured_quad_render_texture(const graphics::RenderTextureType &src,
                                  const graphics::RenderTextureType &dst,
                                  const TexturedQuadParams &params);

bool blur_render_texture(const graphics::RenderTextureType &src,
                         const graphics::RenderTextureType &dst, float dir_x,
                         float dir_y);

namespace metal_texture_detail {

std::vector<std::vector<unsigned char>>
build_mip_chain(const unsigned char *rgba, int w, int h);

TextureType load_texture_from_pixels(const unsigned char *rgba, int w, int h,
                                     int filter = TEXTURE_FILTER_BILINEAR,
                                     bool dynamic = false);

} // namespace metal_texture_detail
#endif

#ifdef AFTER_HOURS_USE_PSX
// A texture that has paid for its VRAM. Strict budgets return an empty
// texture for an allocation that did not fit.
TextureType make_budgeted_texture(int w, int h, const char *name);
#endif

// The low-level backend bodies (detail_lowlevel::backend_*) are defined
// beside these and declared in low_level_state.h, which is where their
// state already lived. PSX has none, as it had none before.

} // namespace afterhours
