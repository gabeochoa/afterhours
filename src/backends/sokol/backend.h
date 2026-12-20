#pragma once

// The sokol backend, declared. MetalPlatformAPI is reachable by games and
// by the input plugin, and the drawing bodies and a few tests name
// metal_detail state directly, so the struct, the state and the handles
// are here. The bodies, the callbacks, headless init and capture are in
// backend_impl.h. See docs/compiled_mode.md.
//
// Sokol's own declaration headers stay. The state below holds sg and sgl
// handles, an event callback takes a sapp_event, and the audit measured
// sokol declarations at 0.036s: they were never the cost. What left is
// afterhours' bodies, stb, the glue, log and time headers and the font
// helper, whose Font type the drawing API already includes where a unit
// draws.

#include "../../config.h"

#ifdef AFTER_HOURS_SOKOL

#include <concepts>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

#include "../../blend.h"
#include "../../graphics_common.h"
#include "../../logging.h"

// The implementation must be compiled in exactly one .cpp/.mm file with
// SOKOL_IMPL defined before including these headers, and that unit is
// still the game's: the Metal and Vulkan readback in it touches sokol's
// internals. SOKOL_NO_ENTRY because afterhours calls sapp_run() itself.
#ifndef SOKOL_NO_ENTRY
#define SOKOL_NO_ENTRY
#endif

#include <sokol/sokol_app.h>
#include <sokol/sokol_gfx.h>
#include <sokol/sokol_gl.h>

#include "metal_state.h"

// Offscreen render-texture helpers are drawing bodies. Forward-declare
// the few the headless frame path needs rather than including the draw
// API, and with it a font, into every graphics unit.
namespace afterhours {
graphics::RenderTextureType load_render_texture(int w, int h);
graphics::RenderTextureType load_render_texture_with_samples(int w, int h,
                                                             int samples);
graphics::RenderTextureType load_msaa_render_texture(int w, int h,
                                                     int samples);
void unload_render_texture(graphics::RenderTextureType &rt);
void begin_texture_mode(graphics::RenderTextureType &rt);
void end_texture_mode();
} // namespace afterhours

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
  float resolution[2] = {0.0f, 0.0f};
  float direction[2] = {0.0f, 0.0f};
};
inline std::unordered_map<uint32_t, ShaderRecord> g_shaders;
inline uint32_t g_active_shader_id = 0;

// Offscreen render target for headless (windowless) mode, created in metal_init.
inline RenderTextureType g_headless_rt{};
inline std::optional<std::pair<int, int>> g_pending_headless_size;
inline std::optional<std::pair<int, int>> g_headless_min_size;
inline int g_pending_headless_scale = 0;

// src-over for 2D drawing; sgl_defaults() loads a pipeline with blending off,
// which discarded every alpha byte. Opaque draws are unchanged (a=255).
inline sgl_pipeline g_blend_pip{};
// The other modes set_blend_mode swaps to.
inline sgl_pipeline g_blend_pip_additive{};
inline sgl_pipeline g_blend_pip_multiplied{};
inline sgl_pipeline g_blend_pip_premultiplied{};

// Separate-factor mapping and pipeline cache. Pipelines are immutable, so
// each distinct Separate gets its own, cached for the life of the process.
sg_blend_factor to_sg_factor(blend::Factor factor);

sg_blend_op to_sg_equation(blend::Equation equation);

std::unordered_map<std::string, sgl_pipeline> &separate_pipelines();

std::string separate_key(const blend::Separate &separate);

inline bool g_sgl_ready = false;

// sokol_gl, the blend pipelines and the fontstash context, once. Lazy
// because a headless init that never draws should not pay for them.
void ensure_sokol_gl_and_fonts();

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
void input_begin_frame();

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

void sokol_init_cb();

void sokol_frame_cb();

void sokol_cleanup_cb();

void sokol_event_cb(const sapp_event *ev);

} // namespace metal_detail

namespace metal_backend {

bool metal_init(const Config &cfg);

void metal_shutdown();

void ensure_registered();

// In the header on purpose, as the raylib backend's is: this reference is
// what pulls the backend object out of the archive in compiled mode.
namespace detail {
struct AutoRegister {
  AutoRegister() { ensure_registered(); }
};
inline AutoRegister auto_register{};
} // namespace detail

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
  static void init_window(int, int, const char *);
  static void close_window();
  static bool window_should_close();
  static bool is_window_ready();
  static bool is_window_fullscreen();
  static bool is_window_focused();
  static bool is_window_state(unsigned int flags);
  static bool is_window_hidden();
  static bool is_window_maximized();
  // sokol_app exposes one implicit monitor (the window's).
  static int get_monitor_count();
  static int get_monitor_width(int);
  static int get_monitor_height(int);
  static Vector2Type get_monitor_position(int);
  static const char *get_monitor_name(int);
  static int get_current_monitor();
  static Vector2Type get_window_scale_dpi();
  static Vector2Type get_window_position();
  static void set_window_position(int, int);
  static int get_render_width();
  static int get_render_height();
  static void hide_cursor();
  static void show_cursor();
  static void enable_cursor();
  static void disable_cursor();
  static bool is_cursor_hidden();
  static void set_mouse_cursor(int cursor);
  static void set_random_seed(unsigned int seed);
  static void set_shapes_texture(TextureType, RectangleType);
  static bool open_url(const char *url);
  static void toggle_fullscreen();

