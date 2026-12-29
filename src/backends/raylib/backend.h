// vendor/afterhours/src/graphics/raylib/raylib_backend.h
// Raylib backend implementation - header-only
//
// Include this header in exactly one translation unit to register the raylib
// backend. Alternatively, call
// afterhours::graphics::raylib::ensure_registered() before init().

#pragma once

#ifdef AFTER_HOURS_USE_RAYLIB

#include "../../file_drop.h"
#include "../../gestures_macos.h"
#include "../../graphics_common.h"
#include "../../window_events.h"
#include "font_helper.h"
#include <cstdint>
#include <vector>

#include "texture_mode.h"

#include "headless.h"
#include "windowed.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

namespace afterhours::graphics {

namespace raylib_backend {

// Backend storage using std::variant for runtime selection
using Backend = std::variant<std::monostate, RaylibWindowed, RaylibHeadless>;

inline Backend &storage() {
  static Backend backend;
  return backend;
}

inline bool &audio_opened() {
  static bool opened = false;
  return opened;
}

inline void open_audio() {
  raylib::InitAudioDevice();
  audio_opened() = raylib::IsAudioDeviceReady();
  if (!audio_opened())
    log_warn("audio requested but no audio device could be opened");
}

inline void close_audio() {
  if (!audio_opened())
    return;
  raylib::CloseAudioDevice();
  audio_opened() = false;
}

inline bool raylib_init(const Config &cfg) {
  bool ok = false;
  if (cfg.display == DisplayMode::Headless) {
    storage() = RaylibHeadless{};
    ok = std::get<RaylibHeadless>(storage()).init(cfg);
    // A window would have built raylib's default font; headless, load the
    // bundled face now so the first loading screen has text and a missing
    // bundle is one clear log line at startup, not blank screens later.
    if (ok)
      (void)ensure_default_font();
  } else {
    storage() = RaylibWindowed{};
    ok = std::get<RaylibWindowed>(storage()).init(cfg);
  }
  if (ok && cfg.audio)
    open_audio();
  return ok;
}

inline std::optional<std::pair<int, int>> &pending_window_size();
inline bool &pass_active();

inline void raylib_shutdown() {
  pending_window_size().reset();
  pass_active() = false;
  close_audio();
  std::visit(
      [](auto &backend) {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          backend.shutdown();
        }
      },
      storage());
  storage() = std::monostate{};
  bump_context_epoch();
}

inline bool host_input_activity() {
  static raylib::Vector2 last_mouse{-1.f, -1.f};
  const raylib::Vector2 mouse = raylib::GetMousePosition();
  bool active = mouse.x != last_mouse.x || mouse.y != last_mouse.y ||
                raylib::GetMouseWheelMove() != 0.f ||
                raylib::IsWindowResized();
  last_mouse = mouse;
  for (int b = 0; b < 7 && !active; b++)
    active = raylib::IsMouseButtonDown(b);
  for (int k = 32; k < 512 && !active; k++)
    active = raylib::IsKeyDown(k);
  return active;
}

inline void poll_window_events() {
  using namespace window_events;
  static float last_dpi = 0.f;
  static bool was_occluded = false;
  if (!raylib::IsWindowReady())
    return;
  const auto dpi = raylib::GetWindowScaleDPI();
  const float scale = dpi.x;
  const bool occ = raylib::IsWindowHidden() || raylib::IsWindowMinimized();
  if (occ != was_occluded) {
    push({occ ? Type::Occluded : Type::Revealed, raylib::GetScreenWidth(),
          raylib::GetScreenHeight(), scale});
    was_occluded = occ;
  }
  if (raylib::IsWindowResized())
    push({Type::Resized, raylib::GetScreenWidth(), raylib::GetScreenHeight(),
          scale});
  if (last_dpi > 0.f && scale > 0.f && scale != last_dpi)
    push({Type::ScaleChanged, raylib::GetScreenWidth(),
          raylib::GetScreenHeight(), scale});
  if (scale > 0.f)
    last_dpi = scale;
}

// A resize asked for at any moment, applied between passes. SetWindowSize
// inside the render-texture pass crashed a consumer's settings screen on
// macOS, and the sokol backend already worked this way on both its paths --
// headless requests wait for begin_drawing, Cocoa schedules its own apply --
// so raylib was the one backend where the call site had to know. Sizes are
// logical; the Windows DPI conversion window_manager used to own lives here,
// where the window is.
inline std::optional<std::pair<int, int>> &pending_window_size() {
  static std::optional<std::pair<int, int>> pending;
  return pending;
}
inline std::optional<std::pair<int, int>> &headless_min_size() {
  static std::optional<std::pair<int, int>> minimum;
  return minimum;
}
inline bool &pass_active() {
  static bool active = false;
  return active;
}
inline bool &window_size_applied() {
  static bool applied = false;
  return applied;
}
inline bool raylib_window_size_applied() { return window_size_applied(); }

inline void raylib_request_window_size(int width, int height) {
  constexpr int MAX_SIZE = 16384;
  if (width <= 0 || height <= 0 || width > MAX_SIZE || height > MAX_SIZE)
    return;
  if (headless_min_size()) {
    width = std::max(width, headless_min_size()->first);
    height = std::max(height, headless_min_size()->second);
  }
  pending_window_size() = std::pair{width, height};
}

inline void raylib_apply_pending_window_size() {
  if (!pending_window_size() || pass_active())
    return;
  const auto [width, height] = *pending_window_size();
  pending_window_size().reset();
  if (auto *headless = std::get_if<RaylibHeadless>(&storage())) {
    headless->resize_render_target(width, height, 0);
    return;
  }
  if (!raylib::IsWindowReady())
    return;
  window_size_applied() = true;
#if defined(_WIN32)
  const auto scale = raylib::GetWindowScaleDPI();
  raylib::SetWindowSize(
      static_cast<int>(std::round(width * std::max(1.0f, scale.x))),
      static_cast<int>(std::round(height * std::max(1.0f, scale.y))));
#else
  raylib::SetWindowSize(width, height);
#endif
}

inline void raylib_begin_frame() {
  raylib_apply_pending_window_size();
  poll_window_events();
  pass_active() = true;
  std::visit(
      [](auto &backend) {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          backend.begin_frame();
        }
      },
      storage());
}

