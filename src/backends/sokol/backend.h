// vendor/afterhours/src/graphics/metal_backend.h
// Sokol backend -- satisfies PlatformBackend concept.
//
// To use: #define AFTER_HOURS_USE_METAL or AFTER_HOURS_USE_VULKAN
// (instead of AFTER_HOURS_USE_RAYLIB)
// Requires: sokol headers vendored in vendor/sokol/

#pragma once

#include "../../config.h"

#ifdef AFTER_HOURS_SOKOL

#include "../../blend.h"
#include "../../file_drop.h"
#include "../../graphics_common.h"
#include "../../logging.h"
#include "../../warn_once.h"
#include "../../window_events.h"

// The implementation must be compiled in exactly one .cpp/.mm file
// with SOKOL_IMPL defined before including these headers.
// We use SOKOL_NO_ENTRY so we call sapp_run() ourselves from run().
#ifndef SOKOL_NO_ENTRY
#define SOKOL_NO_ENTRY
#endif

// Sokol headers — resolved via -isystem vendor/afterhours/vendor/
#include <sokol/sokol_app.h>
#include <sokol/sokol_gfx.h>
#include <sokol/sokol_glue.h>
#include <sokol/sokol_log.h>
#include <sokol/sokol_time.h>

// 2D drawing (immediate-mode GL-style API on top of sokol_gfx)
#include <sokol/sokol_gl.h>

// Font rendering (fontstash + sokol integration)
#include <fontstash/fontstash.h>
#include <sokol/sokol_fontstash.h>
// Image decoding + the impl-TU sentinel (referenced from run() below so a
// missing SOKOL_IMPL translation unit produces a self-describing link error).
#include "image_decode.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <optional>
#include <utility>
#include <string>
#include <unordered_map>
#include <vector>

#define AFTERHOURS_FONT_HELPER_HAS_ENSURE 1
#include "font_helper.h"
#include "metal_state.h"

// Offscreen render-texture helpers are defined later in
// backends/sokol/drawing_helpers.h — but that header pulls in graphics.h (hence
// this file) *before* it defines them, so forward-declare the few the headless
// frame path needs here. Any TU that odr-uses the headless branches also
// includes drawing_helpers.h (it renders UI), so the definitions are present.
namespace afterhours {
graphics::RenderTextureType load_render_texture(int w, int h);
graphics::RenderTextureType load_render_texture_with_samples(int w, int h,
                                                             int samples);
graphics::RenderTextureType load_msaa_render_texture(int w, int h, int samples);
void unload_render_texture(graphics::RenderTextureType &rt);
bool begin_texture_mode(graphics::RenderTextureType &rt);
void end_texture_mode();
bool begin_readable_window_frame();
bool present_readable_window_frame();
void unload_readable_window_frame();
struct TextureModeFrame;
std::vector<TextureModeFrame> &texture_mode_stack();
} // namespace afterhours

#ifdef AFTER_HOURS_USE_METAL
extern "C" void metal_set_window_size(int width, int height);
extern "C" void metal_set_window_min_size(int width, int height);
extern "C" bool metal_window_resize_pending(void);
extern "C" void metal_install_live_resize_draw(void);
#endif

// Implemented in capture_impl.h (the SOKOL_IMPL Objective-C++ TU), which is
// only compiled under SOKOL_METAL. Declare under the same condition so web
// (SOKOL_GLES3) builds never reference Metal symbols.
#if defined(SOKOL_METAL)
extern "C" const void *metal_create_system_device(void);
extern "C" bool metal_check_shader_source(const char *source, char **error);
#ifdef SOKOL_METAL
extern "C" void metal_install_first_frame_early_draw(void);
extern "C" bool metal_should_draw_first_frame_early(bool has_view,
                                                    bool already_drawn);
extern "C" int metal_first_frame_early_draw_count(void);
extern "C" int metal_first_frame_early_attempt_count(void);
extern "C" void metal_reset_first_frame_early_draw(void);
#endif
extern "C" bool metal_capture_render_texture(uint32_t color_img_id, int width,
                                             int height, const char *path);
extern "C" void metal_install_gesture_monitor(void);
#endif

// Implemented in vulkan_device.h (the SOKOL_IMPL TU), headless device only.
#ifdef AFTER_HOURS_USE_VULKAN
extern "C" bool vulkan_create_headless_environment(sg_vulkan_environment *out);
extern "C" void vulkan_destroy_headless_environment();
#endif

// Implemented in capture_vulkan.h (the SOKOL_IMPL TU).
#ifdef AFTER_HOURS_USE_VULKAN
extern "C" bool vulkan_capture_render_texture(uint32_t color_img_id, int width,
                                              int height, const char *path);
#endif

// One R8 atlas, allocated once at init and never grown. 2048 is 4 MB and fits
// four faces at fourteen sizes over ASCII with room to spare; CJK or a
// font-size slider will want more.
#ifndef AFTERHOURS_FONT_ATLAS_SIZE
#define AFTERHOURS_FONT_ATLAS_SIZE 2048
#endif

namespace afterhours::graphics {

namespace metal_detail {

// ── Rendering pass action (local to metal_backend) ──
inline sg_pass_action g_pass_action{};
inline int g_camera_mode_depth = 0;
inline uint32_t g_next_shader_id = 1;
struct ShaderRecord {
  bool is_ps1_post = false;
  bool is_blur = false;
  // A fragment program the app wrote (shader_source.h). Pipelines are per
  // blend state and target format, made on first draw into each, because a
  // pipeline sokol accepted for the swapchain is not one it accepts for a
  // supersampled or MSAA target.
  sg_shader user_shader{};
  bool sampled_texture = false;
  std::unordered_map<std::string, sg_pipeline> pipelines;
  std::string label;
  // The declared uniform block and its bytes, zero until written. A draw
  // snapshots the bytes, so setting a uniform between two quads in one
  // pass gives each quad its own.
  std::vector<ShaderUniformField> uniforms;
  std::vector<std::uint8_t> uniform_bytes;
  std::uint32_t bound_view = 0;
  std::uint32_t bound_sampler = 0;
  float resolution[2] = {0.0f, 0.0f};
  float direction[2] = {0.0f, 0.0f};
  [[nodiscard]] bool user() const { return user_shader.id != 0; }
};
// MetalPlatformAPI's SHADER_UNIFORM_* numbering, which is raylib's.
inline std::optional<ShaderUniformKind> kind_for_uniform_type(int type) {
  switch (type) {
  case 0: return ShaderUniformKind::Float;
  case 1: return ShaderUniformKind::Vec2;
  case 2: return ShaderUniformKind::Vec3;
  case 3: return ShaderUniformKind::Vec4;
  case 4: return ShaderUniformKind::Int;
  case 5: return ShaderUniformKind::IVec2;
  case 6: return ShaderUniformKind::IVec3;
  case 7: return ShaderUniformKind::IVec4;
  case 8: return ShaderUniformKind::Sampler2D;
  default: return {};
  }
}

inline ShaderUniformField *uniform_at(ShaderRecord &rec, int location) {
  const int index = location - 1;
  if (index < 0 || index >= static_cast<int>(rec.uniforms.size()))
    return nullptr;
  return &rec.uniforms[static_cast<std::size_t>(index)];
}

inline void write_uniform(ShaderRecord &rec, int location, const void *value,
                          int uniform_type, int count) {
  ShaderUniformField *field = uniform_at(rec, location);
  if (!field) {
    log_error("set_shader_value: '{}' has no uniform at location {}",
              rec.label, location);
    return;
  }
  const auto kind = kind_for_uniform_type(uniform_type);
  if (!kind || *kind != field->kind) {
    log_error("set_shader_value: '{}.{}' was declared as another kind than "
              "uniform type {}",
              rec.label, field->name, uniform_type);
    return;
  }
  if (field->kind == ShaderUniformKind::Sampler2D) {
    log_error("set_shader_value: '{}.{}' is a texture; "
              "set_shader_value_texture binds it",
              rec.label, field->name);
    return;
  }
  if (count <= 0 || count > field->count) {
    log_error("set_shader_value: '{}.{}' holds {}, handed {}", rec.label,
              field->name, field->count, count);
    return;
  }
  const std::size_t packed = shader_uniform_detail::packed_size(field->kind);
  const std::size_t stride = shader_uniform_detail::stride(field->kind);
  const auto *src = static_cast<const std::uint8_t *>(value);
  for (int i = 0; i < count; ++i) {
    std::uint8_t *dst =
        rec.uniform_bytes.data() + field->offset + stride * i;
    // Zeroed first: a vec3's fourth word is padding the program may still
    // read as part of a float3 load, and stale bytes there are a colour
    // nobody chose.
    std::memset(dst, 0, stride);
    std::memcpy(dst, src + packed * i, packed);
  }
}

inline std::unordered_map<uint32_t, ShaderRecord> g_shaders;
inline uint32_t g_active_shader_id = 0;

// The compiler's own words from the last shader load that failed. sokol
// hands Metal's message to its logger and returns only a failed resource,
// so the logger below keeps what it said while a load is listening; an
// in-app editor cannot show "shader creation failed" to the person who
// just typed the shader.
inline std::string g_last_shader_error;
inline std::string *g_sokol_log_capture = nullptr;

inline void sokol_logger(const char *tag, uint32_t log_level,
                         uint32_t log_item, const char *message,
                         uint32_t line_nr, const char *filename,
                         void *user_data) {
  if (g_sokol_log_capture && message && *message) {
    if (!g_sokol_log_capture->empty())
      *g_sokol_log_capture += "\n";
    *g_sokol_log_capture += message;
  }
  slog_func(tag, log_level, log_item, message, line_nr, filename, user_data);
}

// sg_commit, and the sokol_gl rewind that comes with it: the layer counter
// in metal_state.h counts layers in one commit's command lists.
inline void commit_frame() {
  sg_commit();
  g_sgl_layer = 0;
  g_pass_first_layer = 0;
  g_pending_direct_draws.clear();
}

inline void begin_pass_layers() {
  g_pass_first_layer = g_sgl_layer;
  sgl_layer(g_sgl_layer);
  g_pass_scissor.reset();
}

// A direct draw's viewport and scissor, from what was in force when it was
// queued. The sokol_gl layer before it may have left either anywhere.
inline void apply_pass_viewport(
    const ActivePass &pass,
    const std::optional<std::array<int, 4>> &scissor) {
  sg_apply_viewport(0, 0, pass.physical_w, pass.physical_h, true);
  if (scissor)
    sg_apply_scissor_rect((*scissor)[0], (*scissor)[1], (*scissor)[2],
                          (*scissor)[3], true);
  else
    sg_apply_scissor_rect(0, 0, pass.physical_w, pass.physical_h, true);
}

inline void queue_direct_draw(std::function<void()> draw) {
  // Text is still in fontstash until this; it belongs to the layer that is
  // about to close, under the direct draw rather than over it.
  if (g_fons_ctx)
    sfons_flush(g_fons_ctx);
  g_pending_direct_draws.push_back(
      PendingDirectDraw{sgl_get_context().id, g_sgl_layer, std::move(draw)});
  sgl_layer(++g_sgl_layer);
}

// Everything the active pass recorded, in paint order. Callers end the pass
// straight after, so the layer advances past this pass's commands.
inline void flush_pass_draws() {
  if (g_fons_ctx)
    sfons_flush(g_fons_ctx);
  const sgl_context ctx = sgl_get_context();
  for (int layer = g_pass_first_layer; layer <= g_sgl_layer; ++layer) {
    sgl_context_draw_layer(ctx, layer);
    for (auto &pending : g_pending_direct_draws) {
      if (pending.after_layer != layer)
        continue;
      if (pending.sgl_ctx_id != ctx.id) {
        log_error("flush_pass_draws: a direct draw was queued on another "
                  "sokol_gl context and cannot land in this pass");
        continue;
      }
      pending.draw();
    }
  }
  g_pending_direct_draws.clear();
  g_active_pass.valid = false;
  ++g_sgl_layer;
}

// The fixed quad a user fragment program runs on (shader_source.h). One
// uniform block in the vertex stage, so the fragment's buffers are the
// app's, and no vertex buffer at all: four vertices from the vertex id.
struct ShaderQuadParams {
  float color[4];
  float corners[8]; // triangle-strip order, in logical pass coordinates
  float rect_size[2];
  float target_size[2];
  float uv_pos[2];
  float uv_size[2];
};
static_assert(sizeof(ShaderQuadParams) == 80);

inline constexpr const char *SHADER_PRELUDE = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct AfterhoursFragmentIn {
  float4 position [[position]];
  float2 uv;
  float2 pixel;
  float4 color;
  float2 rect_size;
};
)MSL";

inline std::string shader_quad_vertex_source() {
  return std::string(SHADER_PRELUDE) + R"MSL(
struct AfterhoursQuadParams {
  float4 color;
  float2 corners[4];
  float2 rect_size;
  float2 target_size;
  float2 uv_pos;
  float2 uv_size;
};
vertex AfterhoursFragmentIn _main(
    uint vid [[vertex_id]],
    constant AfterhoursQuadParams &p [[buffer(0)]]) {
  float2 q = float2(float((vid << 1) & 2), float(vid & 2)) * 0.5f;
  float2 pixel = p.corners[vid];
  AfterhoursFragmentIn o;
  o.position = float4(pixel.x / p.target_size.x * 2.0f - 1.0f,
                      1.0f - pixel.y / p.target_size.y * 2.0f, 0.0f, 1.0f);
  o.uv = p.uv_pos + q * p.uv_size;
  o.pixel = pixel;
  o.color = p.color;
  o.rect_size = p.rect_size;
  return o;
}
)MSL";
}