  static void toggle_borderless_windowed();

  static bool is_window_borderless_windowed();

  static void minimize_window();
  static void set_window_size(int w, int h);
  static void set_window_min_size(int w, int h);
  static bool window_resize_pending();
  static void set_window_state(unsigned int flags);
  static void clear_window_state(unsigned int flags);
  static unsigned int window_state();

  static void set_cursor_mode(CursorMode mode);

  // ── Config (legacy API -- prefer RunConfig fields) ──
  static void set_config_flags(unsigned int);
  static void set_target_fps(int fps);
  static void set_exit_key(int);
  static void set_trace_log_level(int);

  static void set_trace_log_level(TraceLogLevel);

  // ── Frame ──
  static void begin_drawing();

  static void end_drawing();

  static void clear_background(color_type c);

  template <typename C>
    requires(::afterhours::ColorLike<C> &&
             !std::same_as<std::remove_cvref_t<C>, color_type>)
  static void clear_background(C c) {
    clear_background(color_type{c.r, c.g, c.b, c.a});
  }

  // ── Screen / timing ──
  // Return logical (CSS) pixel dimensions, not framebuffer pixels.
  static int get_screen_width();
  static int get_screen_height();
  static float get_frame_time();
  static float get_fps();
  static double get_time();

  // ── Text measurement ──
  static int measure_text(const char *text, int font_size);

  // ── Screenshots ──
  // Headless, the offscreen target to a PNG. A window has no readback
  // here, so that case says so rather than writing nothing quietly.
  static void take_screenshot(const char *filename);
  static void set_render_texture_filter(RenderTextureType &rt, int filter);

  // ── Shaders ──
  static ShaderType load_shader(const char *vsFileName,
                                const char *fsFileName);
  // Sokol has no fallback program, so a live shader is simply one the
  // backend still holds. The registry lookup also catches a stale copy of
  // an unloaded handle and an id nobody issued.
  static bool is_shader_valid(const ShaderType &shader);
  static void unload_shader(ShaderType &shader);
  static int get_shader_location(ShaderType &shader, const char *uniformName);
  static void set_shader_value(ShaderType &shader, int locIndex, const void *value,
                               int uniformType);
  static ShaderType load_shader_from_memory(const char *, const char *);
  static int get_shader_location_attrib(ShaderType &, const char *);
  static void set_shader_value_v(ShaderType &shader, int locIndex,
                                 const void *value, int uniformType,
                                 int);
  static void set_shader_value_matrix(ShaderType &shader, int, MatrixType);
  static void set_shader_value_texture(ShaderType &shader, int,
                                       TextureType);
  static void begin_shader_mode(ShaderType &shader);
  static void end_shader_mode();

  // ── Input ──
  static bool is_key_pressed_repeat(int key);

  static bool is_key_pressed(int key);

  static bool is_key_down(int key);

  static bool is_key_released(int key);

  static int get_char_pressed();

  static int get_key_pressed();

  static bool is_mouse_button_pressed(int btn);

  static bool is_mouse_button_down(int btn);

  static bool is_mouse_button_released(int btn);

  static bool is_mouse_button_up(int btn);

  struct Vec2 {
    float x, y;
  };
  struct Camera2D {
    Vec2 offset;
    Vec2 target;
    float rotation;
    float zoom;
  };

  static Vec2 get_mouse_position();
  static Vec2 get_screen_to_world_2d(const Vec2 &position,
                                     const Camera2D &camera);
  static Vec2 get_world_to_screen_2d(const Vec2 &position,
                                     const Camera2D &camera);
  static void begin_mode_2d(const Camera2D &camera);
  static void end_mode_2d();

  static Vec2 get_mouse_delta();

  static float get_mouse_wheel_move();

  static Vec2 get_mouse_wheel_move_v();

  static bool get_mouse_wheel_precise();

  // ── Application control ──
  static void request_quit();

  // ── Unified run loop ──
  static void run(const RunConfig &cfg);

  static void run_headless(const RunConfig &cfg);};

// Sokol logs through afterhours already, so there is no route to install.
// Declared with the same spelling as raylib's so a game need not care.
void route_backend_logs(
    LogSeverity min_level = LogSeverity::LOG_INFO,
    std::function<bool(LogSeverity, std::string_view)> filter = {});

void clear_backend_log_route();

static_assert(PlatformBackend<MetalPlatformAPI>,
              "MetalPlatformAPI must satisfy PlatformBackend concept");

} // namespace afterhours::graphics

#ifndef AH_COMPILED
#include "backend_impl.h"
#endif

#endif // AFTER_HOURS_SOKOL