inline void raylib_end_frame() {
  std::visit(
      [](auto &backend) {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          backend.end_frame();
        }
      },
      storage());
  pass_active() = false;
}

inline bool raylib_capture_frame(const std::filesystem::path &path) {
  return std::visit(
      [&path](auto &backend) -> bool {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          return backend.capture_frame(path);
        }
        return false;
      },
      storage());
}

inline float raylib_get_delta_time() {
  return std::visit(
      [](auto &backend) -> float {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          return backend.get_delta_time();
        }
        return 0.0f;
      },
      storage());
}

inline bool raylib_is_headless() {
  return std::visit(
      [](auto &backend) -> bool {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          return backend.is_headless();
        }
        return false;
      },
      storage());
}

inline double raylib_simulated_time() {
  return std::visit(
      [](auto &backend) -> double {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (std::is_same_v<T, RaylibHeadless>) {
          return backend.simulated_time;
        }
        return 0.0;
      },
      storage());
}

inline void raylib_headless_logical_size(int &w, int &h) {
  w = 0;
  h = 0;
  if (auto *backend = std::get_if<RaylibHeadless>(&storage())) {
    w = backend->logical_w_;
    h = backend->logical_h_;
  }
}

inline RenderTextureType &raylib_get_render_texture() {
  static RenderTextureType dummy{};
  return std::visit(
      [](auto &backend) -> RenderTextureType & {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          return backend.get_render_texture();
        }
        return dummy;
      },
      storage());
}

inline bool raylib_resize_render_target(int logical_w, int logical_h,
                                        int scale) {
  return std::visit(
      [&](auto &backend) -> bool {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          return backend.resize_render_target(logical_w, logical_h, scale);
        }
        return false;
      },
      storage());
}

inline bool raylib_capture_presented_frame(const std::filesystem::path &path,
                                           int window_w, int window_h) {
  RenderTextureType &rt = raylib_get_render_texture();
  if (rt.id == 0 || window_w <= 0 || window_h <= 0)
    return false;
  raylib::Image canvas = raylib::LoadImageFromTexture(rt.texture);
  if (canvas.data == nullptr)
    return false;
  raylib::ImageFlipVertical(&canvas);
  const PresentedFrame pf =
      presented_frame(rt.texture.width, rt.texture.height, window_w, window_h);
  raylib::Image presented =
      raylib::GenImageColor(window_w, window_h, raylib::BLACK);
  raylib::Image scaled = raylib::ImageCopy(canvas);
  raylib::ImageResize(&scaled, static_cast<int>(pf.dest_w),
                      static_cast<int>(pf.dest_h));
#if RAYLIB_VERSION_MAJOR >= 6
  raylib::ImageDrawImage(&presented, scaled, static_cast<int>(pf.dest_x),
                         static_cast<int>(pf.dest_y), raylib::WHITE);
#else
  raylib::ImageDraw(&presented, scaled,
                    raylib::Rectangle{0.f, 0.f, pf.dest_w, pf.dest_h},
                    raylib::Rectangle{pf.dest_x, pf.dest_y, pf.dest_w,
                                      pf.dest_h},
                    raylib::WHITE);
#endif
  const bool ok = raylib::ExportImage(presented, path.string().c_str());
  raylib::UnloadImage(scaled);
  raylib::UnloadImage(presented);
  raylib::UnloadImage(canvas);
  return ok;
}

/// Ensure the raylib backend is registered. Call this before graphics::init().
/// Safe to call multiple times.
inline void ensure_registered() {
  static bool registered = false;
  if (!registered) {
    BackendInterface iface{};
    iface.init = raylib_init;
    iface.shutdown = raylib_shutdown;
    iface.begin_frame = raylib_begin_frame;
    iface.end_frame = raylib_end_frame;
    iface.capture_frame = raylib_capture_frame;
    iface.capture_presented_frame = raylib_capture_presented_frame;
    iface.get_delta_time = raylib_get_delta_time;
    iface.is_headless = raylib_is_headless;
    iface.get_render_texture = raylib_get_render_texture;
    iface.resize_render_target = raylib_resize_render_target;
    register_backend(iface);
    registered = true;
  }
}

