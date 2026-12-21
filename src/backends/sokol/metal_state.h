#pragma once

#include "../../config.h"
#include "../../frame_loop.h"

#ifdef AFTER_HOURS_SOKOL

#include <cstdint>
#include <fontstash/fontstash.h>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>
// For sapp_dpi_scale/sapp_width/sapp_height used by the shim accessors below.
// Declarations only (no SOKOL_IMPL); include-guard makes this safe to repeat.
#include <sokol/sokol_app.h>

// libobjc's pool, declared rather than imported: this header is included by
// plain C++ translation units, and the frame pool must not be the reason a
// consumer needs an Objective-C++ one.
#if defined(__APPLE__)
extern "C" void *objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void *pool);
#endif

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
// A frame is open between begin_drawing and end_drawing, however many passes
// it takes: a texture pass in the middle, and begin_drawing again to resume
// the swapchain or the headless target, are the same frame. That is the scope
// the Metal objects below need, and the reason this is a flag and not a count
// -- the resume has no matching end of its own.
inline bool g_frame_open = false;
inline void *g_frame_pool = nullptr;

// sg_begin_pass on Metal autoreleases a command buffer, a render-pass
// descriptor and its attachment descriptors, inside the library, owned by
// nobody. A Cocoa run loop drains those every iteration; a render loop is not
// a run loop, so without a pool here they live for the life of the process --
// hanabi measured one of each per frame, about 2.5 KB a frame and 9 MB a
// minute, never returned (#145). The pool belongs to the frame that created
// them, so every consumer gets it without knowing it exists.
inline void push_frame_pool() {
#if defined(__APPLE__)
  g_frame_pool = objc_autoreleasePoolPush();
#endif
}

inline void pop_frame_pool() {
#if defined(__APPLE__)
  if (g_frame_pool)
    objc_autoreleasePoolPop(g_frame_pool);
#endif
  g_frame_pool = nullptr;
}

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

} // namespace afterhours::graphics::metal_detail

#endif // AFTER_HOURS_SOKOL