// Offscreen render target for headless (windowless) mode, created in metal_init.
inline RenderTextureType g_headless_rt{};
// The windowed frame when it is readable (Config::readable_frame), at the
// drawable's own size. Retained between frames so a capture after the
// frame is the frame that was presented, and reallocated only when the
// drawable changes size.
inline RenderTextureType g_window_rt{};
inline bool g_window_frame_active = false;
inline std::optional<std::pair<int, int>> g_pending_headless_size;
inline std::optional<std::pair<int, int>> g_headless_min_size;
inline int g_pending_headless_scale = 0;

inline bool request_headless_resize(int width, int height) {
  if (!g_headless || !g_initialized || width <= 0 || height <= 0)
    return false;
  if (g_headless_min_size) {
    width = std::max(width, g_headless_min_size->first);
    height = std::max(height, g_headless_min_size->second);
  }
  const int scale = std::max(1, g_headless_rt.scale);
  const int limit = sg_query_limits().max_image_size_2d / scale;
  if (width > limit || height > limit)
    return false;
  g_pending_headless_size = std::pair{width, height};
  return true;
}

inline void apply_headless_resize() {
  if (!g_pending_headless_size || g_pass_active)
    return;
  const auto [width, height] = *g_pending_headless_size;
  const int pending_scale = g_pending_headless_scale;
  g_pending_headless_size.reset();
  g_pending_headless_scale = 0;
  const int scale =
      pending_scale > 0 ? pending_scale : std::max(1, g_headless_rt.scale);
  if (width == g_headless_w && height == g_headless_h &&
      scale == std::max(1, g_headless_rt.scale))
    return;
  auto replacement = ::afterhours::load_render_texture_with_samples(
      width * scale, height * scale, g_headless_rt.sample_count);
  if (replacement.color_img_id == 0)
    return;
  replacement.scale = scale;
  ::afterhours::unload_render_texture(g_headless_rt);
  g_headless_rt = replacement;
  g_headless_w = width;
  g_headless_h = height;
  graphics::render_scale() = scale;
}

// src-over for 2D drawing; sgl_defaults() loads a pipeline with blending off,
// which discarded every alpha byte. Opaque draws are unchanged (a=255).
inline sgl_pipeline g_blend_pip{};
// The other modes set_blend_mode swaps to.
inline sgl_pipeline g_blend_pip_additive{};
inline sgl_pipeline g_blend_pip_multiplied{};
inline sgl_pipeline g_blend_pip_premultiplied{};

// Separate-factor mapping and pipeline cache. Pipelines are immutable, so
// each distinct Separate gets its own, cached for the life of the process.
inline sg_blend_factor to_sg_factor(blend::Factor factor) {
  switch (factor) {
  case blend::Factor::Zero:
    return SG_BLENDFACTOR_ZERO;
  case blend::Factor::One:
    return SG_BLENDFACTOR_ONE;
  case blend::Factor::SrcColor:
    return SG_BLENDFACTOR_SRC_COLOR;
  case blend::Factor::OneMinusSrcColor:
    return SG_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
  case blend::Factor::SrcAlpha:
    return SG_BLENDFACTOR_SRC_ALPHA;
  case blend::Factor::OneMinusSrcAlpha:
    return SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  case blend::Factor::DstColor:
    return SG_BLENDFACTOR_DST_COLOR;
  case blend::Factor::OneMinusDstColor:
    return SG_BLENDFACTOR_ONE_MINUS_DST_COLOR;
  case blend::Factor::DstAlpha:
    return SG_BLENDFACTOR_DST_ALPHA;
  case blend::Factor::OneMinusDstAlpha:
    return SG_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
  case blend::Factor::SrcAlphaSaturate:
    return SG_BLENDFACTOR_SRC_ALPHA_SATURATED;
  }
  return SG_BLENDFACTOR_ONE;
}

inline sg_blend_op to_sg_equation(blend::Equation equation) {
  switch (equation) {
  case blend::Equation::Add:
    return SG_BLENDOP_ADD;
  case blend::Equation::Subtract:
    return SG_BLENDOP_SUBTRACT;
  case blend::Equation::ReverseSubtract:
    return SG_BLENDOP_REVERSE_SUBTRACT;
  case blend::Equation::Min:
    return SG_BLENDOP_MIN;
  case blend::Equation::Max:
    return SG_BLENDOP_MAX;
  }
  return SG_BLENDOP_ADD;
}

inline std::unordered_map<std::string, sgl_pipeline> &separate_pipelines() {
  static std::unordered_map<std::string, sgl_pipeline> cache;
  return cache;
}

// Factors and equations fit in a few bits each; string key keeps the cache
// obvious and allocation-free per lookup is not a concern here.
inline std::string separate_key(const blend::Separate &separate) {
  const auto f = [](blend::Factor factor) {
    return static_cast<int>(factor);
  };
  const auto e = [](blend::Equation equation) {
    return static_cast<int>(equation);
  };
  return std::to_string(f(separate.src_rgb)) + "," +
         std::to_string(f(separate.dst_rgb)) + "," +
         std::to_string(f(separate.src_alpha)) + "," +
         std::to_string(f(separate.dst_alpha)) + "," +
         std::to_string(e(separate.rgb_eq)) + "," +
         std::to_string(e(separate.alpha_eq));
}

// The tracked blend state on a pipeline description, for pipelines the
// library builds itself. The factors are the ones ensure_sokol_gl_and_fonts
// gives sokol_gl, so a direct draw composites like the draws around it.
inline void apply_blend(sg_pipeline_desc &d, blend::Mode mode,
                        const blend::Separate &separate) {
  auto &b = d.colors[0].blend;
  b.enabled = true;
  if (mode == blend::Mode::CustomSeparate) {
    b.src_factor_rgb = to_sg_factor(separate.src_rgb);
    b.dst_factor_rgb = to_sg_factor(separate.dst_rgb);
    b.src_factor_alpha = to_sg_factor(separate.src_alpha);
    b.dst_factor_alpha = to_sg_factor(separate.dst_alpha);
    b.op_rgb = to_sg_equation(separate.rgb_eq);
    b.op_alpha = to_sg_equation(separate.alpha_eq);
    return;
  }
  b.src_factor_alpha = SG_BLENDFACTOR_ONE;
  b.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  switch (mode) {
  case blend::Mode::Additive:
    b.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    b.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    b.dst_factor_alpha = SG_BLENDFACTOR_ONE;
    break;
  case blend::Mode::Multiplied:
    b.src_factor_rgb = SG_BLENDFACTOR_DST_COLOR;
    b.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    b.src_factor_alpha = SG_BLENDFACTOR_DST_ALPHA;
    break;
  case blend::Mode::AlphaPremultiply:
    b.src_factor_rgb = SG_BLENDFACTOR_ONE;
    b.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    break;
  default:
    b.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    b.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    break;
  }
}

// sokol_gl turns an unset write mask into RGB, so a layer's alpha was
// whatever the texture was born with and translucent content composited
// opaque. Every pipeline that blends says RGBA.
inline sgl_pipeline separate_pipeline(const blend::Separate &separate) {
  auto &cache = separate_pipelines();
  const std::string key = separate_key(separate);
  const auto found = cache.find(key);
  if (found != cache.end())
    return found->second;
  sg_pipeline_desc d{};
  d.colors[0].blend.enabled = true;
  d.colors[0].write_mask = SG_COLORMASK_RGBA;
  d.colors[0].blend.src_factor_rgb = to_sg_factor(separate.src_rgb);
  d.colors[0].blend.dst_factor_rgb = to_sg_factor(separate.dst_rgb);
  d.colors[0].blend.src_factor_alpha = to_sg_factor(separate.src_alpha);
  d.colors[0].blend.dst_factor_alpha = to_sg_factor(separate.dst_alpha);
  d.colors[0].blend.op_rgb = to_sg_equation(separate.rgb_eq);
  d.colors[0].blend.op_alpha = to_sg_equation(separate.alpha_eq);
  const sgl_pipeline pip = sgl_make_pipeline(&d);
  cache.emplace(key, pip);
  return pip;
}