// Auto-registration using inline variable with constructor
// This ensures registration happens before main() in any TU that includes this
// header
namespace detail {
struct AutoRegister {
  AutoRegister() { ensure_registered(); }
};
inline AutoRegister auto_register{};
} // namespace detail

} // namespace raylib_backend

namespace backend_log_detail {

struct RouteState {
  LogSeverity min_level = LogSeverity::LOG_INFO;
  std::function<bool(LogSeverity, std::string_view)> filter;
  int raylib_level_before_route = raylib::LOG_INFO;
  bool routed = false;
};

inline RouteState &route_state() {
  static RouteState state;
  return state;
}

// While a shader load is listening, the compiler lines raylib traces. It
// returns a fallback program and no message at all otherwise.
inline std::string *&log_capture() {
  static std::string *capture = nullptr;
  return capture;
}
// Declared uniform layouts by program id, so a block of bytes can be
// unpacked into the GLSL uniforms it names. Erased on unload: raylib
// reuses program ids, and a stale layout would describe somebody else's
// shader.
inline std::unordered_map<unsigned int, shader_uniform_detail::ResolvedUniforms> &
shader_layouts() {
  static std::unordered_map<unsigned int,
                            shader_uniform_detail::ResolvedUniforms>
      layouts;
  return layouts;
}
inline std::string &last_shader_error() {
  static std::string error;
  return error;
}

inline std::mutex &route_mutex() {
  static std::mutex mutex;
  return mutex;
}

inline void note_raylib_level(int level) {
  std::lock_guard<std::mutex> lock(route_mutex());
  route_state().raylib_level_before_route = level;
}

inline int to_raylib_level(LogSeverity level) {
  switch (level) {
  case LogSeverity::LOG_TRACE:
    return raylib::LOG_TRACE;
  case LogSeverity::LOG_DEBUG:
    return raylib::LOG_DEBUG;
  case LogSeverity::LOG_INFO:
    return raylib::LOG_INFO;
  case LogSeverity::LOG_WARN:
    return raylib::LOG_WARNING;
  case LogSeverity::LOG_ERROR:
    return raylib::LOG_ERROR;
  }
  return raylib::LOG_INFO;
}

inline LogSeverity from_raylib_level(int raylib_level) {
  switch (raylib_level) {
  case raylib::LOG_TRACE:
    return LogSeverity::LOG_TRACE;
  case raylib::LOG_DEBUG:
    return LogSeverity::LOG_DEBUG;
  case raylib::LOG_WARNING:
    return LogSeverity::LOG_WARN;
  case raylib::LOG_ERROR:
  case raylib::LOG_FATAL:
    return LogSeverity::LOG_ERROR;
  default:
    return LogSeverity::LOG_INFO;
  }
}

inline void trace_log_callback(int raylib_level, const char *text,
                               va_list args) {
  char buffer[1024];
  std::vsnprintf(buffer, sizeof(buffer), text, args);
  if (log_capture() && raylib_level >= raylib::LOG_WARNING) {
    if (!log_capture()->empty())
      *log_capture() += "\n";
    *log_capture() += buffer;
  }
  LogSeverity min_level = LogSeverity::LOG_INFO;
  std::function<bool(LogSeverity, std::string_view)> filter;
  {
    std::lock_guard<std::mutex> lock(route_mutex());
    if (!route_state().routed)
      return;
    min_level = route_state().min_level;
    filter = route_state().filter;
  }
  const LogSeverity level = from_raylib_level(raylib_level);
  if (level < min_level)
    return;
  const std::string_view message{buffer};
  if (filter && !filter(level, message))
    return;
  afterhours::log_v(level, message);
}

} // namespace backend_log_detail

struct RaylibPlatformAPI {
  // Lightweight color type satisfying ColorLike — avoids depending on color.h
  struct color_type {
    unsigned char r, g, b, a;
  };
  // Raylib has no GetWindowState, so requested flag bits are tracked here.
  static inline unsigned int window_state_flags_ = 0;

