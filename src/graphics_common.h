#pragma once

#include "config.h"
#include "frame_loop.h"
#include "mouse_edges.h"
#include <cmath>
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace afterhours::graphics {
enum class DisplayMode { Windowed, Headless };

enum class CursorMode { Free, Hidden, Captured };

inline CursorMode &cursor_mode_state() {
  static CursorMode mode = CursorMode::Free;
  return mode;
}

#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
inline CursorMode get_cursor_mode() { return cursor_mode_state(); }

inline void set_cursor_mode(CursorMode mode) {
  if (cursor_mode_state() == mode) return;
  cursor_mode_state() = mode;
}
#endif

enum class TraceLogLevel {
  All = 0,
  Trace,
  Debug,
  Info,
  Warning,
  Error,
  Fatal,
  None
};
} // namespace afterhours::graphics

#ifdef AFTER_HOURS_USE_RAYLIB

#if defined(__has_include)
#if __has_include(<raylib.h>)
namespace raylib {
#include <raylib.h>
#include <rlgl.h>
} // namespace raylib
#elif __has_include("raylib/raylib.h")
namespace raylib {
#include "raylib/raylib.h"
#include "raylib/rlgl.h"
} // namespace raylib
#else
#error "raylib headers not found"
#endif
#else
namespace raylib {
#include <raylib.h>
#include <rlgl.h>
} // namespace raylib
#endif

namespace afterhours::graphics {
using RenderTextureType = raylib::RenderTexture2D;
using ShaderType = raylib::Shader;
} // namespace afterhours::graphics

#elif defined(AFTER_HOURS_SOKOL)

namespace afterhours::graphics {
struct RenderTextureType {
  uint32_t color_img_id = 0;
  uint32_t depth_img_id = 0;
  uint32_t color_view_id = 0;
  uint32_t depth_view_id = 0;
  uint32_t tex_view_id = 0;
  uint32_t sampler_id = 0;
  uint32_t sgl_ctx_id = 0;
  uint32_t resolve_img_id = 0;
  uint32_t resolve_view_id = 0;
  int sample_count = 1;
  int width = 0;   // physical, i.e. logical * scale
  int height = 0;
  // Supersample factor. Drawing stays in logical coords (width / scale) and
  // rasterises into the denser texture. Uniform on both axes, matching
  // render_scale() and what the backends report for display DPI.
  int scale = 1;
};
struct ShaderType {
  uint32_t id = 0;
};
} // namespace afterhours::graphics

#elif defined(AFTER_HOURS_USE_PSX)

namespace afterhours::graphics {
struct RenderTextureType {
  int width = 0;
  int height = 0;
  uint64_t budget_id = 0;
};
struct ShaderType {
  uint32_t id = 0;
};
}

#else // no backend

namespace afterhours::graphics {
struct RenderTextureType {};
struct ShaderType {
  uint32_t id = 0;
};
} // namespace afterhours::graphics

#endif // AFTER_HOURS_USE_RAYLIB / AFTER_HOURS_SOKOL

namespace afterhours::graphics {
// Device-pixel scale when the render texture is supersampled (Config.hidpi).
// 1 = no scaling. Set by the active backend at init.
inline int &render_scale() {
  static int s = 1;
  return s;
}
} // namespace afterhours::graphics

namespace afterhours {

template <typename C>
concept ColorLike = requires(C c) {
  { c.r } -> std::convertible_to<unsigned char>;
  { c.g } -> std::convertible_to<unsigned char>;
  { c.b } -> std::convertible_to<unsigned char>;
  { c.a } -> std::convertible_to<unsigned char>;
};

} // namespace afterhours

#include "capture.h"