// The 2D blend pipeline for the tracked blend state on the current sgl
// context: blend factors only, depth compare always and no depth write
// (2D drawing is painter's order; the low-level state pipeline's depth
// test would discard every later draw at the same z). Keyed by context
// because sgl_make_pipeline fills formats and sample count from the
// current context, so MSAA targets need their own pipelines. Used to
// reapply blend when a texture pass (re)starts: sgl_defaults() loads the
// blend-off default pipeline while blend::current() still names the
// tracked mode, and set_blend_mode would dedup against it.
inline sgl_pipeline blend_pipeline_2d() {
  static std::unordered_map<std::string, sgl_pipeline> cache;
  const blend::Mode mode = blend::current();
  const blend::Separate sep = blend::current_separate();
  const std::string key =
      std::to_string(sgl_get_context().id) + "|" +
      std::to_string(static_cast<int>(mode)) + "|" +
      separate_key(sep);
  const auto found = cache.find(key);
  if (found != cache.end())
    return found->second;
  sg_pipeline_desc d{};
  d.colors[0].blend.enabled = true;
  d.colors[0].write_mask = SG_COLORMASK_RGBA;
  if (mode == blend::Mode::CustomSeparate) {
    d.colors[0].blend.src_factor_rgb = to_sg_factor(sep.src_rgb);
    d.colors[0].blend.dst_factor_rgb = to_sg_factor(sep.dst_rgb);
    d.colors[0].blend.src_factor_alpha = to_sg_factor(sep.src_alpha);
    d.colors[0].blend.dst_factor_alpha = to_sg_factor(sep.dst_alpha);
    d.colors[0].blend.op_rgb = to_sg_equation(sep.rgb_eq);
    d.colors[0].blend.op_alpha = to_sg_equation(sep.alpha_eq);
  } else if (mode == blend::Mode::Additive) {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
  } else if (mode == blend::Mode::Multiplied) {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_DST_COLOR;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_DST_ALPHA;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  } else if (mode == blend::Mode::AlphaPremultiply) {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  } else {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  }
  d.depth.compare = SG_COMPAREFUNC_ALWAYS;
  d.depth.write_enabled = false;
  const sgl_pipeline pip = sgl_make_pipeline(&d);
  cache.emplace(key, pip);
  return pip;
}


inline bool g_sgl_ready = false;

inline void ensure_sokol_gl_and_fonts() {
  if (g_sgl_ready)
    return;
  g_sgl_ready = true;
  sgl_desc_t sgl_desc{};
  sgl_desc.max_vertices = 1 << 18; // 262144 vertices
  sgl_desc.max_commands = 1 << 16; // 65536 commands
  sgl_desc.logger.func = slog_func;
  sgl_setup(&sgl_desc);

  sg_pipeline_desc blend_desc{};
  blend_desc.colors[0].blend.enabled = true;
  blend_desc.colors[0].write_mask = SG_COLORMASK_RGBA;
  blend_desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
  blend_desc.colors[0].blend.dst_factor_rgb =
      SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  blend_desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
  blend_desc.colors[0].blend.dst_factor_alpha =
      SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  g_blend_pip = sgl_make_pipeline(&blend_desc);

  // One pipeline per mode, built up front so set_blend_mode can swap.
  {
    sg_pipeline_desc d{};
    d.colors[0].blend.enabled = true;
    d.colors[0].write_mask = SG_COLORMASK_RGBA;
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
    g_blend_pip_additive = sgl_make_pipeline(&d);
  }
  {
    sg_pipeline_desc d{};
    d.colors[0].blend.enabled = true;
    d.colors[0].write_mask = SG_COLORMASK_RGBA;
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_DST_COLOR;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_DST_ALPHA;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    g_blend_pip_multiplied = sgl_make_pipeline(&d);
  }
  {
    sg_pipeline_desc d{};
    d.colors[0].blend.enabled = true;
    d.colors[0].write_mask = SG_COLORMASK_RGBA;
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    g_blend_pip_premultiplied = sgl_make_pipeline(&d);
  }

  sfons_desc_t sfons_desc{};
  sfons_desc.width = AFTERHOURS_FONT_ATLAS_SIZE;
  sfons_desc.height = AFTERHOURS_FONT_ATLAS_SIZE;
  g_fons_ctx = sfons_create(&sfons_desc);
  if (g_fons_ctx == nullptr) {
    log_error("sfons_create failed ({}x{} atlas); text rendering disabled",
              AFTERHOURS_FONT_ATLAS_SIZE, AFTERHOURS_FONT_ATLAS_SIZE);
    return;
  }

  // Fontstash drops glyph images that cannot fit, then retries the
  // failed glyph after the error callback. Expanding here makes the
  // retry succeed and the glyph draw; only a full-at-cap atlas still
  // omits glyphs. Measurement reads font advances separately, so
  // exhaustion never shortened layout even before this recovery.
  fonsSetErrorCallback(
      g_fons_ctx,
      [](void *, int error, int) {
        if (error == FONS_ATLAS_FULL) {
          if (!expand_font_atlas(graphics::metal_detail::g_fons_ctx)) {
            warn_once(0,
                      "font atlas is full and cannot grow; glyphs past this "
                      "point are not drawn.");
          }
        } else {
          warn_once(1, "fontstash error {}", error);
        }
      },
      nullptr);
}

// ── Input state ──
// Sokol keycodes are GLFW-compatible (0-511 range covers all keys).
static constexpr int MAX_KEYS = 512;
static constexpr int MAX_MOUSE_BUTTONS = 4;

// Per-key state: down tracks held, pressed/released are edge-triggered per
// frame.
struct InputState {
  bool key_down[MAX_KEYS]{};
  bool key_pressed[MAX_KEYS]{};  // went down this frame
  bool key_released[MAX_KEYS]{}; // went up this frame
  bool key_repeat[MAX_KEYS]{};   // repeat event this frame

  bool mouse_down[MAX_MOUSE_BUTTONS]{};
  bool mouse_pressed[MAX_MOUSE_BUTTONS]{};
  bool mouse_released[MAX_MOUSE_BUTTONS]{};

  float mouse_x = 0.f;
  float mouse_y = 0.f;
  float mouse_dx = 0.f;
  float mouse_dy = 0.f;
  float scroll_x = 0.f;
  float scroll_y = 0.f;
  bool scroll_precise = false;

  // Character input queue (UTF-32 codepoints from CHAR events)
  static constexpr int CHAR_QUEUE_SIZE = 32;
  uint32_t char_queue[CHAR_QUEUE_SIZE]{};
  int char_queue_head = 0;
  int char_queue_tail = 0;

  static constexpr int KEY_QUEUE_SIZE = 16;
  int key_queue[KEY_QUEUE_SIZE]{};
  int key_queue_len = 0;
  int key_queue_read = 0;
};

inline InputState &input_state() {
  static InputState s{};
  return s;
}

// Call at the start of each frame to clear edge-triggered state.
inline void input_begin_frame() {
  auto &s = input_state();
  for (int i = 0; i < MAX_KEYS; i++) {
    s.key_pressed[i] = false;
    s.key_released[i] = false;
    s.key_repeat[i] = false;
  }
  for (int i = 0; i < MAX_MOUSE_BUTTONS; i++) {
    s.mouse_pressed[i] = false;
    s.mouse_released[i] = false;
  }
  s.mouse_dx = 0.f;
  s.mouse_dy = 0.f;
  s.scroll_x = 0.f;
  s.scroll_y = 0.f;
  s.scroll_precise = false;
  s.key_queue_len = 0;
  s.key_queue_read = 0;
}

// C0, DEL, and C1 -- control codes, not text. Kept here rather than shared with
// text_input so the backend does not depend on a UI plugin.
inline bool is_control_char_code(uint32_t c) {
  return (c < 32 && c != '\t') || c == 0x7F || (c >= 0x80 && c <= 0x9F);
}

inline void push_char(uint32_t c) {
  auto &s = input_state();
  int next = (s.char_queue_tail + 1) % InputState::CHAR_QUEUE_SIZE;
  if (next != s.char_queue_head) {
    s.char_queue[s.char_queue_tail] = c;
    s.char_queue_tail = next;
  }
}

inline uint32_t pop_char() {
  auto &s = input_state();
  if (s.char_queue_head == s.char_queue_tail)
    return 0;
  uint32_t c = s.char_queue[s.char_queue_head];
  s.char_queue_head = (s.char_queue_head + 1) % InputState::CHAR_QUEUE_SIZE;
  return c;
}

// Sokol's pools are fixed at setup and exhausting one asserts inside sokol
// rather than returning an error, so a consumer that makes a lot of GPU
// objects cannot size its way out of a crash it cannot see coming. Raise these
// at build time if you hit one; the defaults are sokol's own, doubled for
// pipelines because that is the pool a per-format sgl context draws from.
#ifndef AFTERHOURS_SG_PIPELINE_POOL_SIZE
#define AFTERHOURS_SG_PIPELINE_POOL_SIZE 128
#endif
#ifndef AFTERHOURS_SG_IMAGE_POOL_SIZE
#define AFTERHOURS_SG_IMAGE_POOL_SIZE 256
#endif
// Sokol defaults this to 64, which is the smallest of the pools load_texture
// draws from, so it is the one that runs out first. Sized with the images it
// pairs with.
#ifndef AFTERHOURS_SG_SAMPLER_POOL_SIZE
#define AFTERHOURS_SG_SAMPLER_POOL_SIZE 256
#endif
#ifndef AFTERHOURS_SG_BUFFER_POOL_SIZE
#define AFTERHOURS_SG_BUFFER_POOL_SIZE 256
#endif

// Applied at both setup sites, windowed and headless, so they cannot drift.
inline void apply_pool_sizes(sg_desc &desc) {
  desc.pipeline_pool_size = AFTERHOURS_SG_PIPELINE_POOL_SIZE;
  desc.image_pool_size = AFTERHOURS_SG_IMAGE_POOL_SIZE;
  desc.sampler_pool_size = AFTERHOURS_SG_SAMPLER_POOL_SIZE;
  desc.buffer_pool_size = AFTERHOURS_SG_BUFFER_POOL_SIZE;
}

// ── Sokol callbacks ──

inline void sokol_init_cb() {
  sg_desc desc{};
  desc.environment = sglue_environment();
  desc.logger.func = metal_detail::sokol_logger;
  // sgl sample_count: the default sgl context here matches the swapchain (4x
  // MSAA); an offscreen render texture draws through a context keyed on its
  // format and sample count, shared by every texture with the same ones (see
  // sgl_context_for in drawing_helpers.h), so each pass draws with a pipeline
  // whose sample_count matches its target.
  apply_pool_sizes(desc);
  sg_setup(&desc);
  stm_setup();
  g_start_time = stm_now();


  g_initialized = true;

  g_pass_action.colors[0].load_action = SG_LOADACTION_CLEAR;
  g_pass_action.colors[0].clear_value = {0.0f, 0.0f, 0.0f, 1.0f};

#if defined(SOKOL_METAL)
  // The window exists now, which is when a trackpad can pinch it.
  ::metal_install_gesture_monitor();
#endif

  if (g_init_fn)
    g_init_fn();
}

inline void sokol_frame_cb() {
  const bool requested =
      g_on_demand ? frame_loop::consume_frame_request() : false;
  const auto decision = g_cadence.on_callback(
      sapp_frame_duration(), requested,
      g_on_demand ? frame_loop::Mode::OnDemand : frame_loop::Mode::Continuous,
      g_target_fps);
  frame_loop::note_frame(decision.admitted);
  if (!decision.admitted)
    return;
  const double lap = stm_sec(stm_laptime(&g_last_frame_tick));
  g_frame_dt = lap > 0.0 ? lap : sapp_frame_duration();
  if (g_frame_fn)
    g_frame_fn();
  input_begin_frame();
}