  // ── Constants ──
  static constexpr unsigned int FLAG_WINDOW_RESIZABLE =
      raylib::FLAG_WINDOW_RESIZABLE;
  static constexpr unsigned int FLAG_VSYNC_HINT = raylib::FLAG_VSYNC_HINT;
  static constexpr unsigned int FLAG_BORDERLESS_WINDOWED_MODE =
      raylib::FLAG_BORDERLESS_WINDOWED_MODE;
  static constexpr int MOUSE_CURSOR_DEFAULT = raylib::MOUSE_CURSOR_DEFAULT;
  static constexpr int MOUSE_CURSOR_ARROW = raylib::MOUSE_CURSOR_ARROW;
  static constexpr int MOUSE_CURSOR_IBEAM = raylib::MOUSE_CURSOR_IBEAM;
  static constexpr int MOUSE_CURSOR_CROSSHAIR = raylib::MOUSE_CURSOR_CROSSHAIR;
  static constexpr int MOUSE_CURSOR_POINTING_HAND =
      raylib::MOUSE_CURSOR_POINTING_HAND;
  static constexpr int MOUSE_CURSOR_RESIZE_EW = raylib::MOUSE_CURSOR_RESIZE_EW;
  static constexpr int MOUSE_CURSOR_RESIZE_NS = raylib::MOUSE_CURSOR_RESIZE_NS;
  static constexpr int MOUSE_CURSOR_RESIZE_NWSE =
      raylib::MOUSE_CURSOR_RESIZE_NWSE;
  static constexpr int MOUSE_CURSOR_RESIZE_NESW =
      raylib::MOUSE_CURSOR_RESIZE_NESW;
  static constexpr int MOUSE_CURSOR_RESIZE_ALL =
      raylib::MOUSE_CURSOR_RESIZE_ALL;
  static constexpr int MOUSE_CURSOR_NOT_ALLOWED =
      raylib::MOUSE_CURSOR_NOT_ALLOWED;
  static constexpr int LOG_ERROR = raylib::LOG_ERROR;
  static constexpr int TEXTURE_FILTER_BILINEAR =
      raylib::TEXTURE_FILTER_BILINEAR;
  static constexpr int TEXTURE_FILTER_POINT = raylib::TEXTURE_FILTER_POINT;
  static constexpr int TEXTURE_FILTER_TRILINEAR =
      raylib::TEXTURE_FILTER_TRILINEAR;
  static constexpr int SHADER_UNIFORM_VEC2 = raylib::SHADER_UNIFORM_VEC2;
  static constexpr int SHADER_UNIFORM_FLOAT = raylib::SHADER_UNIFORM_FLOAT;
  static constexpr int SHADER_UNIFORM_VEC4 = raylib::SHADER_UNIFORM_VEC4;
  static constexpr int SHADER_UNIFORM_VEC3 = raylib::SHADER_UNIFORM_VEC3;
  static constexpr int SHADER_UNIFORM_INT = raylib::SHADER_UNIFORM_INT;
  static constexpr int SHADER_UNIFORM_IVEC2 = raylib::SHADER_UNIFORM_IVEC2;
  static constexpr int SHADER_UNIFORM_IVEC3 = raylib::SHADER_UNIFORM_IVEC3;
  static constexpr int SHADER_UNIFORM_IVEC4 = raylib::SHADER_UNIFORM_IVEC4;
  static constexpr int SHADER_UNIFORM_SAMPLER2D =
      raylib::SHADER_UNIFORM_SAMPLER2D;

  // ── Window lifecycle ──
  static void init_window(int w, int h, const char *title) {
    cursor_mode_state() = CursorMode::Free;
    raylib::InitWindow(w, h, title);
    // A no-op without AFTER_HOURS_ENABLE_MACOS_GESTURES; with it, nobody
    // has to remember the call.
    gestures::install_pinch_monitor();
  }

  static void close_window() {
    raylib::CloseWindow();
    cursor_mode_state() = CursorMode::Free;
    bump_context_epoch();
  }
  static bool window_should_close() { return raylib::WindowShouldClose(); }
  static bool is_window_ready() { return raylib::IsWindowReady(); }
  static bool is_window_fullscreen() { return raylib::IsWindowFullscreen(); }
  static bool is_window_focused() {
    return raylib::IsWindowReady() && raylib::IsWindowFocused();
  }
  static bool is_window_state(unsigned int flags) {
    return raylib::IsWindowState(flags);
  }
  static bool is_window_hidden() { return raylib::IsWindowHidden(); }
  static bool is_window_maximized() { return raylib::IsWindowMaximized(); }
  static int get_monitor_count() { return raylib::GetMonitorCount(); }
  static int get_monitor_width(int monitor) {
    return raylib::GetMonitorWidth(monitor);
  }
  static int get_monitor_height(int monitor) {
    return raylib::GetMonitorHeight(monitor);
  }
  static Vector2Type get_monitor_position(int monitor) {
    return raylib::GetMonitorPosition(monitor);
  }
  static const char *get_monitor_name(int monitor) {
    return raylib::GetMonitorName(monitor);
  }
  static int get_current_monitor() { return raylib::GetCurrentMonitor(); }
  static Vector2Type get_window_scale_dpi() {
    const Vector2Type dpi = raylib::GetWindowScaleDPI();
    return dpi.x > 0.f ? dpi : Vector2Type{1.f, 1.f};
  }
  static Vector2Type get_window_position() {
    return raylib::GetWindowPosition();
  }
  static void set_window_position(int x, int y) {
    raylib::SetWindowPosition(x, y);
  }
  static int get_render_width() {
    // Headless has no window framebuffer; the render target is the canvas.
    return raylib_backend::raylib_is_headless()
               ? raylib_backend::raylib_get_render_texture().texture.width
               : raylib::GetRenderWidth();
  }
  static int get_render_height() {
    return raylib_backend::raylib_is_headless()
               ? raylib_backend::raylib_get_render_texture().texture.height
               : raylib::GetRenderHeight();
  }
  static void hide_cursor() { raylib::HideCursor(); }
  static void show_cursor() { raylib::ShowCursor(); }
  static void enable_cursor() { raylib::EnableCursor(); }
  static void disable_cursor() { raylib::DisableCursor(); }
  static bool is_cursor_hidden() { return raylib::IsCursorHidden(); }
  static void set_mouse_cursor(int cursor) { raylib::SetMouseCursor(cursor); }
  static void set_random_seed(unsigned int seed) {
    raylib::SetRandomSeed(seed);
  }
  static void set_shapes_texture(TextureType texture, RectangleType source) {
    raylib::SetShapesTexture(texture, source);
  }
  static bool open_url(const char *url) {
    raylib::OpenURL(url);
    return true;
  }
  static void toggle_fullscreen() { raylib::ToggleFullscreen(); }