namespace afterhours::graphics {

// What the frame just ended asked the immediate-mode buffer to draw, and
// whether it took all of it. Sokol's buffers are fixed and a frame that
// overruns one does not fail -- it drops the rest of the frame in silence, so
// the window keeps whatever drew early and loses the chrome that draws late,
// which no geometry assertion can see. Vertices and commands are totals
// across every segment and pass of the frame, not the last buffer's.
// Backends with no such buffer report zero.
struct FrameDrawStats {
  std::uint64_t vertices = 0;
  std::uint64_t commands = 0;
  std::uint64_t uniforms = 0;
  // Segments drawn, and how many of them were flushed mid-frame to make room
  // rather than at the end of a pass.
  int segments = 0;
  int flushes = 0;
  int max_vertices = 0;
  int max_commands = 0;
  bool vertices_full = false;
  bool uniforms_full = false;
  bool commands_full = false;
  bool stack_overflow = false;
  bool stack_underflow = false;
  bool no_context = false;
  [[nodiscard]] bool any_error() const {
    return vertices_full || uniforms_full || commands_full || stack_overflow ||
           stack_underflow || no_context;
  }
  // The overrun itself, as against a matrix stack somebody unbalanced.
  [[nodiscard]] bool overran() const {
    return vertices_full || uniforms_full || commands_full;
  }
};

namespace detail {
inline FrameDrawStats &frame_draw_stats_current() {
  static FrameDrawStats stats;
  return stats;
}
inline FrameDrawStats &frame_draw_stats_last() {
  static FrameDrawStats stats;
  return stats;
}
} // namespace detail

inline FrameDrawStats frame_draw_stats() {
  return detail::frame_draw_stats_last();
}

// The depth attachment a window asks for. DepthStencil is what every backend
// has always made, so it stays the default. A two-dimensional interface whose
// pipelines test depth with ALWAYS -- draw order and scissors do the work --
// can say None and keep neither the window's depth texture nor one on the
// render textures the backend creates for it. Depth keeps depth and drops the
// stencil nobody asked for.
//
// Honoured by sokol on Metal, windowed and headless. Raylib owns its window's
// framebuffer through GLFW and the other sokol APIs create their swapchains
// elsewhere, so they warn and keep what they had rather than pretending.
enum class DepthFormat { DepthStencil, Depth, None };

// Where sokol-gl's segment sizes come from. Fixed takes the two numbers in the
// config. WindowArea derives them from the logical window and re-derives them
// when a resize crosses a size bucket, which is the only version that is
// right on a laptop and a tall external display without keeping the tall
// display's buffers on the laptop. Since a full segment flushes, neither
// setting decides how much a frame may draw: they decide how often a big frame
// flushes and how much memory sits there while nothing does.
enum class DrawBufferSizing { Fixed, WindowArea };

struct DrawBufferSizes {
  int vertices = 0;
  int commands = 0;
  bool operator==(const DrawBufferSizes &) const = default;
};

// The WindowArea policy, as a function a caller can ask before it commits to
// it. Logical pixels, not drawable pixels: content density follows the layout,
// and a Retina window draws the same interface into four times the pixels.
//
// A vertex for every sixteen logical pixels and a command for every 256, each
// rounded up to a power of two so a drag does not reallocate per point, and
// neither above the old fixed default. That ceiling is what the flush bought:
// a frame bigger than the segment continues in another one, so sizing a
// segment to the densest frame anyone measured would only hold memory to save
// a flush. At 1710x1074 this gives 131,072 vertices and 8,192 commands, half
// and an eighth of the fixed default; at 1890x3360 it gives 262,144 and
// 32,768, because a tall display runs out of commands first.
inline DrawBufferSizes draw_buffer_sizes_for_window(int width, int height) {
  const long long area =
      width > 0 && height > 0 ? 1LL * width * height : 0;
  const auto bucket = [](long long want, int floor, int ceiling) {
    int size = floor;
    while (size < ceiling && size < want)
      size *= 2;
    return size;
  };
  return {bucket(area / 16, 1 << 15, 1 << 18),
          bucket(area / 256, 1 << 12, 1 << 16)};
}

// What the graphics device is holding, item by item. A device total says
// "graphics" and nothing else, and memory work cannot attribute it: one census
// of a 3420x2148 drawable found 155 MB allocated where the app's own textures
// were 3.4 MB, the rest being a depth texture nobody sampled, a third drawable
// and draw buffers sized for no particular window.
enum class GraphicsAllocationKind {
  Buffer,
  Image,
  // Sokol-gfx's own uniform rings, which are in no pool and are large enough
  // that leaving them out would make the sum lie by megabytes.
  UniformBuffer,
  // The window's textures, read from the swapchain the last frame drew into.
  // A census must not acquire a drawable to look at one, so the drawable here
  // is that frame's, and drawable_count says how many the layer may hold --
  // multiplying the two would claim memory the layer may not have taken yet.
  WindowDrawable,
  WindowDepth,
  WindowMsaaColor
};

struct GraphicsAllocation {
  GraphicsAllocationKind kind = GraphicsAllocationKind::Buffer;
  // The sokol handle, or 0 for an allocation sokol does not name. Slot is the
  // in-flight copy: a streamed buffer has two, and both are real memory.
  std::uint32_t id = 0;
  int slot = 0;
  std::uint64_t allocated_bytes = 0;
  int width = 0;
  int height = 0;
  int sample_count = 1;
  // What it is for ("depth attachment", "vertex buffer"), and Metal's label
  // where there is one. Sokol only labels resources in a debug build, so a
  // release census identifies an allocation by use, size and handle.
  std::string use;
  std::string label;
};

struct GraphicsCensus {
  bool available = false;
  std::string unavailable_reason;
  // The device's own total. It will not equal the sum below: the driver holds
  // command buffers, pipeline state and the layer's other drawables, and none
  // of those is an allocation this backend can name.
  std::uint64_t device_allocated_bytes = 0;
  // How many drawables the window's layer may hold right now, 0 with no window.
  int drawable_count = 0;
  std::vector<GraphicsAllocation> allocations;
  [[nodiscard]] std::uint64_t bytes(GraphicsAllocationKind kind) const {
    std::uint64_t total = 0;
    for (const auto &allocation : allocations)
      if (allocation.kind == kind)
        total += allocation.allocated_bytes;
    return total;
  }
  [[nodiscard]] std::uint64_t named_bytes() const {
    std::uint64_t total = 0;
    for (const auto &allocation : allocations)
      total += allocation.allocated_bytes;
    return total;
  }
};

struct Config {
  DisplayMode display = DisplayMode::Windowed;
  int width = 1280;
  int height = 720;
  std::string title = "Afterhours";
  float time_scale = 1.0f;
  bool uncapped_fps = false;
  int target_fps = 60;
  unsigned int config_flags = 0;
  bool enable_msaa = true;
  int msaa_samples = 1;
  bool audio = false;
  // Supersample the render texture at design*dpi (crisp on Retina); game keeps
  // logical coords. Honoured by raylib windowed and sokol headless capture.
  bool hidpi = false;
  // Supersample factor used when hidpi is set and there is no display to query
  // (headless capture). 2 matches a typical Retina window.
  int hidpi_scale = 2;
  // Sokol's immediate-mode buffers, per segment. A frame that fills one is
  // flushed and continues in another, so these say how often that happens
  // rather than how much a frame may draw -- except for one primitive, which
  // still has to fit. Ignored where there is no such buffer.
  int draw_buffer_vertices = 1 << 18;
  int draw_buffer_commands = 1 << 16;
  // As above: where those two numbers come from, and whether a frame that
  // overran a whole segment doubles the buffer that ran out at the next frame
  // boundary. Growth is for the case a flush cannot help -- one primitive
  // bigger than a segment -- so the frame that overran still lost draws and
  // said so in frame_draw_stats(); the next one fits.
  DrawBufferSizing draw_buffer_sizing = DrawBufferSizing::Fixed;
  bool grow_draw_buffers_on_overrun = false;
  DepthFormat depth_format = DepthFormat::DepthStencil;
  // Drawables the window's layer may hold, 0 for the backend's default.
  // Metal takes 2 or 3 and defaults to 3, although sokol's semaphore admits
  // two frames in flight; the third is a whole drawable held for a frame
  // nobody submits. A live resize needs it back for its length -- with two
  // throughout, a drag paints about half the sizes it applies and lags the
  // window -- so the backend raises the count when a drag starts and lowers
  // it again when the drag ends, unless this says not to.
  int drawable_count = 0;
  bool third_drawable_during_live_resize = true;
};

template <typename T>
concept GraphicsBackend =
    requires(T t, const Config &cfg, const std::filesystem::path &path) {
      { t.init(cfg) } -> std::same_as<bool>;
      { t.shutdown() } -> std::same_as<void>;
      { t.is_headless() } -> std::same_as<bool>;
      { t.begin_frame() } -> std::same_as<void>;
      { t.end_frame() } -> std::same_as<void>;
      { t.capture_frame(path) } -> std::same_as<bool>;
      { t.get_render_texture() } -> std::same_as<RenderTextureType &>;
      { t.get_delta_time() } -> std::same_as<float>;
    };

template <typename T>
concept PlatformBackend = requires {
  // ── Window lifecycle ──
  { T::init_window(int{}, int{}, std::declval<const char *>()) } -> std::same_as<void>;
  { T::close_window() } -> std::same_as<void>;
  { T::window_should_close() } -> std::same_as<bool>;
  { T::is_window_ready() } -> std::same_as<bool>;
  { T::is_window_fullscreen() } -> std::same_as<bool>;
  { T::is_window_borderless_windowed() } -> std::same_as<bool>;
  { T::is_window_focused() } -> std::same_as<bool>;
  { T::toggle_fullscreen() } -> std::same_as<void>;
  { T::toggle_borderless_windowed() } -> std::same_as<void>;
  { T::minimize_window() } -> std::same_as<void>;
  { T::set_window_size(int{}, int{}) } -> std::same_as<void>;
  { T::set_window_min_size(int{}, int{}) } -> std::same_as<void>;
  { T::window_resize_pending() } -> std::same_as<bool>;
  { T::set_window_state(unsigned{}) } -> std::same_as<void>;
  { T::clear_window_state(unsigned{}) } -> std::same_as<void>;
  { T::window_state() } -> std::same_as<unsigned>;

  // ── Config ──
  { T::set_config_flags(unsigned{}) } -> std::same_as<void>;
  { T::set_target_fps(int{}) } -> std::same_as<void>;
  { T::set_exit_key(int{}) } -> std::same_as<void>;
  { T::set_trace_log_level(int{}) } -> std::same_as<void>;
  { T::set_trace_log_level(TraceLogLevel{}) } -> std::same_as<void>;

  // ── Frame ──
  { T::begin_drawing() } -> std::same_as<void>;
  { T::end_drawing() } -> std::same_as<void>;
  requires afterhours::ColorLike<typename T::color_type>;
  {
    T::clear_background(std::declval<typename T::color_type>())
  } -> std::same_as<void>;

  // ── Screen / timing ──
  { T::get_screen_width() } -> std::same_as<int>;
  { T::get_screen_height() } -> std::same_as<int>;
  { T::get_frame_time() } -> std::same_as<float>;
  { T::get_fps() } -> std::same_as<float>;
  { T::get_time() } -> std::same_as<double>;

  // ── Text measurement ──
  { T::measure_text(std::declval<const char *>(), int{}) } -> std::same_as<int>;

  // ── Screenshots ──
  { T::take_screenshot(std::declval<const char *>()) } -> std::same_as<void>;
  { T::set_render_texture_filter(std::declval<RenderTextureType &>(), int{}) } -> std::same_as<void>;

  // ── Shaders ──
  { T::load_shader(std::declval<const char *>(), std::declval<const char *>()) } -> std::same_as<ShaderType>;
  { T::is_shader_valid(std::declval<const ShaderType &>()) } -> std::same_as<bool>;
  { T::unload_shader(std::declval<ShaderType &>()) } -> std::same_as<void>;
  { T::get_shader_location(std::declval<ShaderType &>(), std::declval<const char *>()) } -> std::same_as<int>;
  {
    T::set_shader_value(std::declval<ShaderType &>(), int{},
                        std::declval<const void *>(), int{})
  } -> std::same_as<void>;
  {
    T::set_shader_value_v(std::declval<ShaderType &>(), int{},
                          std::declval<const void *>(), int{}, int{})
  } -> std::same_as<void>;
  { T::load_shader_from_memory(std::declval<const char *>(), std::declval<const char *>()) } -> std::same_as<ShaderType>;
  { T::get_shader_location_attrib(std::declval<ShaderType &>(), std::declval<const char *>()) } -> std::same_as<int>;
  { T::get_monitor_count() } -> std::same_as<int>;
  { T::get_monitor_width(int{}) } -> std::same_as<int>;
  { T::get_monitor_height(int{}) } -> std::same_as<int>;
  { T::get_monitor_position(int{}) } -> std::same_as<Vector2Type>;
  { T::get_monitor_name(int{}) } -> std::same_as<const char *>;
  { T::get_current_monitor() } -> std::same_as<int>;
  { T::get_window_scale_dpi() } -> std::same_as<Vector2Type>;
  { T::get_window_position() } -> std::same_as<Vector2Type>;
  { T::set_window_position(int{}, int{}) } -> std::same_as<void>;
  { T::get_render_width() } -> std::same_as<int>;
  { T::get_render_height() } -> std::same_as<int>;
  { T::is_window_state(0u) } -> std::same_as<bool>;
  { T::is_window_hidden() } -> std::same_as<bool>;
  { T::is_window_maximized() } -> std::same_as<bool>;
  { T::hide_cursor() } -> std::same_as<void>;
  { T::show_cursor() } -> std::same_as<void>;
  { T::enable_cursor() } -> std::same_as<void>;
  { T::disable_cursor() } -> std::same_as<void>;
  { T::is_cursor_hidden() } -> std::same_as<bool>;
  { T::set_mouse_cursor(int{}) } -> std::same_as<void>;
  { T::set_random_seed(0u) } -> std::same_as<void>;
  { T::set_shapes_texture(std::declval<TextureType>(), std::declval<RectangleType>()) } -> std::same_as<void>;
  { T::open_url(std::declval<const char *>()) } -> std::same_as<bool>;
  {
    T::set_shader_value_matrix(std::declval<ShaderType &>(), int{},
                               std::declval<MatrixType>())
  } -> std::same_as<void>;
  {
    T::set_shader_value_texture(std::declval<ShaderType &>(), int{},
                                std::declval<TextureType>())
  } -> std::same_as<void>;
  { T::begin_shader_mode(std::declval<ShaderType &>()) } -> std::same_as<void>;
  { T::end_shader_mode() } -> std::same_as<void>;

  // ── Input: keyboard ──
  { T::is_key_pressed(int{}) } -> std::same_as<bool>;
  { T::is_key_down(int{}) } -> std::same_as<bool>;
  { T::is_key_released(int{}) } -> std::same_as<bool>;
  { T::is_key_pressed_repeat(int{}) } -> std::same_as<bool>;
  { T::get_char_pressed() } -> std::same_as<int>;

  // ── Input: mouse ──
  { T::is_mouse_button_pressed(int{}) } -> std::same_as<bool>;
  { T::is_mouse_button_down(int{}) } -> std::same_as<bool>;
  { T::is_mouse_button_released(int{}) } -> std::same_as<bool>;
  { T::is_mouse_button_up(int{}) } -> std::same_as<bool>;
  { T::get_mouse_wheel_move() } -> std::same_as<float>;
  {
    T::get_screen_to_world_2d(std::declval<typename T::Vec2>(),
                              std::declval<typename T::Camera2D>())
  } -> std::same_as<typename T::Vec2>;
  {
    T::get_world_to_screen_2d(std::declval<typename T::Vec2>(),
                              std::declval<typename T::Camera2D>())
  } -> std::same_as<typename T::Vec2>;
  { T::begin_mode_2d(std::declval<typename T::Camera2D>()) } -> std::same_as<void>;
  { T::end_mode_2d() } -> std::same_as<void>;

  // ── Application control ──
  { T::request_quit() } -> std::same_as<void>;
};

struct RunConfig {
  int width = 1280;
  int height = 720;
  // Initial window position (screen coordinates). Negative leaves the
  // backend's default placement. Honored by raylib (at creation, before the
  // first frame); sokol's sapp_desc has no position field, so it is ignored
  // there with a warning.
  int window_x = -1;
  int window_y = -1;
  const char *title = "Afterhours Replace Me";
  int target_fps = 60;
  unsigned int flags = 0;