inline void sokol_cleanup_cb() {
  if (g_cleanup_fn)
    g_cleanup_fn();
  ::afterhours::unload_readable_window_frame();
  if (g_fons_ctx) {
    sfons_destroy(g_fons_ctx);
    g_fons_ctx = nullptr;
  }
  if (g_sgl_ready) {
    sgl_shutdown();
    g_sgl_ready = false;
  }
  sg_shutdown();
  bump_context_epoch();
  g_initialized = false;
}

inline void sokol_event_cb(const sapp_event *ev) {
  auto &s = input_state();
  const int kc = static_cast<int>(ev->key_code);

  if (g_on_demand) {
    switch (ev->type) {
    case SAPP_EVENTTYPE_KEY_DOWN:
    case SAPP_EVENTTYPE_CHAR:
    case SAPP_EVENTTYPE_MOUSE_DOWN:
    case SAPP_EVENTTYPE_MOUSE_UP:
    case SAPP_EVENTTYPE_MOUSE_MOVE:
    case SAPP_EVENTTYPE_MOUSE_SCROLL:
    case SAPP_EVENTTYPE_RESIZED:
    case SAPP_EVENTTYPE_FILES_DROPPED:
    case SAPP_EVENTTYPE_ICONIFIED:
    case SAPP_EVENTTYPE_FOCUSED:
    case SAPP_EVENTTYPE_RESTORED:
    case SAPP_EVENTTYPE_SUSPENDED:
    case SAPP_EVENTTYPE_RESUMED:
      frame_loop::request_frame();
      break;
    default:
      break;
    }
  }

  {
    using namespace window_events;
    const float scale = ev->window_width > 0
                            ? static_cast<float>(ev->framebuffer_width) /
                                  static_cast<float>(ev->window_width)
                            : 0.f;
    switch (ev->type) {
    case SAPP_EVENTTYPE_RESIZED: {
      const float prev = last_scale();
      push({Type::Resized, ev->window_width, ev->window_height, scale});
      if (prev > 0.f && scale > 0.f && scale != prev)
        push({Type::ScaleChanged, ev->window_width, ev->window_height, scale});
      break;
    }
    case SAPP_EVENTTYPE_ICONIFIED:
      push({Type::Occluded, ev->window_width, ev->window_height, scale});
      break;
    case SAPP_EVENTTYPE_RESTORED:
      push({Type::Revealed, ev->window_width, ev->window_height, scale});
      break;
    case SAPP_EVENTTYPE_SUSPENDED:
      push({Type::Suspended, ev->window_width, ev->window_height, scale});
      break;
    case SAPP_EVENTTYPE_RESUMED:
      push({Type::Resumed, ev->window_width, ev->window_height, scale});
      break;
    default:
      break;
    }
  }

  switch (ev->type) {
  case SAPP_EVENTTYPE_KEY_DOWN:
    if (kc > 0 && kc < MAX_KEYS) {
      if (!s.key_down[kc]) {
        s.key_pressed[kc] = true;
        if (s.key_queue_len < InputState::KEY_QUEUE_SIZE)
          s.key_queue[s.key_queue_len++] = kc;
      }
      s.key_down[kc] = true;
      if (ev->key_repeat) {
        s.key_repeat[kc] = true;
      }
    }
    break;
  case SAPP_EVENTTYPE_KEY_UP:
    if (kc > 0 && kc < MAX_KEYS) {
      s.key_down[kc] = false;
      s.key_released[kc] = true;
    }
    break;
  case SAPP_EVENTTYPE_CHAR:
    // macOS sends DEL (0x7F) for Backspace as a CHAR event; queueing it makes
    // backspace type a blank. Only real text belongs in the char queue.
    if (ev->char_code > 0 && !is_control_char_code(ev->char_code)) {
      push_char(ev->char_code);
    }
    break;
  case SAPP_EVENTTYPE_MOUSE_DOWN: {
    int btn = static_cast<int>(ev->mouse_button);
    if (btn >= 0 && btn < MAX_MOUSE_BUTTONS) {
      s.mouse_down[btn] = true;
      s.mouse_pressed[btn] = true;
    }
    s.mouse_x = ev->mouse_x;
    s.mouse_y = ev->mouse_y;
    break;
  }
  case SAPP_EVENTTYPE_MOUSE_UP: {
    int btn = static_cast<int>(ev->mouse_button);
    if (btn >= 0 && btn < MAX_MOUSE_BUTTONS) {
      s.mouse_down[btn] = false;
      s.mouse_released[btn] = true;
    }
    s.mouse_x = ev->mouse_x;
    s.mouse_y = ev->mouse_y;
    break;
  }
  case SAPP_EVENTTYPE_MOUSE_MOVE:
    s.mouse_x = ev->mouse_x;
    s.mouse_y = ev->mouse_y;
    s.mouse_dx += ev->mouse_dx;
    s.mouse_dy += ev->mouse_dy;
    break;
  case SAPP_EVENTTYPE_MOUSE_SCROLL:
    s.scroll_x += ev->scroll_x;
    s.scroll_y += ev->scroll_y;
    s.scroll_precise = ev->scroll_precise;
    break;
  case SAPP_EVENTTYPE_FOCUSED:
    g_window_focused = true;
    break;
  case SAPP_EVENTTYPE_UNFOCUSED:
    g_window_focused = false;
    break;
  case SAPP_EVENTTYPE_SUSPENDED:
    g_window_hidden = true;
    break;
  case SAPP_EVENTTYPE_RESUMED:
    g_window_hidden = false;
    break;
  case SAPP_EVENTTYPE_FILES_DROPPED: {
    std::vector<std::string> paths;
    const int n = sapp_get_num_dropped_files();
    for (int i = 0; i < n; i++)
      paths.emplace_back(sapp_get_dropped_file_path(i));
    file_drop::push_dropped_files(std::move(paths));
  }
  default:
    break;
  }
}

// The swapchain pass, in logical coordinates. One place, because a
// readable frame ends with this pass and an ordinary frame is only this
// pass, and the two must project identically or the present quad lands
// somewhere the drawing did not.
inline void begin_swapchain_pass() {
  if (g_sgl_ready)
    sgl_set_context(sgl_default_context());
  sg_pass pass{};
  pass.action = g_pass_action;
  pass.swapchain = sglue_swapchain();
  sg_begin_pass(&pass);
  g_pass_active = true;
  g_active_rt_color_view_id = 0;
  g_frame_dirty = true;
  g_in_texture_mode = false;

  // With high_dpi=true the framebuffer may be larger than the logical
  // window (e.g. 2x on Retina). Project in logical (CSS) pixels so UI
  // code does not need to know about DPI; the GPU rasterises into the
  // full-res framebuffer automatically.
  const float dpi = sapp_dpi_scale() > 0.f ? sapp_dpi_scale() : 1.f;
  const float w = static_cast<float>(sapp_width()) / dpi;
  const float h = static_cast<float>(sapp_height()) / dpi;
  sgl_defaults();
  // Reapply the tracked blend: sgl_defaults() loads the blend-off default
  // pipeline while blend::current() still names the tracked mode (e.g. a
  // scope left open across the frame boundary).
  sgl_load_pipeline(blend_pipeline_2d());
  sgl_scissor_rect(0, 0, sapp_width(), sapp_height(), true);
  sgl_matrix_mode_projection();
  // sokol_gl produces OpenGL clip-space Z [-1,+1]; Metal clips to [0,+1].
  // Pre-load a fixup so ortho output lands in Metal's depth range.
  // clang-format off
  static const float gl_to_metal[16] = {
      1,0,0,0,  0,1,0,0,  0,0,0.5f,0,  0,0,0.5f,1
  };
  // clang-format on
  sgl_load_matrix(gl_to_metal);
  sgl_ortho(0.0f, w, h, 0.0f, -1.0f, 1.0f);
  sgl_matrix_mode_modelview();
  sgl_load_identity();
  g_active_pass = ActivePass{w, h, pass.swapchain.width,
                             pass.swapchain.height,
                             pass.swapchain.color_format,
                             pass.swapchain.depth_format,
                             pass.swapchain.sample_count,
                             sgl_get_context().id, true};
  g_direct_transforms.clear();
  begin_pass_layers();
}
} // namespace metal_detail

namespace metal_backend {
inline bool metal_init(const Config &cfg);
inline void metal_shutdown();
} // namespace metal_backend

struct MetalPlatformAPI {
  // Lightweight color struct — satisfies ColorLike without pulling in color.h
  struct color_type {
    unsigned char r, g, b, a;
  };

  // ── Constants ──
  static constexpr unsigned int FLAG_WINDOW_RESIZABLE = 0x00000004;
  static constexpr unsigned int FLAG_FULLSCREEN = 0x00000002;
  static constexpr unsigned int FLAG_WINDOW_HIDDEN = 0x00000080;
  static constexpr unsigned int FLAG_VSYNC_HINT = 0x00000040;
  static constexpr unsigned int FLAG_BORDERLESS_WINDOWED_MODE = 0x00008000;
  static constexpr int LOG_ERROR = 5;
  static constexpr int TEXTURE_FILTER_BILINEAR = 1;
  // Cursor shapes use raylib numbering; set_mouse_cursor maps to sapp.
  static constexpr int MOUSE_CURSOR_DEFAULT = 0;
  static constexpr int MOUSE_CURSOR_ARROW = 1;
  static constexpr int MOUSE_CURSOR_IBEAM = 2;
  static constexpr int MOUSE_CURSOR_CROSSHAIR = 3;
  static constexpr int MOUSE_CURSOR_POINTING_HAND = 4;
  static constexpr int MOUSE_CURSOR_RESIZE_EW = 5;
  static constexpr int MOUSE_CURSOR_RESIZE_NS = 6;
  static constexpr int MOUSE_CURSOR_RESIZE_NWSE = 7;
  static constexpr int MOUSE_CURSOR_RESIZE_NESW = 8;
  static constexpr int MOUSE_CURSOR_RESIZE_ALL = 9;
  static constexpr int MOUSE_CURSOR_NOT_ALLOWED = 10;
  static constexpr int TEXTURE_FILTER_POINT = 0;
  static constexpr int TEXTURE_FILTER_TRILINEAR = 2;
  static constexpr int SHADER_UNIFORM_VEC2 = 1;
  static constexpr int SHADER_UNIFORM_FLOAT = 0;
  static constexpr int SHADER_UNIFORM_VEC4 = 3;
  static constexpr int SHADER_UNIFORM_VEC3 = 2;
  static constexpr int SHADER_UNIFORM_INT = 4;
  static constexpr int SHADER_UNIFORM_IVEC2 = 5;
  static constexpr int SHADER_UNIFORM_IVEC3 = 6;
  static constexpr int SHADER_UNIFORM_IVEC4 = 7;
  static constexpr int SHADER_UNIFORM_SAMPLER2D = 8;