  static void toggle_borderless_windowed() {
    raylib::ToggleBorderlessWindowed();
    window_state_flags_ ^= FLAG_BORDERLESS_WINDOWED_MODE;
  }

  static bool is_window_borderless_windowed() {
    return raylib::IsWindowState(raylib::FLAG_BORDERLESS_WINDOWED_MODE);
  }

  static void minimize_window() { raylib::MinimizeWindow(); }
  static void set_window_size(int w, int h) {
    raylib_backend::raylib_request_window_size(w, h);
  }
  static void set_window_min_size(int w, int h) {
    if (raylib_backend::raylib_is_headless()) {
      if (w > 0 && h > 0)
        raylib_backend::headless_min_size() = std::pair{w, h};
      return;
    }
    raylib::SetWindowMinSize(w, h);
  }
  static bool window_resize_pending() {
    return raylib_backend::pending_window_size().has_value();
  }
  static void set_window_state(unsigned int flags) {
    raylib::SetWindowState(flags);
    window_state_flags_ |= flags;
  }
  static void clear_window_state(unsigned int flags) {
    raylib::ClearWindowState(flags);
    window_state_flags_ &= ~flags;
  }
  static unsigned int window_state() { return window_state_flags_; }

  static void set_cursor_mode(CursorMode mode) {
    if (!raylib::IsWindowReady()) return;
    switch (mode) {
    case CursorMode::Free:
      raylib::EnableCursor();
      raylib::ShowCursor();
      break;
    case CursorMode::Hidden:
      raylib::EnableCursor();
      raylib::HideCursor();
      break;
    case CursorMode::Captured:
      raylib::DisableCursor();
      break;
    }
  }

  // ── Config ──
  static void set_config_flags(unsigned int flags) {
    raylib::SetConfigFlags(flags);
  }
  static void set_target_fps(int fps) { raylib::SetTargetFPS(fps); }
  static void set_exit_key(int key) { raylib::SetExitKey(key); }
  static void set_trace_log_level(int level) {
    backend_log_detail::note_raylib_level(level);
    raylib::SetTraceLogLevel(level);
  }

  static void set_trace_log_level(TraceLogLevel level) {
    set_trace_log_level(static_cast<int>(level));
  }

  // ── Frame ──
  static void begin_drawing() {
    raylib_backend::raylib_apply_pending_window_size();
    raylib::BeginDrawing();
    raylib_backend::pass_active() = true;
  }
  static void end_drawing() {
    raylib::EndDrawing();
    raylib_backend::pass_active() = false;
  }
  static void clear_background(afterhours::ColorLike auto c) {
    raylib::ClearBackground(raylib::Color{c.r, c.g, c.b, c.a});
  }

  // ── Screen / timing ──
  static int get_screen_width() {
    // Headless has no window, so its canvas is the logical size the
    // backend was configured with. The render target itself is larger
    // under HiDPI, and get_render_width already reports those pixels.
    if (raylib_backend::raylib_is_headless()) {
      int w = 0, h = 0;
      raylib_backend::raylib_headless_logical_size(w, h);
      return w;
    }
    return raylib::GetScreenWidth();
  }
  static int get_screen_height() {
    if (raylib_backend::raylib_is_headless()) {
      int w = 0, h = 0;
      raylib_backend::raylib_headless_logical_size(w, h);
      return h;
    }
    return raylib::GetScreenHeight();
  }
  static float get_frame_time() { return raylib::GetFrameTime(); }
  static float get_fps() { return static_cast<float>(raylib::GetFPS()); }
  static double get_time() {
    if (raylib_backend::raylib_is_headless())
      return raylib_backend::raylib_simulated_time();
    return raylib::GetTime();
  }

  // ── Text measurement ──
  static int measure_text(const char *text, int fontSize) {
    if (!text || fontSize <= 0)
      return 0;
    const raylib::Font font = get_default_font();
    if (!font.glyphs || font.glyphCount <= 0)
      return 0;
    // Windowless (glyphs but no atlas): raylib 6.2 measures {0,0} for any
    // textureless font, so measure from advances exactly like 5.5 instead.
    if (font.texture.id == 0)
      return static_cast<int>(std::ceil(measure_text_from_advances(
                                           font, text,
                                           static_cast<float>(fontSize), 1.f)
                                           .x));
    return static_cast<int>(std::ceil(
        raylib::MeasureTextEx(font, text, static_cast<float>(fontSize), 1.f)
            .x));
  }

