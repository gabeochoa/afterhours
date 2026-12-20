#pragma once

#include "../../config.h"
#include "../../frame_loop.h"
#include "../../graphics_types.h"

#ifdef AFTER_HOURS_SOKOL

#include <algorithm>
#include <cstdint>
#include <fontstash/fontstash.h>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>
// For sapp_dpi_scale/sapp_width/sapp_height below, and the sg handles the
// blur pipeline holds. Declarations only (no SOKOL_IMPL); the include
// guards make this safe to repeat. This header can now arrive before
// backend.h, through a font helper, so it makes the same NO_ENTRY choice
// backend.h would have: afterhours calls sapp_run() itself.
#ifndef SOKOL_NO_ENTRY
#define SOKOL_NO_ENTRY
#endif
#include <sokol/sokol_app.h>
#include <sokol/sokol_gfx.h>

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

struct BlurPipelineState {
  sg_pipeline pip{};
  sg_shader shader{};
  bool ready = false;
  bool failed = false;
};
inline BlurPipelineState g_blur_pipeline;

// Offscreen render target for headless (windowless) mode, created in metal_init.
inline RenderTextureType g_headless_rt{};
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

} // namespace afterhours::graphics::metal_detail

#endif // AFTER_HOURS_SOKOL
