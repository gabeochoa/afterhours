#pragma once

#include "config.h"
#include "frame_loop.h"
#include "mouse_edges.h"
#include "window_helpers.h"
#include <algorithm>
#include <cmath>
#include <version>
#if defined(__cpp_lib_format) && __has_include(<format>) && \
    !defined(AFTER_HOURS_LEAN_LOGGING)
#include <format>
#endif
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace afterhours::graphics {
enum class DisplayMode { Windowed, Headless };

// Letterbox: loop owns texture, blit, swap. Manual: callback does.
enum class PresentMode { Manual, Letterbox };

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
  // Render-texture size; zero on an axis means the window size.
  int logical_width = 0;
  int logical_height = 0;

  int canvas_width() const { return logical_width > 0 ? logical_width : width; }
  int canvas_height() const {
    return logical_height > 0 ? logical_height : height;
  }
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

  // Letterbox callback must not bracket or present itself.
  PresentMode present = PresentMode::Manual;
  int logical_width = 0;  // 0 means width
  int logical_height = 0; // 0 means height
  // In the canvas, so captures carry it; headless reports the simulated rate.
  bool fps_overlay = false;
  // 0 runs until close or quit.
  int max_frames = 0;

  float time_scale = 1.0f;
  bool enable_msaa = true;
  int msaa_samples = 1;
  bool hidpi = false;
  int hidpi_scale = 2;

  int canvas_width() const { return logical_width > 0 ? logical_width : width; }
  int canvas_height() const {
    return logical_height > 0 ? logical_height : height;
  }

  // capture_scale over 1 wins over hidpi.
  Config graphics_config() const {
    Config cfg;
    cfg.display = display;
    cfg.width = width;
    cfg.height = height;
    cfg.logical_width = logical_width;
    cfg.logical_height = logical_height;
    cfg.title = title ? title : "Afterhours";
    cfg.time_scale = time_scale;
    cfg.target_fps = target_fps;
    cfg.config_flags = flags;
    cfg.enable_msaa = enable_msaa;
    cfg.msaa_samples = msaa_samples;
    cfg.audio = audio;
    cfg.hidpi = hidpi;
    cfg.hidpi_scale = hidpi_scale;
    if (capture_scale > 1) {
      cfg.hidpi = true;
      cfg.hidpi_scale = capture_scale;
    }
    return cfg;
  }

  float step_dt(float wall_dt, float scale = 1.f) const {
    return fixed_dt > 0.f ? fixed_dt : wall_dt * scale;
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
  // The same fit window_manager maps the mouse through.
  const auto [dest_w, dest_h] =
      letterbox_content_size(canvas_w, canvas_h, window_w, window_h);
  const auto [dest_x, dest_y] = window_centre_position(
      0, 0, window_w, window_h, dest_w, dest_h);
  pf.dest_x = static_cast<float>(dest_x);
  pf.dest_y = static_cast<float>(dest_y);
  pf.dest_w = static_cast<float>(dest_w);
  pf.dest_h = static_cast<float>(dest_h);
  pf.scale = dest_w > 0 ? static_cast<float>(canvas_w) / dest_w : 1.f;
  return pf;
}

struct RunState {
  bool active = false;
  PresentMode present = PresentMode::Manual;
  DisplayMode display = DisplayMode::Windowed;
  int window_width = 0;
  int window_height = 0;
  int logical_width = 0;
  int logical_height = 0;
  int frames = 0;
  int max_frames = 0;
  int swaps = 0;
  int skipped_swaps = 0;
  int screenshots = 0;
  int screenshots_failed = 0;
  bool fps_overlay = false;
  float frame_dt = 0.f; // what the callback is handed
  float fps = 0.f; // smoothed, 0 until the backend reports a frame time
  PresentedFrame presented{};

  bool letterboxed() const { return present == PresentMode::Letterbox; }
};

namespace detail {

struct RunBookkeeping {
  RunState state;
  std::filesystem::path pending_screenshot;
  struct Resize {
    int window_w = 0;
    int window_h = 0;
    int logical_w = 0;
    int logical_h = 0;
  };
  std::optional<Resize> pending_resize;
  double frame_started = -1.0;
};

inline RunBookkeeping &run_bookkeeping() {
  static RunBookkeeping book;
  return book;
}

inline void refresh_presented() {
  auto &state = run_bookkeeping().state;
  state.presented = presented_frame(state.logical_width, state.logical_height,
                                    state.window_width, state.window_height);
}

inline void begin_run(const RunConfig &cfg) {
  auto &book = run_bookkeeping();
  book = RunBookkeeping{};
  auto &state = book.state;
  state.active = true;
  state.present = cfg.present;
  state.display = cfg.display;
  state.window_width = cfg.width;
  state.window_height = cfg.height;
  state.logical_width = cfg.canvas_width();
  state.logical_height = cfg.canvas_height();
  state.max_frames = cfg.max_frames;
  state.fps_overlay = cfg.fps_overlay;
  refresh_presented();
}

// The finished run stays readable after run() returns.
inline void end_run() {
  auto &book = run_bookkeeping();
  book.state.active = false;
  book.pending_screenshot.clear();
  book.pending_resize.reset();
}

inline bool run_frame_budget_spent() {
  const auto &state = run_bookkeeping().state;
  return state.max_frames > 0 && state.frames >= state.max_frames;
}

inline void note_run_dt(float dt) {
  auto &state = run_bookkeeping().state;
  state.frame_dt = dt > 0.f ? dt : 0.f;
  if (!(dt > 0.f))
    return;
  const float now = 1.f / dt;
  state.fps = state.fps > 0.f ? state.fps * 0.9f + now * 0.1f : now;
}

// raylib ticks its timer in EndDrawing, which a hidden window skips, so a
// windowed loop measures the interval itself and the others keep the
// backend's simulated or callback dt.
inline void begin_run_frame(float backend_dt, double wall_now = -1.0) {
  auto &book = run_bookkeeping();
  const float dt = wall_now < 0.0    ? backend_dt
                   : book.frame_started >= 0.0
                       ? static_cast<float>(wall_now - book.frame_started)
                       : 0.f;
  if (wall_now >= 0.0)
    book.frame_started = wall_now;
  note_run_dt(dt);
}

// A minimised window gets no vsync either, but nobody is capturing it.
inline double run_frame_wait(int target_fps, double wall_now) {
  const auto &book = run_bookkeeping();
  if (book.frame_started < 0.0)
    return 0.0;
  const double period = 1.0 / static_cast<double>(target_fps > 0 ? target_fps : 60);
  return std::max(0.0, book.frame_started + period - wall_now);
}

inline float run_frame_dt() {
  const auto &state = run_bookkeeping().state;
  return state.active && state.letterboxed() ? state.frame_dt : 0.f;
}

struct FPSPanel {
  static constexpr int x = 8;
  static constexpr int y = 8;
  static constexpr int width = 96;
  static constexpr int height = 28;
  std::string text;
  unsigned char r = 0, g = 0, b = 0;
};

inline FPSPanel fps_panel() {
  FPSPanel panel;
  const float fps = run_bookkeeping().state.fps;
  if (!(fps > 0.f)) {
    panel.text = "-- FPS";
    panel.r = panel.g = panel.b = 200;
    return panel;
  }
#if defined(__cpp_lib_format) && __has_include(<format>) && \
    !defined(AFTER_HOURS_LEAN_LOGGING)
  panel.text = std::format("{:2} FPS", std::lround(fps));
#else
  const long rounded = std::lround(fps);
  panel.text = (rounded < 10 ? " " : "") + std::to_string(rounded) + " FPS";
#endif
  if (fps >= 30.f) {
    panel.g = 158;
    panel.b = 47;
  } else if (fps >= 15.f) {
    panel.r = 255;
    panel.g = 161;
  } else {
    panel.r = 230;
    panel.g = 41;
    panel.b = 55;
  }
  return panel;
}

inline std::vector<std::uint8_t>
composite_presented_rgba(const std::uint8_t *src, int src_w, int src_h,
                         int window_w, int window_h) {
  std::vector<std::uint8_t> out;
  if (!src || src_w <= 0 || src_h <= 0 || window_w <= 0 || window_h <= 0)
    return out;
  out.assign(static_cast<size_t>(window_w) * window_h * 4, 0);
  for (size_t i = 3; i < out.size(); i += 4)
    out[i] = 255;
  const PresentedFrame pf = presented_frame(src_w, src_h, window_w, window_h);
  const int dest_x = static_cast<int>(pf.dest_x);
  const int dest_y = static_cast<int>(pf.dest_y);
  const int dest_w = static_cast<int>(pf.dest_w);
  const int dest_h = static_cast<int>(pf.dest_h);
  if (dest_w <= 0 || dest_h <= 0)
    return out;
  for (int y = 0; y < dest_h; y++) {
    const float sy = std::clamp(
        (static_cast<float>(y) + 0.5f) * src_h / dest_h - 0.5f, 0.f,
        static_cast<float>(src_h - 1));
    const int y0 = static_cast<int>(sy);
    const int y1 = std::min(y0 + 1, src_h - 1);
    const float fy = sy - static_cast<float>(y0);
    for (int x = 0; x < dest_w; x++) {
      const float sx = std::clamp(
          (static_cast<float>(x) + 0.5f) * src_w / dest_w - 0.5f, 0.f,
          static_cast<float>(src_w - 1));
      const int x0 = static_cast<int>(sx);
      const int x1 = std::min(x0 + 1, src_w - 1);
      const float fx = sx - static_cast<float>(x0);
      std::uint8_t *dst =
          &out[(static_cast<size_t>(dest_y + y) * window_w + dest_x + x) * 4];
      for (int c = 0; c < 4; c++) {
        const float top = src[(static_cast<size_t>(y0) * src_w + x0) * 4 + c] *
                              (1.f - fx) +
                          src[(static_cast<size_t>(y0) * src_w + x1) * 4 + c] * fx;
        const float bottom =
            src[(static_cast<size_t>(y1) * src_w + x0) * 4 + c] * (1.f - fx) +
            src[(static_cast<size_t>(y1) * src_w + x1) * 4 + c] * fx;
        dst[c] = static_cast<std::uint8_t>(
            std::lround(top * (1.f - fy) + bottom * fy));
      }
    }
  }
  return out;
}

}

inline RunState runner_state() { return detail::run_bookkeeping().state; }

inline bool set_fps_overlay(bool on) {
  auto &state = detail::run_bookkeeping().state;
  if (!state.active || !state.letterboxed())
    return false;
  state.fps_overlay = on;
  return true;
}

// One presented-PNG request per frame; false if loop doesn't present.
inline bool request_presented_screenshot(const std::filesystem::path &path) {
  auto &book = detail::run_bookkeeping();
  if (!book.state.active || !book.state.letterboxed() || path.empty() ||
      !book.pending_screenshot.empty())
    return false;
  book.pending_screenshot = path;
  frame_loop::request_frame();
  return true;
}

// Between frames (no mid-pass texture swap); zero logical keeps canvas.
inline bool request_run_resize(int window_width, int window_height,
                               int logical_width = 0, int logical_height = 0) {
  auto &book = detail::run_bookkeeping();
  if (!book.state.active || !book.state.letterboxed() || window_width <= 0 ||
      window_height <= 0 || logical_width < 0 || logical_height < 0 ||
      (logical_width > 0) != (logical_height > 0))
    return false;
  book.pending_resize = detail::RunBookkeeping::Resize{
      window_width, window_height, logical_width, logical_height};
  frame_loop::request_frame();
  return true;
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
  if (const float dt = detail::run_frame_dt(); dt > 0.f)
    return dt;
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

namespace detail {

// Called once the frame is complete; backends log, this header cannot.
inline std::optional<bool> fulfill_presented_screenshot() {
  auto &book = run_bookkeeping();
  if (book.pending_screenshot.empty())
    return std::nullopt;
  const std::filesystem::path path = std::move(book.pending_screenshot);
  book.pending_screenshot.clear();
  std::error_code ec;
  if (path.has_parent_path())
    std::filesystem::create_directories(path.parent_path(), ec);
  const bool ok = capture_presented_frame(path, book.state.window_width,
                                          book.state.window_height);
  (ok ? book.state.screenshots : book.state.screenshots_failed)++;
  return ok;
}

inline std::optional<RunBookkeeping::Resize> take_pending_run_resize() {
  auto &book = run_bookkeeping();
  auto resize = book.pending_resize;
  book.pending_resize.reset();
  return resize;
}

// A refused texture resize leaves the state on the size the texture has.
inline bool note_run_resize(const RunBookkeeping::Resize &resize) {
  auto &state = run_bookkeeping().state;
  state.window_width = resize.window_w;
  state.window_height = resize.window_h;
  bool ok = true;
  if (resize.logical_w > 0 &&
      (resize.logical_w != state.logical_width ||
       resize.logical_h != state.logical_height)) {
    ok = resize_render_target(resize.logical_w, resize.logical_h);
    if (ok) {
      state.logical_width = resize.logical_w;
      state.logical_height = resize.logical_h;
    }
  }
  refresh_presented();
  return ok;
}

inline void note_run_window_size(int width, int height) {
  auto &state = run_bookkeeping().state;
  if (width <= 0 || height <= 0 ||
      (width == state.window_width && height == state.window_height))
    return;
  state.window_width = width;
  state.window_height = height;
  refresh_presented();
}

}

} // namespace afterhours::graphics