  // ── Screenshots ──
  static void take_screenshot(const char *fileName) {
    raylib::TakeScreenshot(fileName);
  }
  static void set_render_texture_filter(RenderTextureType &rt, int filter) {
    raylib::SetTextureFilter(rt.texture, filter);
  }

  // ── Shaders ──
  static ShaderType load_shader(const char *vsFileName, const char *fsFileName) {
    return raylib::LoadShader(vsFileName, fsFileName);
  }
  // A live custom program, which raylib's own IsShaderValid can't tell you.
  // A link failure or a missing file comes back as the default program with
  // its own location table, so it passes IsShaderValid and `id != 0` alike.
  // A compile failure is the other shape: id 0 and a null table.
  static bool is_shader_valid(const ShaderType &shader) {
    return raylib::IsShaderValid(shader) &&
           shader.id != raylib::rlGetShaderIdDefault();
  }
  static void unload_shader(ShaderType &shader) {
    backend_log_detail::shader_layouts().erase(shader.id);
    raylib::UnloadShader(shader);
    // UnloadShader takes the shader by value and frees its location table,
    // so the caller's copy would keep a live-looking id and a dangling
    // pointer. Sokol already cleared its handle here.
    shader = ShaderType{};
  }
  static int get_shader_location(ShaderType &shader, const char *uniformName) {
    return raylib::GetShaderLocation(shader, uniformName);
  }
  static void set_shader_value(ShaderType &shader, int locIndex,
                               const void *value, int uniformType) {
    raylib::SetShaderValue(shader, locIndex, value, uniformType);
  }
  static ShaderType load_shader_from_memory(const char *vsCode,
                                            const char *fsCode) {
    return raylib::LoadShaderFromMemory(vsCode, fsCode);
  }
  static ShaderType load_shader_source(const ShaderSourceDesc &desc) {
    const auto fail = [](std::string message) {
      backend_log_detail::last_shader_error() = message;
      log_error("load_shader_source: {}", message);
      return ShaderType{};
    };
    backend_log_detail::last_shader_error().clear();
    if (desc.dialect != ShaderDialect::Glsl)
      return fail("raylib compiles GLSL, not MSL; say ShaderDialect::Glsl "
                  "and hand it GLSL");
    if (!desc.fragment || !*desc.fragment)
      return fail("no fragment source");
    const auto uniforms = shader_uniform_detail::resolve(
        desc.uniforms, desc.uniform_block_size, desc.sampled_texture);
    if (!uniforms.error.empty())
      return fail(uniforms.error);
    std::string compiler;
    backend_log_detail::log_capture() = &compiler;
    ShaderType shader = raylib::LoadShaderFromMemory(
        desc.vertex && *desc.vertex ? desc.vertex : nullptr, desc.fragment);
    backend_log_detail::log_capture() = nullptr;
    if (!is_shader_valid(shader)) {
      // Raylib hands back its default program for a link failure. Unloading
      // that would unload the default, so only a program of our own goes.
      if (shader.id != 0 && shader.id != raylib::rlGetShaderIdDefault())
        raylib::UnloadShader(shader);
      return fail(compiler.empty()
                      ? "GLSL compilation failed; raylib traced the "
                        "compiler's message to its own log (route it with "
                        "route_backend_logs() to read it here)"
                      : compiler);
    }
    if (!uniforms.fields.empty() || uniforms.block_size)
      backend_log_detail::shader_layouts()[shader.id] = uniforms;
    return shader;
  }
  static std::string last_shader_compile_error() {
    return backend_log_detail::last_shader_error();
  }
  static int get_shader_location_attrib(ShaderType &shader,
                                        const char *attribName) {
    return raylib::GetShaderLocationAttrib(shader, attribName);
  }
  static void set_shader_value_v(ShaderType &shader, int locIndex,
                                 const void *value, int uniformType,
                                 int count) {
    raylib::SetShaderValueV(shader, locIndex, value, uniformType, count);
  }
  static void set_shader_value_matrix(ShaderType &shader, int locIndex,
                                      MatrixType mat) {
    raylib::SetShaderValueMatrix(shader, locIndex, mat);
  }
  static void set_shader_value_texture(ShaderType &shader, int locIndex,
                                       TextureType texture) {
    raylib::SetShaderValueTexture(shader, locIndex, texture);
  }
  // The same block sokol binds, unpacked into named GLSL uniforms. A
  // field the compiler optimised out has no location and is skipped, the
  // way writing it by name would be.
  static bool set_shader_uniforms(ShaderType &shader, const void *data,
                                  std::size_t size) {
    const auto it = backend_log_detail::shader_layouts().find(shader.id);
    if (it == backend_log_detail::shader_layouts().end() || !data)
      return false;
    if (it->second.fields.empty()) {
      log_error("set_shader_uniforms: a typeless block has no GLSL "
                "uniforms to unpack into; declare the fields");
      return false;
    }
    if (size > it->second.block_size) {
      log_error("set_shader_uniforms: declared {} bytes, handed {}",
                it->second.block_size, size);
      return false;
    }
    std::vector<std::uint8_t> block(it->second.block_size, 0);
    std::memcpy(block.data(), data, size);
    for (const auto &field : it->second.fields) {
      if (field.kind == ShaderUniformKind::Sampler2D)
        continue;
      const int location =
          raylib::GetShaderLocation(shader, field.name.c_str());
      if (location < 0)
        continue;
      const std::uint8_t *at = block.data() + field.offset;
      if (field.kind == ShaderUniformKind::Mat4) {
        // Columns in the block, rows in MatrixType.
        float c[16];
        std::memcpy(c, at, sizeof(c));
        MatrixType m{};
        m.m0 = c[0]; m.m1 = c[1]; m.m2 = c[2]; m.m3 = c[3];
        m.m4 = c[4]; m.m5 = c[5]; m.m6 = c[6]; m.m7 = c[7];
        m.m8 = c[8]; m.m9 = c[9]; m.m10 = c[10]; m.m11 = c[11];
        m.m12 = c[12]; m.m13 = c[13]; m.m14 = c[14]; m.m15 = c[15];
        raylib::SetShaderValueMatrix(shader, location, m);
        continue;
      }
      const std::size_t packed =
          shader_uniform_detail::packed_size(field.kind);
      const std::size_t stride = shader_uniform_detail::stride(field.kind);
      std::vector<std::uint8_t> values(packed * field.count);
      for (int i = 0; i < field.count; ++i)
        std::memcpy(values.data() + packed * i, at + stride * i, packed);
      const int type = field.kind == ShaderUniformKind::Float ? SHADER_UNIFORM_FLOAT
                       : field.kind == ShaderUniformKind::Vec2 ? SHADER_UNIFORM_VEC2
                       : field.kind == ShaderUniformKind::Vec3 ? SHADER_UNIFORM_VEC3
                       : field.kind == ShaderUniformKind::Vec4 ? SHADER_UNIFORM_VEC4
                       : field.kind == ShaderUniformKind::Int ? SHADER_UNIFORM_INT
                       : field.kind == ShaderUniformKind::IVec2 ? SHADER_UNIFORM_IVEC2
                       : field.kind == ShaderUniformKind::IVec3 ? SHADER_UNIFORM_IVEC3
                                                                : SHADER_UNIFORM_IVEC4;
      raylib::SetShaderValueV(shader, location, values.data(), type,
                              field.count);
    }
    return true;
  }
  static std::vector<ShaderUniformField>
  shader_uniforms(const ShaderType &shader) {
    const auto it = backend_log_detail::shader_layouts().find(shader.id);
    return it == backend_log_detail::shader_layouts().end()
               ? std::vector<ShaderUniformField>{}
               : it->second.fields;
  }
  static void begin_shader_mode(ShaderType &shader) {
    raylib::BeginShaderMode(shader);
  }
  static void end_shader_mode() { raylib::EndShaderMode(); }