  // ── Window lifecycle (legacy API -- prefer run()) ──
  static void init_window(int, int, const char *) {
    // Under Metal, window creation happens inside sapp_run().
    // This is a no-op; use run() instead.
  }
  static void close_window() {
    // Handled by sokol cleanup callback.
    cursor_mode_state() = CursorMode::Free;
  }
  static bool window_should_close() {
    // Sokol owns the event loop; this is only meaningful
    // inside a frame callback. Always returns false.
    return false;
  }
  static bool is_window_ready() { return metal_detail::g_initialized; }
  static bool is_window_fullscreen() { return sapp_is_fullscreen(); }
  static bool is_window_focused() {
    return !metal_detail::g_headless && metal_detail::g_window_focused;
  }
  static bool is_window_state(unsigned int flags) {
    if (flags & FLAG_WINDOW_HIDDEN)
      return is_window_hidden();
    if (flags & FLAG_FULLSCREEN)
      return is_window_fullscreen();
    return false;
  }
  static bool is_window_hidden() {
    return !metal_detail::g_headless && metal_detail::g_window_hidden;
  }
  static bool is_window_maximized() { return false; }
  // sokol_app exposes one implicit monitor (the window's).
  static int get_monitor_count() { return 1; }
  static int get_monitor_width(int) {
    return static_cast<int>(sapp_width() / sapp_dpi_scale());
  }
  static int get_monitor_height(int) {
    return static_cast<int>(sapp_height() / sapp_dpi_scale());
  }
  static Vector2Type get_monitor_position(int) { return {0, 0}; }
  static const char *get_monitor_name(int) { return "primary"; }
  static int get_current_monitor() { return 0; }
  static Vector2Type get_window_scale_dpi() {
    const float dpi = sapp_dpi_scale();
    return dpi > 0.f ? Vector2Type{dpi, dpi} : Vector2Type{1.f, 1.f};
  }
  static Vector2Type get_window_position() { return {0, 0}; }
  static void set_window_position(int, int) {
    log_error("set_window_position: sokol_app has no window-position API");
  }
  static int get_render_width() {
    return metal_detail::g_headless ? metal_detail::g_headless_rt.width
                                     : sapp_width();
  }
  static int get_render_height() {
    return metal_detail::g_headless ? metal_detail::g_headless_rt.height
                                     : sapp_height();
  }
  static void hide_cursor() { sapp_show_mouse(false); }
  static void show_cursor() { sapp_show_mouse(true); }
  static void enable_cursor() { sapp_show_mouse(true); }
  static void disable_cursor() { sapp_show_mouse(false); }
  static bool is_cursor_hidden() { return !sapp_mouse_shown(); }
  static void set_mouse_cursor(int cursor) {
    static const sapp_mouse_cursor map[] = {
        SAPP_MOUSECURSOR_DEFAULT,    SAPP_MOUSECURSOR_ARROW,
        SAPP_MOUSECURSOR_IBEAM,      SAPP_MOUSECURSOR_CROSSHAIR,
        SAPP_MOUSECURSOR_POINTING_HAND, SAPP_MOUSECURSOR_RESIZE_EW,
        SAPP_MOUSECURSOR_RESIZE_NS,  SAPP_MOUSECURSOR_RESIZE_NWSE,
        SAPP_MOUSECURSOR_RESIZE_NESW, SAPP_MOUSECURSOR_RESIZE_ALL,
        SAPP_MOUSECURSOR_NOT_ALLOWED};
    if (cursor >= 0 && cursor < 11)
      sapp_set_mouse_cursor(map[cursor]);
  }
  static void set_random_seed(unsigned int seed) { std::srand(seed); }
  static void set_shapes_texture(TextureType, RectangleType) {
    log_error("set_shapes_texture: sokol shapes are untextured");
  }
  static bool open_url(const char *url) {
    // Scheme/escaping validated by graphics::open_url before this call.
    const std::string cmd = std::string(
#if defined(__APPLE__)
        "open '"
#elif defined(_WIN32)
        "start \"\" \""
#else
        "xdg-open '"
#endif
    ) + url +
#if defined(_WIN32)
        "\"";
#else
        "'";
#endif
    return std::system(cmd.c_str()) == 0;
  }
  static void toggle_fullscreen() { sapp_toggle_fullscreen(); }

  static void toggle_borderless_windowed() {
    log_error("@notimplemented toggle_borderless_windowed");
  }

  static bool is_window_borderless_windowed() { return false; }

  static void minimize_window() {
    log_error("@notimplemented minimize_window");
  }
  static void set_window_size(int w, int h) {
    if (metal_detail::g_headless) {
      metal_detail::request_headless_resize(w, h);
      return;
    }
#ifdef AFTER_HOURS_USE_METAL
    ::metal_set_window_size(w, h);
#else
    log_error("@notimplemented set_window_size");
#endif
  }
  static void set_window_min_size(int w, int h) {
    if (metal_detail::g_headless) {
      if (w > 0 && h > 0)
        metal_detail::g_headless_min_size = std::pair{w, h};
      return;
    }
#ifdef AFTER_HOURS_USE_METAL
    ::metal_set_window_min_size(w, h);
#else
    log_error("@notimplemented set_window_min_size");
#endif
  }
  static bool window_resize_pending() {
    if (metal_detail::g_headless)
      return metal_detail::g_pending_headless_size.has_value();
#ifdef AFTER_HOURS_USE_METAL
    return ::metal_window_resize_pending();
#else
    return false;
#endif
  }
  static void set_window_state(unsigned int flags) {
    // afterhours keeps raylib-style window-state flags in a backend-neutral
    // API. Sokol has specific APIs for selected features (e.g. fullscreen),
    // so we track requested bits here for parity and future mapping.
    metal_detail::g_window_state_flags |= flags;
  }
  static void clear_window_state(unsigned int flags) {
    metal_detail::g_window_state_flags &= ~flags;
  }
  static unsigned int window_state() {
    return metal_detail::g_window_state_flags;
  }

  static void set_cursor_mode(CursorMode mode) {
    if (!metal_detail::g_initialized || metal_detail::g_headless) return;
    switch (mode) {
    case CursorMode::Free:
      sapp_lock_mouse(false);
      sapp_show_mouse(true);
      break;
    case CursorMode::Hidden:
      sapp_lock_mouse(false);
      sapp_show_mouse(false);
      break;
    case CursorMode::Captured:
      sapp_lock_mouse(true);
      break;
    }
  }

  // ── Config (legacy API -- prefer RunConfig fields) ──
  static void set_config_flags(unsigned int) { /* handled via RunConfig.flags */
  }
  static void set_target_fps(int fps) { metal_detail::g_target_fps = fps; }
  static void set_exit_key(int) { /* no-op: Metal/Sokol handles quit via sapp */
  }
  static void set_trace_log_level(int) { /* no-op: uses afterhours logging */ }

  static void set_trace_log_level(TraceLogLevel) {
    /* no-op: uses afterhours logging */
  }

  // ── Frame ──
  static void begin_drawing() {
    metal_detail::ensure_sokol_gl_and_fonts();
    // Headless: no swapchain — render into the offscreen texture instead. This
    // sets up the ortho projection + GL→Metal fixup internally, so we return.
    if (metal_detail::g_headless) {
      metal_detail::apply_headless_resize();
      // Frame begin is idempotent: begin_frame() and begin_drawing() are
      // the same call here, and pairing them must not push a second
      // texture frame the single end_drawing() would leave resumed.
      // Texture begins nest and count; frame begins do not.
      if (metal_detail::g_pass_active &&
          metal_detail::g_active_rt_color_view_id ==
              metal_detail::g_headless_rt.color_view_id)
        return;
      metal_detail::g_frame_index++;
      ::afterhours::begin_texture_mode(metal_detail::g_headless_rt);
      return;
    }

    if (metal_detail::g_pass_active)
      return;
    metal_detail::g_frame_index++;
    if (::afterhours::begin_readable_window_frame())
      return;
    metal_detail::begin_swapchain_pass();
  }

  static void end_drawing() {
    // Headless: close the offscreen pass (flushes fontstash + sokol_gl draws)
    // and submit the GPU work so the render texture is ready for readback.
    if (metal_detail::g_headless) {
      // Close every texture frame the frame opened (a nested mode left
      // begun would otherwise resume the frame pass and the commit below
      // would land inside it).
      while (!::afterhours::texture_mode_stack().empty())
        ::afterhours::end_texture_mode();
      if (metal_detail::g_pass_active)
        ::afterhours::end_texture_mode();
      // end_texture_mode already commits an offscreen pass (sokol_gl
      // rewinds there); a second commit with no pass begun since would
      // trip sokol's Metal command-buffer assert.
      if (metal_detail::g_frame_dirty)
        metal_detail::commit_frame();
      metal_detail::g_frame_dirty = false;
      metal_detail::g_simulated_time +=
          static_cast<double>(get_frame_time());
      return;
    }

    if (metal_detail::g_camera_mode_depth != 0) {
      while (metal_detail::g_camera_mode_depth > 0) {
        sgl_matrix_mode_modelview();
        sgl_pop_matrix();
        --metal_detail::g_camera_mode_depth;
      }
      log_warn("Unbalanced begin_mode_2d/end_mode_2d; camera stack reset at frame end");
    }
    if (::afterhours::present_readable_window_frame())
      return;
    metal_detail::flush_pass_draws();
    sg_end_pass();
    metal_detail::g_pass_active = false;
    metal_detail::commit_frame();
    metal_detail::g_frame_dirty = false;
  }

  static void clear_background(::afterhours::ColorLike auto c) {
    metal_detail::ensure_sokol_gl_and_fonts();
    // Update pass action so sg_begin_pass clears to this color
    metal_detail::g_pass_action.colors[0].clear_value = {
        static_cast<float>(c.r) / 255.0f,
        static_cast<float>(c.g) / 255.0f,
        static_cast<float>(c.b) / 255.0f,
        static_cast<float>(c.a) / 255.0f,
    };
    // Draw a full-screen quad so the first frame isn't black
    // (pass action only takes effect on the next begin_pass). Headless has no
    // swapchain, so size the quad from the render texture via the shim.
    float dpi_bg = metal_detail::dpi_scale();
    float w = static_cast<float>(metal_detail::screen_w()) / dpi_bg;
    float h = static_cast<float>(metal_detail::screen_h()) / dpi_bg;
    sgl_begin_quads();
    sgl_c4b(c.r, c.g, c.b, c.a);
    sgl_v2f(0, 0);
    sgl_v2f(w, 0);
    sgl_v2f(w, h);
    sgl_v2f(0, h);
    sgl_end();
  }

  // ── Screen / timing ──
  // Return logical (CSS) pixel dimensions, not framebuffer pixels.
  static int get_screen_width() {
    return static_cast<int>(static_cast<float>(metal_detail::screen_w()) /
                            metal_detail::dpi_scale());
  }
  static int get_screen_height() {
    return static_cast<int>(static_cast<float>(metal_detail::screen_h()) /
                            metal_detail::dpi_scale());
  }
  static float get_frame_time() {
    // No sokol_app in headless: sapp_frame_duration() is invalid. Advance the
    // sim at a fixed step so frame-driven logic still progresses.
    if (metal_detail::g_headless)
      return 1.0f / 60.0f;
    return static_cast<float>(metal_detail::g_frame_dt);
  }
  static float get_fps() {
    float dt = get_frame_time();
    return dt > 0.0f ? 1.0f / dt : 0.0f;
  }
  static double get_time() {
    if (metal_detail::g_headless)
      return metal_detail::g_simulated_time;
    return stm_sec(stm_since(metal_detail::g_start_time));
  }