  // Headless skips the window. run() used to open one unconditionally, so
  // --headless was parsed and did nothing.
  DisplayMode display = DisplayMode::Windowed;

  bool audio = false;

  bool enable_file_drop = false;
  bool macos_forward_cmd_chords = false;

  float fixed_dt = 0.f;
  int sim_steps = 1;

  int capture_scale = 1;

  // As Config: sokol's immediate-mode buffer sizes per segment, where they
  // come from, the depth attachment, and the drawable count.
  int draw_buffer_vertices = 1 << 18;
  int draw_buffer_commands = 1 << 16;
  DrawBufferSizing draw_buffer_sizing = DrawBufferSizing::Fixed;
  bool grow_draw_buffers_on_overrun = false;
  DepthFormat depth_format = DepthFormat::DepthStencil;
  int drawable_count = 0;
  bool third_drawable_during_live_resize = true;

  float step_dt(float wall_dt, float time_scale = 1.f) const {
    return fixed_dt > 0.f ? fixed_dt : wall_dt * time_scale;
  }
  int step_count() const {
    return fixed_dt > 0.f && sim_steps > 0 ? sim_steps : 1;
  }

  std::function<void()> init = nullptr;
  std::function<void()> frame = nullptr;
  std::function<void()> cleanup = nullptr;