  // ── Input: keyboard ──
  static bool is_key_pressed(int key) { return raylib::IsKeyPressed(key); }
  static bool is_key_down(int key) { return raylib::IsKeyDown(key); }
  static bool is_key_released(int key) { return raylib::IsKeyReleased(key); }
  static bool is_key_pressed_repeat(int key) {
    return raylib::IsKeyPressedRepeat(key);
  }
  static int get_char_pressed() { return raylib::GetCharPressed(); }
  static int get_key_pressed() { return raylib::GetKeyPressed(); }

  // ── Input: mouse ──
  static bool is_mouse_button_pressed(int btn) {
    return raylib::IsMouseButtonPressed(btn);
  }
  static bool is_mouse_button_down(int btn) {
    return raylib::IsMouseButtonDown(btn);
  }
  static bool is_mouse_button_released(int btn) {
    return raylib::IsMouseButtonReleased(btn);
  }
  static bool is_mouse_button_up(int btn) {
    return raylib::IsMouseButtonUp(btn);
  }
  static float get_mouse_wheel_move() { return raylib::GetMouseWheelMove(); }

  using Vec2 = raylib::Vector2;
  using Camera2D = raylib::Camera2D;
  static Vec2 get_mouse_position() {
    auto p = raylib::GetMousePosition();
    return {p.x, p.y};
  }
  static Vec2 get_screen_to_world_2d(const Vec2 &position,
                                     const Camera2D &camera) {
    const auto world = raylib::GetScreenToWorld2D({position.x, position.y}, camera);
    return {world.x, world.y};
  }
  static Vec2 get_world_to_screen_2d(const Vec2 &position,
                                     const Camera2D &camera) {
    const auto screen =
        raylib::GetWorldToScreen2D({position.x, position.y}, camera);
    return {screen.x, screen.y};
  }
  // Sokol pushes and composes a camera; raylib loads identity outright.
  // Save and compose here so a View2D inside a world panel, detour, or UI
  // matrix means the same thing on both, and ending it restores the caller.
  static std::vector<std::optional<MatrixType>> &camera_modelviews() {
    static std::vector<std::optional<MatrixType>> saved;
    return saved;
  }
  static void begin_mode_2d(const Camera2D &camera) {
    std::optional<MatrixType> outer;
    if (modelview_get_hook() && modelview_set_hook())
      outer = modelview_get_hook()();
    camera_modelviews().push_back(outer);
    raylib::BeginMode2D(camera);
    if (outer && modelview_compose_hook())
      modelview_set_hook()(modelview_compose_hook()(
          *outer, raylib::GetCameraMatrix2D(camera)));
  }
  static void end_mode_2d() {
    raylib::EndMode2D();
    if (camera_modelviews().empty())
      return;
    if (camera_modelviews().back() && modelview_set_hook())
      modelview_set_hook()(*camera_modelviews().back());
    camera_modelviews().pop_back();
  }