  // ── Text measurement ──
  static int measure_text(const char *text, int font_size) {
    auto *ctx = metal_detail::g_fons_ctx;
    if (!ctx || metal_detail::g_active_font == FONS_INVALID)
      return 0;
    fonsSetFont(ctx, metal_detail::g_active_font);
    float dpi = metal_detail::dpi_scale();
    fonsSetSize(ctx, static_cast<float>(font_size) * dpi);
    fonsSetSpacing(ctx, 0.f);
    return static_cast<int>(
        std::ceil(fonsTextBounds(ctx, 0, 0, text, nullptr, nullptr) / dpi));
  }

  // ── Screenshots ──
  // Implemented in sokol_impl.mm via CoreGraphics window capture
  static void take_screenshot(const char *filename);
  static void set_render_texture_filter(RenderTextureType &rt, int filter) {
    const bool point = (filter == TEXTURE_FILTER_POINT);
    if (rt.sampler_id) {
      sg_destroy_sampler({rt.sampler_id});
      rt.sampler_id = 0;
    }
    sg_sampler_desc sd{};
    sd.min_filter = point ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
    sd.mag_filter = point ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
    sd.wrap_u = SG_WRAP_CLAMP_TO_EDGE;
    sd.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
    sd.label = point ? "rt-sampler-point" : "rt-sampler-linear";
    rt.sampler_id = sg_make_sampler(&sd).id;
  }

