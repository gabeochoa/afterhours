#pragma once

#include "../../config.h"
#include "../../frame_loop.h"
#include "../../transform2d.h"

#ifdef AFTER_HOURS_SOKOL

#include <array>
#include <cstdint>
#include <fontstash/fontstash.h>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>
// For sapp_dpi_scale/sapp_width/sapp_height used by the shim accessors below.
// Declarations only (no SOKOL_IMPL); include-guard makes this safe to repeat.
#include <sokol/sokol_app.h>

namespace afterhours::graphics::metal_detail {

// ── Headless (windowless) rendering state ──
// When true, there is no sokol_app: no window, no swapchain, no WindowServer.
// The backend renders into an offscreen render texture instead (see backend.h /
// metal_init). The accessors below feed logical-pixel size/scale to the text
// and drawing code that would otherwise ask sokol_app.
inline bool g_headless = false;
inline bool g_headless_quit = false;
inline int g_headless_w = 0;
inline int g_headless_h = 0;

// Device-pixel scale. Headless renders 1:1 (logical == device pixels).
inline float dpi_scale() { return g_headless ? 1.0f : sapp_dpi_scale(); }
// Framebuffer size in device pixels. Headless has no swapchain, so use the
// configured render-texture size (which we render at dpi=1).
inline int screen_w() { return g_headless ? g_headless_w : sapp_width(); }
inline int screen_h() { return g_headless ? g_headless_h : sapp_height(); }

inline std::function<void()> g_init_fn;
inline std::function<void()> g_frame_fn;
inline std::function<void()> g_cleanup_fn;
inline int g_target_fps = 0;
inline frame_loop::CadenceDriver g_cadence;
inline uint64_t g_last_frame_tick = 0;
inline double g_frame_dt = 0.0;
inline bool g_on_demand = false;

inline uint64_t g_start_time = 0;
inline double g_simulated_time = 0.0;

inline FONScontext *g_fons_ctx = nullptr;
inline std::vector<int> g_font_ids;
inline int g_active_font = FONS_INVALID;
// Context the font tracking belongs to, and the fallback pairs already
// registered in it. See mesh_font_fallbacks in font_helper.h.
inline FONScontext *g_font_fallback_ctx = nullptr;
inline std::set<std::pair<int, int>> g_font_fallback_pairs;

// Covered codepoint ranges per fontstash id, parsed from the file's cmap at
// load (fontstash exposes no coverage query). No entry means unknown.
inline std::map<int, std::vector<std::pair<uint32_t, uint32_t>>>
    g_font_coverage;

inline bool g_initialized = false;

inline bool g_in_texture_mode = false;
inline bool g_pass_active = false;
inline uint32_t g_active_rt_color_view_id = 0;
inline unsigned int g_window_state_flags = 0;
// Last FOCUSED/UNFOCUSED event seen; sokol has no focus poll, so this is the
// whole answer. False until the first FOCUSED arrives.
inline bool g_window_focused = false;
inline bool g_window_hidden = false;
inline std::uint32_t g_frame_index = 0;
inline bool g_frame_dirty = false;

struct ShaderRuntimeState {
  bool ps1_enabled = false;
  float resolution[2] = {0.0f, 0.0f};
};
inline ShaderRuntimeState g_shader_runtime;

// What the active pass is drawing into. A draw the library issues itself,
// outside sokol_gl -- a user fragment quad, a blur quad -- needs the target's
// logical size to place itself and its formats to build a pipeline sokol will
// accept, and sokol_gl answers neither question. Set where each pass begins.
struct ActivePass {
  float logical_w = 0.f;
  float logical_h = 0.f;
  int physical_w = 0;
  int physical_h = 0;
  sg_pixel_format color_format = SG_PIXELFORMAT_BGRA8;
  sg_pixel_format depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
  int sample_count = 1;
  std::uint32_t sgl_ctx_id = 0;
  bool valid = false;
};
inline ActivePass g_active_pass;
// The scissor in force, in framebuffer pixels, or none for the whole target.
// sokol_gl records a scissor as a command in its own list, so a draw issued
// beside that list has to be told.
inline std::optional<std::array<int, 4>> g_pass_scissor;

// Draws issued outside sokol_gl, in paint order.
//
// sokol_gl records and draws at pass end, uploads its vertices once per
// sg_commit, and redraws the whole list if asked twice -- so flushing it
// mid-pass to make room for a direct draw would paint everything before the
// draw again at pass end, and drop everything recorded after it, whose
// vertices never reached the GPU. Its render layers are the supported way
// to interleave: record everything first, then draw layer, direct draw,
// layer. Queueing a direct draw closes the current layer and opens the next,
// and the pass flush walks them in order. The layer counter runs across
// passes until a commit rewinds sokol_gl, so a second pass on a shared
// context does not repaint the first pass's layer.
inline int g_sgl_layer = 0;
inline int g_pass_first_layer = 0;
struct PendingDirectDraw {
  std::uint32_t sgl_ctx_id = 0;
  int after_layer = 0;
  std::function<void()> draw;
};
inline std::vector<PendingDirectDraw> g_pending_direct_draws;

// The 2D modelview sokol_gl is holding, as the one Transform2D. sokol_gl
// won't say what matrix it has, and a direct shader quad has to land
// where its neighbouring sokol_gl draws land -- under a camera, a UI
// matrix, a rotation, or a detour's origin and scale. Every 2D push in
// this backend records itself here; texture frames save and restore the
// stack beside the modelview push they already make.
inline std::vector<Transform2D> g_direct_transforms;
inline void push_direct_transform(const Transform2D &t) {
  g_direct_transforms.push_back(g_direct_transforms.empty()
                                    ? t
                                    : g_direct_transforms.back() * t);
}
inline void pop_direct_transform() {
  if (!g_direct_transforms.empty())
    g_direct_transforms.pop_back();
}
inline Transform2D direct_transform() {
  return g_direct_transforms.empty() ? Transform2D{}
                                     : g_direct_transforms.back();
}

struct BlurPipelineState {
  sg_pipeline pip{};
  sg_shader shader{};
  bool ready = false;
  bool failed = false;
};
inline BlurPipelineState g_blur_pipeline;
inline BlurPipelineState g_color_pipeline;

} // namespace afterhours::graphics::metal_detail

#endif // AFTER_HOURS_SOKOL