  // ── Application control ──
  static bool &quit_flag() {
    static bool flag = false;
    return flag;
  }

  static void request_quit() { quit_flag() = true; }

  // ── Unified run loop ──
  static void run(const RunConfig &cfg) {
    quit_flag() = false;
    file_drop::set_enabled(cfg.enable_file_drop);
    const bool headless = cfg.display == DisplayMode::Headless;
    if (!headless) {
      if (cfg.flags)
        set_config_flags(cfg.flags);
      init_window(cfg.width, cfg.height, cfg.title);
      // InitWindow has no position parameter; this lands before the first
      // frame, so the window never presents at the default placement.
      if (cfg.window_x >= 0 && cfg.window_y >= 0)
        raylib::SetWindowPosition(cfg.window_x, cfg.window_y);
      if (cfg.target_fps > 0)
        set_target_fps(cfg.target_fps);
    }
    if (cfg.audio)
      raylib_backend::open_audio();
    frame_loop::set_mode(cfg.frame_mode);
    frame_loop::request_frame();
    if (cfg.init)
      cfg.init();
    auto run_frame = [&cfg] {
      frame_loop::consume_frame_request();
      frame_loop::note_frame(true);
      if (file_drop::enabled() && raylib::IsWindowReady() &&
          raylib::IsFileDropped()) {
        raylib::FilePathList dropped = raylib::LoadDroppedFiles();
        std::vector<std::string> paths;
        for (unsigned int i = 0; i < dropped.count; i++)
          paths.emplace_back(dropped.paths[i]);
        raylib::UnloadDroppedFiles(dropped);
        file_drop::push_dropped_files(std::move(paths));
      }
      if (cfg.frame)
        cfg.frame();
    };
    if (!headless && cfg.frame_mode == frame_loop::Mode::OnDemand) {
      while (!window_should_close() && !quit_flag()) {
        while (!frame_loop::wait_for_frame_request(100)) {
          if (window_should_close() || quit_flag())
            break;
          raylib::PollInputEvents();
          if (raylib_backend::host_input_activity())
            frame_loop::request_frame();
        }
        if (window_should_close() || quit_flag())
          break;
        run_frame();
      }
    } else {
      // No window to ask whether it should close, so run until the app quits.
      while ((headless || !window_should_close()) && !quit_flag())
        run_frame();
    }
    if (cfg.cleanup)
      cfg.cleanup();
    raylib_backend::close_audio();
    if (!headless)
      close_window();
    file_drop::set_enabled(false);
  }
};

inline void route_backend_logs(
    LogSeverity min_level = LogSeverity::LOG_INFO,
    std::function<bool(LogSeverity, std::string_view)> filter = {}) {
#if defined(AFTER_HOURS_HAS_FORMAT) && AFTER_HOURS_HAS_FORMAT &&               \
    !defined(AFTER_HOURS_LEAN_LOGGING) && !defined(AFTER_HOURS_REPLACE_LOGGING)
  {
    std::lock_guard<std::mutex> lock(backend_log_detail::route_mutex());
    backend_log_detail::route_state().min_level = min_level;
    backend_log_detail::route_state().filter = std::move(filter);
    backend_log_detail::route_state().routed = true;
  }
  raylib::SetTraceLogLevel(backend_log_detail::to_raylib_level(min_level));
  raylib::SetTraceLogCallback(&backend_log_detail::trace_log_callback);
#else
  (void)min_level;
  (void)filter;
#endif
}

inline void clear_backend_log_route() {
#if defined(AFTER_HOURS_HAS_FORMAT) && AFTER_HOURS_HAS_FORMAT &&               \
    !defined(AFTER_HOURS_LEAN_LOGGING) && !defined(AFTER_HOURS_REPLACE_LOGGING)
  int restore_level = raylib::LOG_INFO;
  {
    std::lock_guard<std::mutex> lock(backend_log_detail::route_mutex());
    backend_log_detail::route_state().routed = false;
    backend_log_detail::route_state().filter = nullptr;
    restore_level = backend_log_detail::route_state().raylib_level_before_route;
  }
  raylib::SetTraceLogCallback(nullptr);
  raylib::SetTraceLogLevel(restore_level);
#endif
}

static_assert(PlatformBackend<RaylibPlatformAPI>,
              "RaylibPlatformAPI must satisfy PlatformBackend concept");

} // namespace afterhours::graphics

#endif // AFTER_HOURS_USE_RAYLIB