  // ── Shaders ──
  static ShaderType load_shader(const char *vsFileName,
                                const char *fsFileName) {
    ShaderType shader{};
    if (vsFileName != nullptr) {
      // Sokol shaders are precompiled (sokol-shdc); a GLSL vertex shader
      // cannot be honoured. Fail closed instead of silently dropping it.
      log_error("load_shader: vertex shader '{}' unsupported on sokol "
                "(precompiled shaders only)",
                vsFileName);
      return shader;
    }
    if (fsFileName == nullptr) {
      log_error("load_shader: fragment shader path is null");
      return shader;
    }
    if (!std::filesystem::exists(fsFileName)) {
      log_error("load_shader: file not found '{}'", fsFileName);
      return shader;
    }

    const std::string file(fsFileName);
    if (file.ends_with(".metal") || file.ends_with(".msl")) {
      std::ifstream in(file);
      std::stringstream text;
      text << in.rdbuf();
      const std::string source = text.str();
      ShaderSourceDesc desc;
      desc.fragment = source.c_str();
      desc.dialect = ShaderDialect::Metal;
      desc.label = fsFileName;
      return load_shader_source(desc);
    }
    metal_detail::ShaderRecord rec{};
    rec.is_ps1_post = file.find("ps1_post.fs") != std::string::npos;
    rec.is_blur = file.find("blur.fs") != std::string::npos;
    if (!rec.is_ps1_post && !rec.is_blur) {
      log_error("load_shader: '{}' has no Metal implementation (blur.fs, "
                "ps1_post.fs, or MSL in a .metal/.msl file); failing closed",
                fsFileName);
      return shader;
    }
    const uint32_t id = metal_detail::g_next_shader_id++;
    metal_detail::g_shaders[id] = rec;
    shader.id = id;
    return shader;
  }
  // A fragment program the app wrote. The contract, and why the vertex
  // stage is the library's, are in shader_source.h.
  static ShaderType load_shader_source(const ShaderSourceDesc &desc) {
    const auto fail = [](std::string message) {
      metal_detail::g_last_shader_error = message;
      log_error("load_shader_source: {}", message);
      return ShaderType{};
    };
    metal_detail::g_last_shader_error.clear();
    if (!metal_detail::g_initialized)
      return fail("the graphics backend is not initialised");
    if (desc.dialect != ShaderDialect::Metal)
      return fail("sokol compiles MSL here, not GLSL; say "
                  "ShaderDialect::Metal and hand it MSL");
#if !defined(SOKOL_METAL)
    return fail("user shader text is Metal-only on sokol; this build has no "
                "runtime shader compiler to hand it to");
#else
    if (desc.vertex && *desc.vertex)
      return fail("the vertex stage is the library's quad; a user vertex "
                  "stage would have to guess the pass, the scissor and the "
                  "target it is drawing into");
    if (!desc.fragment || !*desc.fragment)
      return fail("no fragment source");
    const auto uniforms = shader_uniform_detail::resolve(
        desc.uniforms, desc.uniform_block_size, desc.sampled_texture);
    if (!uniforms.error.empty())
      return fail(uniforms.error);

    const std::string vertex = metal_detail::shader_quad_vertex_source();
    const std::string fragment =
        std::string(metal_detail::SHADER_PRELUDE) + desc.fragment;
    {
      char *compiler = nullptr;
      if (!metal_check_shader_source(fragment.c_str(), &compiler)) {
        std::string message = compiler ? compiler : "Metal refused the shader";
        std::free(compiler);
        return fail(message);
      }
    }
    const std::string label = desc.label ? desc.label : "ah-user-shader";
    sg_shader_desc sd{};
    sd.vertex_func.source = vertex.c_str();
    sd.fragment_func.source = fragment.c_str();
    sd.uniform_blocks[0].stage = SG_SHADERSTAGE_VERTEX;
    sd.uniform_blocks[0].size = sizeof(metal_detail::ShaderQuadParams);
    sd.uniform_blocks[0].msl_buffer_n = 0;
    if (uniforms.block_size) {
      sd.uniform_blocks[1].stage = SG_SHADERSTAGE_FRAGMENT;
      sd.uniform_blocks[1].size = uniforms.block_size;
      sd.uniform_blocks[1].msl_buffer_n = 0;
    }
    if (uniforms.sampled_texture) {
      sd.views[0].texture.stage = SG_SHADERSTAGE_FRAGMENT;
      sd.views[0].texture.image_type = SG_IMAGETYPE_2D;
      sd.views[0].texture.sample_type = SG_IMAGESAMPLETYPE_FLOAT;
      sd.views[0].texture.msl_texture_n = 0;
      sd.samplers[0].stage = SG_SHADERSTAGE_FRAGMENT;
      sd.samplers[0].sampler_type = SG_SAMPLERTYPE_FILTERING;
      sd.samplers[0].msl_sampler_n = 0;
      sd.texture_sampler_pairs[0].stage = SG_SHADERSTAGE_FRAGMENT;
      sd.texture_sampler_pairs[0].view_slot = 0;
      sd.texture_sampler_pairs[0].sampler_slot = 0;
    }
    sd.label = label.c_str();

    std::string compiler;
    metal_detail::g_sokol_log_capture = &compiler;
    const sg_shader compiled = sg_make_shader(&sd);
    metal_detail::g_sokol_log_capture = nullptr;
    if (sg_query_shader_state(compiled) != SG_RESOURCESTATE_VALID) {
      // Not destroyed: see metal_check_shader_source. The text already
      // compiled, so this is a pool or description refusal, not a typo.
      return fail(compiler.empty() ? "sokol refused a shader Metal had "
                                     "already accepted"
                                   : compiler);
    }
    metal_detail::ShaderRecord rec{};
    rec.user_shader = compiled;
    rec.sampled_texture = uniforms.sampled_texture;
    rec.label = label;
    rec.uniforms = uniforms.fields;
    rec.uniform_bytes.assign(uniforms.block_size, 0);
    const uint32_t id = metal_detail::g_next_shader_id++;
    metal_detail::g_shaders[id] = std::move(rec);
    return ShaderType{id};
#endif
  }
  static std::string last_shader_compile_error() {
    return metal_detail::g_last_shader_error;
  }
  // Sokol has no fallback program, so a live shader is simply one the
  // backend still holds. The registry lookup also catches a stale copy of
  // an unloaded handle and an id nobody issued.
  static bool is_shader_valid(const ShaderType &shader) {
    return shader.id != 0 && metal_detail::g_shaders.contains(shader.id);
  }
  static void unload_shader(ShaderType &shader) {
    if (shader.id == 0)
      return;
    if (auto it = metal_detail::g_shaders.find(shader.id);
        it != metal_detail::g_shaders.end() && it->second.user()) {
      for (auto &[key, pip] : it->second.pipelines)
        sg_destroy_pipeline(pip);
      sg_destroy_shader(it->second.user_shader);
    }
    metal_detail::g_shaders.erase(shader.id);
    if (metal_detail::g_active_shader_id == shader.id) {
      metal_detail::g_active_shader_id = 0;
      metal_detail::g_shader_runtime = {};
    }
    shader.id = 0;
  }
  static int get_shader_location(ShaderType &shader, const char *uniformName) {
    if (shader.id == 0 || uniformName == nullptr)
      return -1;
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it == metal_detail::g_shaders.end())
      return -1;
    if (it->second.user()) {
      for (std::size_t i = 0; i < it->second.uniforms.size(); ++i)
        if (it->second.uniforms[i].name == uniformName)
          return static_cast<int>(i) + 1;
      return -1;
    }
    if (std::strcmp(uniformName, "resolution") == 0)
      return 1;
    if (it->second.is_blur && std::strcmp(uniformName, "direction") == 0)
      return 2;
    return -1;
  }
  static void set_shader_value(ShaderType &shader, int locIndex, const void *value,
                               int uniformType) {
    if (shader.id == 0 || value == nullptr)
      return;
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it == metal_detail::g_shaders.end())
      return;
    if (it->second.user()) {
      metal_detail::write_uniform(it->second, locIndex, value, uniformType, 1);
      return;
    }
    if (uniformType == SHADER_UNIFORM_VEC2) {
      const float *vec2 = static_cast<const float *>(value);
      if (locIndex == 1) {
        it->second.resolution[0] = vec2[0];
        it->second.resolution[1] = vec2[1];
      } else if (locIndex == 2) {
        it->second.direction[0] = vec2[0];
        it->second.direction[1] = vec2[1];
      }
    } else if (uniformType == SHADER_UNIFORM_INT ||
               uniformType == SHADER_UNIFORM_IVEC2 ||
               uniformType == SHADER_UNIFORM_IVEC3 ||
               uniformType == SHADER_UNIFORM_IVEC4 ||
               uniformType == SHADER_UNIFORM_SAMPLER2D) {
      // Builtin shaders take no int/sampler uniforms; say so instead of
      // silently dropping the upload.
      log_error("set_shader_value: uniform type {} unsupported for sokol "
                "builtin shaders",
                uniformType);
    }
  }
  static ShaderType load_shader_from_memory(const char *, const char *) {
    log_error("load_shader_from_memory: GLSL sources unsupported on sokol; "
              "load_shader_source takes MSL text with the dialect said out "
              "loud");
    return ShaderType{};
  }
  static int get_shader_location_attrib(ShaderType &, const char *) {
    // Precompiled sokol shaders expose no queryable attribute locations.
    return -1;
  }
  static void set_shader_value_v(ShaderType &shader, int locIndex,
                                 const void *value, int uniformType,
                                 int count) {
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it != metal_detail::g_shaders.end() && it->second.user() && value) {
      metal_detail::write_uniform(it->second, locIndex, value, uniformType,
                                  count);
      return;
    }
    set_shader_value(shader, locIndex, value, uniformType);
  }
  static void set_shader_value_matrix(ShaderType &shader, int locIndex,
                                      MatrixType m) {
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it == metal_detail::g_shaders.end() || !it->second.user()) {
      if (shader.id != 0)
        log_error("set_shader_value_matrix: unsupported for sokol builtin "
                  "shaders");
      return;
    }
    ShaderUniformField *field = metal_detail::uniform_at(it->second, locIndex);
    if (!field || field->kind != ShaderUniformKind::Mat4) {
      log_error("set_shader_value_matrix: '{}' has no mat4 at location {}",
                it->second.label, locIndex);
      return;
    }
    // MatrixType is stored by rows, translation in m12..m14; a Metal
    // float4x4 is four columns. Same matrix, read the other way round.
    const float columns[16] = {m.m0, m.m1, m.m2,  m.m3,  m.m4,  m.m5,
                               m.m6, m.m7, m.m8,  m.m9,  m.m10, m.m11,
                               m.m12, m.m13, m.m14, m.m15};
    std::memcpy(it->second.uniform_bytes.data() + field->offset, columns,
                sizeof(columns));
  }
  static void set_shader_value_texture(ShaderType &shader, int locIndex,
                                       TextureType texture) {
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it == metal_detail::g_shaders.end() || !it->second.user()) {
      if (shader.id != 0)
        log_error("set_shader_value_texture: unsupported for sokol builtin "
                  "shaders");
      return;
    }
    ShaderUniformField *field = metal_detail::uniform_at(it->second, locIndex);
    if (!field || field->kind != ShaderUniformKind::Sampler2D) {
      log_error("set_shader_value_texture: '{}' has no sampler at location "
                "{}",
                it->second.label, locIndex);
      return;
    }
    it->second.bound_view = texture.view_id;
    it->second.bound_sampler = texture.sampler_id;
  }
  // The whole block as bytes, for an app that owns the struct. Shorter than
  // the block is fine -- a struct need not carry the tail padding -- and
  // the rest is zeroed rather than left as last frame's.
  static bool set_shader_uniforms(ShaderType &shader, const void *data,
                                  std::size_t size) {
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it == metal_detail::g_shaders.end() || !it->second.user() || !data)
      return false;
    if (it->second.uniform_bytes.empty() ||
        size > it->second.uniform_bytes.size()) {
      log_error("set_shader_uniforms: '{}' declared {} bytes, handed {}",
                it->second.label, it->second.uniform_bytes.size(), size);
      return false;
    }
    std::fill(it->second.uniform_bytes.begin(),
              it->second.uniform_bytes.end(), 0);
    std::memcpy(it->second.uniform_bytes.data(), data, size);
    return true;
  }
  static std::vector<ShaderUniformField>
  shader_uniforms(const ShaderType &shader) {
    const auto it = metal_detail::g_shaders.find(shader.id);
    return it == metal_detail::g_shaders.end()
               ? std::vector<ShaderUniformField>{}
               : it->second.uniforms;
  }
  static void begin_shader_mode(ShaderType &shader) {
    if (shader.id == 0)
      return;
    auto it = metal_detail::g_shaders.find(shader.id);
    if (it == metal_detail::g_shaders.end())
      return;
    metal_detail::g_active_shader_id = shader.id;
    metal_detail::g_shader_runtime.ps1_enabled = it->second.is_ps1_post;
    metal_detail::g_shader_runtime.resolution[0] = it->second.resolution[0];
    metal_detail::g_shader_runtime.resolution[1] = it->second.resolution[1];
  }
  static void end_shader_mode() {
    metal_detail::g_active_shader_id = 0;
    metal_detail::g_shader_runtime = {};
  }

  // ── Input ──
  static bool is_key_pressed_repeat(int key) {
    if (key <= 0 || key >= metal_detail::MAX_KEYS)
      return false;
    auto &s = metal_detail::input_state();
    return s.key_pressed[key] || s.key_repeat[key];
  }

  static bool is_key_pressed(int key) {
    if (key <= 0 || key >= metal_detail::MAX_KEYS)
      return false;
    return metal_detail::input_state().key_pressed[key];
  }

  static bool is_key_down(int key) {
    if (key <= 0 || key >= metal_detail::MAX_KEYS)
      return false;
    return metal_detail::input_state().key_down[key];
  }

  static bool is_key_released(int key) {
    if (key <= 0 || key >= metal_detail::MAX_KEYS)
      return false;
    return metal_detail::input_state().key_released[key];
  }

  static int get_char_pressed() {
    return static_cast<int>(metal_detail::pop_char());
  }

  static int get_key_pressed() {
    auto &s = metal_detail::input_state();
    return s.key_queue_read < s.key_queue_len ? s.key_queue[s.key_queue_read++]
                                              : 0;
  }

  static bool is_mouse_button_pressed(int btn) {
    if (btn < 0 || btn >= metal_detail::MAX_MOUSE_BUTTONS)
      return false;
    return metal_detail::input_state().mouse_pressed[btn];
  }

  static bool is_mouse_button_down(int btn) {
    if (btn < 0 || btn >= metal_detail::MAX_MOUSE_BUTTONS)
      return false;
    return metal_detail::input_state().mouse_down[btn];
  }

  static bool is_mouse_button_released(int btn) {
    if (btn < 0 || btn >= metal_detail::MAX_MOUSE_BUTTONS)
      return false;
    return metal_detail::input_state().mouse_released[btn];
  }

  static bool is_mouse_button_up(int btn) { return !is_mouse_button_down(btn); }

  struct Vec2 {
    float x, y;
  };
  struct Camera2D {
    Vec2 offset;
    Vec2 target;
    float rotation;
    float zoom;
  };

  static Vec2 get_mouse_position() {
    auto &s = metal_detail::input_state();
    // sokol reports mouse coords in framebuffer pixels (scaled by DPI on
    // macOS Retina), but all UI layout/rendering uses logical pixels.
    // Window space, stopping at the DPI divide. The letterbox belongs here
    // too, but window_manager.h includes this file before declaring the
    // struct, so it is applied in input_system.h's Metal branch instead --
    // which is where the raylib path does it as well.
    float dpi = sapp_dpi_scale();
    if (!(dpi > 0.f)) dpi = 1.f; // pre-init reads 0; 0/0 is NaN
    return {s.mouse_x / dpi, s.mouse_y / dpi};
  }
  static Vec2 get_screen_to_world_2d(const Vec2 &position,
                                     const Camera2D &camera) {
    const float zoom = (camera.zoom == 0.0f) ? 1.0f : camera.zoom;
    const float x = (position.x - camera.offset.x) / zoom;
    const float y = (position.y - camera.offset.y) / zoom;

    const float rot = -camera.rotation * DEG2RAD;
    const float c = std::cos(rot);
    const float s = std::sin(rot);

    return {x * c - y * s + camera.target.x, x * s + y * c + camera.target.y};
  }
  static Vec2 get_world_to_screen_2d(const Vec2 &position,
                                     const Camera2D &camera) {
    const float zoom = (camera.zoom == 0.0f) ? 1.0f : camera.zoom;
    const float x = position.x - camera.target.x;
    const float y = position.y - camera.target.y;

    const float rot = camera.rotation * DEG2RAD;
    const float c = std::cos(rot);
    const float s = std::sin(rot);

    return {camera.offset.x + (x * c - y * s) * zoom,
            camera.offset.y + (x * s + y * c) * zoom};
  }
  static void begin_mode_2d(const Camera2D &camera) {
    if (!metal_detail::g_pass_active) {
      log_warn("begin_mode_2d called outside active drawing pass");
      return;
    }
    sgl_matrix_mode_modelview();
    sgl_push_matrix();
    ++metal_detail::g_camera_mode_depth;

    // Match raylib Camera2D transform:
    // screen = T(offset) * R(rotation) * S(zoom) * T(-target) * world
    sgl_translate(camera.offset.x, camera.offset.y, 0.0f);
    sgl_rotate(sgl_rad(camera.rotation), 0.0f, 0.0f, 1.0f);
    sgl_scale(camera.zoom, camera.zoom, 1.0f);
    sgl_translate(-camera.target.x, -camera.target.y, 0.0f);
    metal_detail::push_direct_transform(
        Transform2D::translation(camera.offset.x, camera.offset.y) *
        Transform2D::rotation_deg(camera.rotation) *
        Transform2D::scaling(camera.zoom, camera.zoom) *
        Transform2D::translation(-camera.target.x, -camera.target.y));
  }
  static void end_mode_2d() {
    if (metal_detail::g_camera_mode_depth <= 0) {
      log_warn("end_mode_2d called without matching begin_mode_2d");
      return;
    }
    sgl_matrix_mode_modelview();
    sgl_pop_matrix();
    metal_detail::pop_direct_transform();
    --metal_detail::g_camera_mode_depth;
  }

  static Vec2 get_mouse_delta() {
    auto &s = metal_detail::input_state();
    float dpi = sapp_dpi_scale();
    if (!(dpi > 0.f)) dpi = 1.f; // pre-init reads 0; 0/0 is NaN
    return {s.mouse_dx / dpi, s.mouse_dy / dpi};
  }

  static float get_mouse_wheel_move() {
    return metal_detail::input_state().scroll_y;
  }

  static Vec2 get_mouse_wheel_move_v() {
    auto &s = metal_detail::input_state();
    return {s.scroll_x, s.scroll_y};
  }

  static bool get_mouse_wheel_precise() {
    return metal_detail::input_state().scroll_precise;
  }

  // ── Application control ──
  static void request_quit() {
    if (metal_detail::g_headless)
      metal_detail::g_headless_quit = true;
    else
      sapp_request_quit();
  }

  // ── Unified run loop ──
  static void run(const RunConfig &cfg) {
    // Force a link-time reference to the impl-TU sentinel. If the project
    // forgot to add the one SOKOL_IMPL Objective-C++ TU, the linker fails here
    // on a symbol whose name spells out the fix (see image_decode.h). Two twins
    // are referenced: the macOS-worded one and a platform-neutral one, so the
    // error reads correctly on Metal, GL (Linux), D3D11 (Windows), and web.
    volatile int _ah_sokol_impl_present =
        AFTERHOURS_MISSING_sokol_impl_TU__add_one_objcpp_file_that_defines_SOKOL_IMPL_and_includes_afterhours_src_backends_sokol_image_decode_h() +
        AFTERHOURS_MISSING_sokol_impl_TU__add_one_TU_that_defines_SOKOL_IMPL_and_includes_afterhours_src_backends_sokol_image_decode_h();
    (void)_ah_sokol_impl_present;

    if (cfg.audio)
      log_warn("RunConfig::audio is ignored: the sokol backend has no audio "
               "device");
    if (cfg.window_x >= 0 || cfg.window_y >= 0)
      log_warn("RunConfig window position is ignored: sapp_desc has no "
               "position field, so the sokol backend cannot place the "
               "window before creation");
    metal_detail::g_init_fn = cfg.init;
    metal_detail::g_frame_fn = cfg.frame;
    metal_detail::g_cleanup_fn = cfg.cleanup;
    metal_detail::g_target_fps = cfg.target_fps;
    metal_detail::g_cadence.configure(cfg.frame_mode, cfg.target_fps);
    metal_detail::g_cadence.prime();
    metal_detail::g_last_frame_tick = 0;
    metal_detail::g_on_demand =
        cfg.frame_mode == frame_loop::Mode::OnDemand;
    frame_loop::set_mode(cfg.frame_mode);
    frame_loop::request_frame();

    if (cfg.display == DisplayMode::Headless) {
      run_headless(cfg);
      return;
    }

#ifdef AFTER_HOURS_USE_METAL
    ::metal_install_live_resize_draw();
#endif

    sapp_desc desc{};
    desc.init_cb = metal_detail::sokol_init_cb;
    desc.frame_cb = metal_detail::sokol_frame_cb;
    desc.cleanup_cb = metal_detail::sokol_cleanup_cb;
    desc.event_cb = metal_detail::sokol_event_cb;
    desc.width = cfg.width;
    desc.height = cfg.height;
    desc.window_title = cfg.title;
    desc.logger.func = slog_func;
    // Enable high-DPI rendering: on Retina displays the framebuffer is at
    // native resolution (e.g. 2x) for crisp text and UI.  All UI code
    // works in logical (CSS) pixels; the ortho projection and input layer
    // handle the DPI conversion transparently.
    desc.high_dpi = true;
    desc.sample_count = 1;
    desc.enable_clipboard = true;
    desc.clipboard_size = 16 * 1024;  // 16 KB clipboard buffer
    file_drop::set_enabled(cfg.enable_file_drop);
    desc.enable_dragndrop = cfg.enable_file_drop;
    if (cfg.enable_file_drop)
      desc.max_dropped_files = 8;
    desc.macos.forward_cmd_chords = cfg.macos_forward_cmd_chords;

    // Map flags
    if (cfg.flags & FLAG_WINDOW_RESIZABLE) {
      // sokol windows are resizable by default
    }

#ifdef SOKOL_METAL
    metal_install_first_frame_early_draw();
#endif
    // sapp_run blocks until the application quits
    sapp_run(&desc);
  }

  static void run_headless(const RunConfig &cfg) {
    file_drop::clear();
    Config headless;
    headless.display = DisplayMode::Headless;
    headless.width = cfg.width;
    headless.height = cfg.height;
    headless.hidpi = cfg.capture_scale > 1;
    headless.hidpi_scale = cfg.capture_scale;
    if (!metal_backend::metal_init(headless)) {
      log_error("sokol run: headless initialisation failed");
      return;
    }
    metal_detail::g_headless_quit = false;
    if (cfg.init)
      cfg.init();
    while (!metal_detail::g_headless_quit) {
      frame_loop::consume_frame_request();
      frame_loop::note_frame(true);
      if (cfg.frame)
        cfg.frame();
      metal_detail::input_begin_frame();
    }
    if (cfg.cleanup)
      cfg.cleanup();
    metal_backend::metal_shutdown();
  }
};