  frame_loop::Mode frame_mode = frame_loop::Mode::Continuous;
};

struct PresentedFrame {
  int window_w = 0;
  int window_h = 0;
  int canvas_w = 0;
  int canvas_h = 0;
  float dest_x = 0.f;
  float dest_y = 0.f;
  float dest_w = 0.f;
  float dest_h = 0.f;
  float scale = 1.f;
};

inline PresentedFrame presented_frame(int canvas_w, int canvas_h, int window_w,
                                      int window_h) {
  PresentedFrame pf;
  pf.canvas_w = canvas_w;
  pf.canvas_h = canvas_h;
  pf.window_w = window_w;
  pf.window_h = window_h;
  pf.dest_w = static_cast<float>(window_w);
  pf.dest_h = static_cast<float>(window_h);
  if (canvas_w <= 0 || canvas_h <= 0 || window_w <= 0 || window_h <= 0)
    return pf;
  int dest_w = window_w;
  int dest_h = static_cast<int>(
      std::round(static_cast<double>(dest_w) * canvas_h / canvas_w));
  if (dest_h > window_h) {
    dest_h = window_h;
    dest_w = static_cast<int>(
        std::round(static_cast<double>(dest_h) * canvas_w / canvas_h));
  }
  pf.dest_x = static_cast<float>((window_w - dest_w) / 2);
  pf.dest_y = static_cast<float>((window_h - dest_h) / 2);
  pf.dest_w = static_cast<float>(dest_w);
  pf.dest_h = static_cast<float>(dest_h);
  pf.scale = dest_w > 0 ? static_cast<float>(canvas_w) / dest_w : 1.f;
  return pf;
}

struct BackendInterface {
  bool (*init)(const Config &) = nullptr;
  void (*shutdown)() = nullptr;
  void (*begin_frame)() = nullptr;
  void (*end_frame)() = nullptr;
  bool (*capture_frame)(const std::filesystem::path &) = nullptr;
  bool (*capture_presented_frame)(const std::filesystem::path &, int, int) =
      nullptr;
  float (*get_delta_time)() = nullptr;
  bool (*is_headless)() = nullptr;
  RenderTextureType &(*get_render_texture)() = nullptr;
  bool (*resize_render_target)(int, int, int) = nullptr;
  GraphicsCensus (*census)() = nullptr;
};

namespace detail {
inline BackendInterface &backend_storage() {
  static BackendInterface backend{};
  return backend;
}
} // namespace detail

inline void register_backend(const BackendInterface &backend) {
  detail::backend_storage() = backend;
}

inline const BackendInterface &get_backend() {
  return detail::backend_storage();
}

namespace detail {

struct AutoCaptureState {
  int interval = 0;
  std::filesystem::path directory;
  bool enabled = false;
};

inline AutoCaptureState &auto_capture_state() {
  static AutoCaptureState state{};
  return state;
}

inline int &frame_count() {
  static int count = 0;
  return count;
}

inline RenderTextureType &dummy_texture() {
  static RenderTextureType tex{};
  return tex;
}

} // namespace detail

inline bool init(const Config &cfg) {
  detail::frame_count() = 0;
  auto &backend = get_backend();
  if (backend.init) {
    return backend.init(cfg);
  }
  return false;
}

inline void shutdown() {
  auto &backend = get_backend();
  if (backend.shutdown) {
    backend.shutdown();
  }
  auto &state = detail::auto_capture_state();
  state.enabled = false;
  state.interval = 0;
  state.directory.clear();
}

inline void begin_frame() {
  capture::begin_frame();
  auto &backend = get_backend();
  if (backend.begin_frame) {
    backend.begin_frame();
  }
}

inline bool capture_frame(const std::filesystem::path &path) {
  auto &backend = get_backend();
  if (backend.capture_frame) {
    return backend.capture_frame(path);
  }
  return false;
}

inline bool capture_presented_frame(const std::filesystem::path &path,
                                    int window_w, int window_h) {
  auto &backend = get_backend();
  if (backend.capture_presented_frame) {
    return backend.capture_presented_frame(path, window_w, window_h);
  }
  return false;
}

inline void end_frame() {
  mouse_edges::close_frame();
  auto &backend = get_backend();
  if (backend.end_frame) {
    backend.end_frame();
  }
  detail::frame_count()++;
  auto &state = detail::auto_capture_state();
  if (state.enabled && state.interval > 0) {
    if (detail::frame_count() % state.interval == 0) {
      auto filename = "frame_" + std::to_string(detail::frame_count()) + ".png";
      auto path = state.directory / filename;
      capture_frame(path);
    }
  }
}

inline void capture_every_n_frames(int n, const std::filesystem::path &dir) {
  auto &state = detail::auto_capture_state();
  if (n <= 0) {
    state.enabled = false;
    state.interval = 0;
    state.directory.clear();
    return;
  }
  state.interval = n;
  state.directory = dir;
  state.enabled = true;
  std::filesystem::create_directories(dir);
}

inline void stop_auto_capture() {
  auto &state = detail::auto_capture_state();
  state.enabled = false;
  state.interval = 0;
  state.directory.clear();
}

inline float get_delta_time() {
  auto &backend = get_backend();
  if (backend.get_delta_time) {
    return backend.get_delta_time();
  }
  return 0.0f;
}

inline bool is_headless() {
  auto &backend = get_backend();
  if (backend.is_headless) {
    return backend.is_headless();
  }
  return false;
}

inline int get_frame_count() { return detail::frame_count(); }

inline std::uint64_t &context_epoch() {
  static std::uint64_t epoch = 0;
  return epoch;
}

inline void bump_context_epoch() { ++context_epoch(); }

inline RenderTextureType &get_render_texture() {
  auto &backend = get_backend();
  if (backend.get_render_texture) {
    return backend.get_render_texture();
  }
  return detail::dummy_texture();
}

inline bool resize_render_target(int logical_w, int logical_h, int scale = 0) {
  auto &backend = get_backend();
  if (backend.resize_render_target) {
    return backend.resize_render_target(logical_w, logical_h, scale);
  }
  return false;
}

// Metal's own allocatedSize for every buffer, image and window texture the
// backend can name. Other backends say why they cannot answer instead of
// returning an empty list that reads as "nothing allocated".
inline GraphicsCensus graphics_census() {
  auto &backend = get_backend();
  if (backend.census)
    return backend.census();
  GraphicsCensus census;
  census.unavailable_reason =
      "no graphics backend is registered, so there is no device to ask";
  return census;
}

} // namespace afterhours::graphics