static_assert(PlatformBackend<MetalPlatformAPI>,
              "MetalPlatformAPI must satisfy PlatformBackend concept");

namespace metal_backend {

inline bool metal_init(const Config &cfg) {
  if (cfg.audio)
    log_warn("Config::audio is ignored: the sokol backend has no audio device");
  if (cfg.display == DisplayMode::Headless) {
    // A second init after shutdown hands back a render target that silently
    // never receives a draw: sokol reports it valid and identical to a working
    // one, and readback is uniform magenta. Refuse instead, until someone
    // root-causes it on a Metal consumer. See POLISH_PASS_AFTERHOURS_GAPS.md.
    static bool ever_initialised = false;
    if (ever_initialised) {
      log_error("metal backend cannot be re-initialised after shutdown; run "
                "one graphics session per process");
      return false;
    }
    ever_initialised = true;

    // Windowless offscreen rendering: create our own device (no sokol_app),
    // set up sokol_gfx against it with no swapchain, and render into an
    // offscreen texture we can read back to PNG.
    metal_detail::g_pending_headless_size.reset();
    metal_detail::g_pending_headless_scale = 0;
    metal_detail::g_headless_min_size.reset();
    metal_detail::g_headless = true;
    metal_detail::g_headless_w = cfg.width;
    metal_detail::g_headless_h = cfg.height;

    sg_desc desc{};
#ifdef AFTER_HOURS_USE_VULKAN
    sg_vulkan_environment vk_env{};
    if (!vulkan_create_headless_environment(&vk_env)) {
      log_error("vulkan headless: device creation failed");
      metal_detail::g_headless = false;
      return false;
    }
    desc.environment.vulkan = vk_env;
#elif defined(SOKOL_METAL)
    const void *device = metal_create_system_device();
    if (!device) {
      log_error("metal headless: MTLCreateSystemDefaultDevice failed (no GPU?)");
      metal_detail::g_headless = false;
      return false;
    }
    desc.environment.metal.device = device;
#else
    // No Metal/Vulkan device to create under (e.g. SOKOL_GLES3 web build);
    // say so instead of referencing Metal symbols that do not exist there.
    log_error("sokol headless: unsupported graphics API for device creation");
    metal_detail::g_headless = false;
    return false;
#endif
    // No swapchain to query, so give load_render_texture sane defaults.
    desc.environment.defaults.color_format = SG_PIXELFORMAT_BGRA8;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    desc.environment.defaults.sample_count = 1;
    desc.logger.func = metal_detail::sokol_logger;
    metal_detail::apply_pool_sizes(desc);
    sg_setup(&desc);
    if (!sg_isvalid()) {
#ifdef AFTER_HOURS_USE_VULKAN
      log_error("vulkan headless: sg_setup failed");
      vulkan_destroy_headless_environment();
#else
      log_error("metal headless: sg_setup failed");
#endif
      metal_detail::g_headless = false;
      return false;
    }
    stm_setup();
    metal_detail::g_start_time = stm_now();
    metal_detail::g_simulated_time = 0.0;
    metal_detail::g_initialized = true;

    const int scale =
        cfg.hidpi ? (cfg.hidpi_scale > 1 ? cfg.hidpi_scale : 2) : 1;
    graphics::render_scale() = scale;
    metal_detail::g_headless_rt = load_render_texture_with_samples(
        cfg.width * scale, cfg.height * scale, cfg.msaa_samples);
    metal_detail::g_headless_rt.scale = scale;
    if (metal_detail::g_headless_rt.color_img_id == 0) {
      log_error("metal headless: offscreen render texture creation failed "
                "({}x{})",
                cfg.width, cfg.height);
      return false;
    }
    return true;
  }
  // Sokol owns the app lifecycle via sapp_run() in MetalPlatformAPI::run().
  // Keep the windowed graphics::init() path unsupported (use graphics::run).
  log_error("@notimplemented graphics::init on sokol backend; use graphics::run");
  return false;
}

inline void metal_shutdown() {
  if (!metal_detail::g_headless)
    return;
  metal_detail::g_pending_headless_size.reset();
  metal_detail::g_pending_headless_scale = 0;
  metal_detail::g_headless_min_size.reset();
  unload_render_texture(metal_detail::g_headless_rt);
  if (metal_detail::g_fons_ctx) {
    sfons_destroy(metal_detail::g_fons_ctx);
    metal_detail::g_fons_ctx = nullptr;
  }
  if (metal_detail::g_sgl_ready) {
    sgl_shutdown();
    metal_detail::g_sgl_ready = false;
  }
  sg_shutdown();
#ifdef AFTER_HOURS_USE_VULKAN
  vulkan_destroy_headless_environment();
#endif
  bump_context_epoch();
  metal_detail::g_initialized = false;
  metal_detail::g_headless = false;
  metal_detail::g_simulated_time = 0.0;
}

inline void metal_begin_frame() { MetalPlatformAPI::begin_drawing(); }

inline void metal_end_frame() { MetalPlatformAPI::end_drawing(); }

inline bool metal_capture_frame(const std::filesystem::path &path) {
  // A readable window frame is retained after it is presented, so it can
  // be captured exactly as the headless one is. A swapchain cannot.
  auto &rt = metal_detail::g_headless ? metal_detail::g_headless_rt
                                      : metal_detail::g_window_rt;
  if (rt.color_img_id == 0)
    return false;
#ifdef AFTER_HOURS_USE_VULKAN
  return vulkan_capture_render_texture(
      rt.resolve_img_id ? rt.resolve_img_id : rt.color_img_id, rt.width,
      rt.height, path.string().c_str());
#elif defined(SOKOL_METAL)
  return metal_capture_render_texture(
      rt.resolve_img_id ? rt.resolve_img_id : rt.color_img_id, rt.width,
      rt.height, path.string().c_str());
#else
  return false;
#endif
}

inline float metal_get_delta_time() {
  // No sokol_app in headless: sapp_frame_duration() is invalid, so advance the
  // sim at a fixed step.
  if (metal_detail::g_headless)
    return 1.0f / 60.0f;
  return MetalPlatformAPI::get_frame_time();
}

inline bool metal_is_headless() { return metal_detail::g_headless; }

inline RenderTextureType &metal_get_render_texture() {
  return metal_detail::g_headless ? metal_detail::g_headless_rt
                                  : metal_detail::g_window_rt;
}

inline bool metal_resize_render_target(int logical_w, int logical_h,
                                       int scale) {
  if (!metal_detail::g_headless || !metal_detail::g_initialized ||
      logical_w <= 0 || logical_h <= 0)
    return false;
  const int new_scale =
      scale <= 0 ? std::max(1, metal_detail::g_headless_rt.scale) : scale;
  const int limit = sg_query_limits().max_image_size_2d / new_scale;
  if (logical_w > limit || logical_h > limit)
    return false;
  if (logical_w == metal_detail::g_headless_w &&
      logical_h == metal_detail::g_headless_h &&
      new_scale == std::max(1, metal_detail::g_headless_rt.scale) &&
      !metal_detail::g_pending_headless_size)
    return true;
  if (!metal_detail::request_headless_resize(logical_w, logical_h))
    return false;
  metal_detail::g_pending_headless_scale = new_scale;
  metal_detail::apply_headless_resize();
  return true;
}

inline void ensure_registered() {
  static bool registered = false;
  if (!registered) {
    BackendInterface iface{};
    iface.init = metal_init;
    iface.shutdown = metal_shutdown;
    iface.begin_frame = metal_begin_frame;
    iface.end_frame = metal_end_frame;
    iface.capture_frame = metal_capture_frame;
    iface.get_delta_time = metal_get_delta_time;
    iface.is_headless = metal_is_headless;
    iface.get_render_texture = metal_get_render_texture;
    iface.resize_render_target = metal_resize_render_target;
    register_backend(iface);
    registered = true;
  }
}

namespace detail {
struct AutoRegister {
  AutoRegister() { ensure_registered(); }
};
inline AutoRegister auto_register{};
} // namespace detail

} // namespace metal_backend

} // namespace afterhours::graphics

extern "C" void metal_take_screenshot(const char *);
inline void
afterhours::graphics::MetalPlatformAPI::take_screenshot(const char *filename) {
  metal_take_screenshot(filename);
}

#endif // AFTER_HOURS_SOKOL
