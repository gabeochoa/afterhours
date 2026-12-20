#pragma once

// The raylib backend's bodies: the windowed and headless backends behind
// one variant, window events, the trace-log route, every
// RaylibPlatformAPI method and the run loop. Declared in backend.h; see
// docs/compiled_mode.md.
//
// headless.h and windowed.h are included here and nowhere else. They are
// this backend's own types, nobody outside the variant names them, and a
// game unit has no business parsing a headless GL context to ask how wide
// the screen is. rlgl comes with them, for the same reason.

#include "backend.h"

#ifdef AFTER_HOURS_USE_RAYLIB

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "../../file_drop.h"
#include "../../window_events.h"
#include "font_helper.h"
#include "rlgl_include.h"
#include "headless.h"
#include "windowed.h"

namespace afterhours::graphics {

namespace raylib_backend {

// Backend storage using std::variant for runtime selection
using Backend = std::variant<std::monostate, RaylibWindowed, RaylibHeadless>;

AH_DEF Backend &storage() {
  static Backend backend;
  return backend;
}

AH_DEF bool &audio_opened() {
  static bool opened = false;
  return opened;
}

AH_DEF void open_audio() {
  raylib::InitAudioDevice();
  audio_opened() = raylib::IsAudioDeviceReady();
  if (!audio_opened())
    log_warn("audio requested but no audio device could be opened");
}

AH_DEF void close_audio() {
  if (!audio_opened())
    return;
  raylib::CloseAudioDevice();
  audio_opened() = false;
}

AH_DEF bool raylib_init(const Config &cfg) {
  bool ok = false;
  if (cfg.display == DisplayMode::Headless) {
    storage() = RaylibHeadless{};
    ok = std::get<RaylibHeadless>(storage()).init(cfg);
  } else {
    storage() = RaylibWindowed{};
    ok = std::get<RaylibWindowed>(storage()).init(cfg);
  }
  if (ok && cfg.audio)
    open_audio();
  return ok;
}

AH_DEF void raylib_shutdown() {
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

AH_DEF bool host_input_activity() {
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

AH_DEF void poll_window_events() {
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

AH_DEF void raylib_begin_frame() {
  poll_window_events();
  std::visit(
      [](auto &backend) {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          backend.begin_frame();
        }
      },
      storage());
}

AH_DEF void raylib_end_frame() {
  std::visit(
      [](auto &backend) {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          backend.end_frame();
        }
      },
      storage());
}

AH_DEF bool raylib_capture_frame(const std::filesystem::path &path) {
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

AH_DEF float raylib_get_delta_time() {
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

AH_DEF bool raylib_is_headless() {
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

AH_DEF double raylib_simulated_time() {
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

AH_DEF void raylib_headless_logical_size(int &w, int &h) {
  w = 0;
  h = 0;
  if (auto *backend = std::get_if<RaylibHeadless>(&storage())) {
    w = backend->logical_w_;
    h = backend->logical_h_;
  }
}

AH_DEF RenderTextureType &raylib_get_render_texture() {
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

AH_DEF bool raylib_resize_render_target(int logical_w, int logical_h,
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

AH_DEF bool raylib_capture_presented_frame(const std::filesystem::path &path,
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
AH_DEF void ensure_registered() {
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

} // namespace raylib_backend


namespace backend_log_detail {

struct RouteState {
  LogSeverity min_level = LogSeverity::LOG_INFO;
  std::function<bool(LogSeverity, std::string_view)> filter;
  int raylib_level_before_route = raylib::LOG_INFO;
  bool routed = false;
};

AH_DEF RouteState &route_state() {
  static RouteState state;
  return state;
}

AH_DEF std::mutex &route_mutex() {
  static std::mutex mutex;
  return mutex;
}

AH_DEF void note_raylib_level(int level) {
  std::lock_guard<std::mutex> lock(route_mutex());
  route_state().raylib_level_before_route = level;
}

AH_DEF int to_raylib_level(LogSeverity level) {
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

AH_DEF LogSeverity from_raylib_level(int raylib_level) {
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

AH_DEF void trace_log_callback(int raylib_level, const char *text,
                               va_list args) {
  char buffer[1024];
  std::vsnprintf(buffer, sizeof(buffer), text, args);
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

AH_DEF void RaylibPlatformAPI::init_window(int w, int h, const char *title) {
  cursor_mode_state() = CursorMode::Free;
  raylib::InitWindow(w, h, title);
}

AH_DEF void RaylibPlatformAPI::close_window() {
  raylib::CloseWindow();
  cursor_mode_state() = CursorMode::Free;
  bump_context_epoch();
}

AH_DEF bool RaylibPlatformAPI::window_should_close() { return raylib::WindowShouldClose(); }

AH_DEF bool RaylibPlatformAPI::is_window_ready() { return raylib::IsWindowReady(); }

AH_DEF bool RaylibPlatformAPI::is_window_fullscreen() { return raylib::IsWindowFullscreen(); }

AH_DEF bool RaylibPlatformAPI::is_window_focused() {
  return raylib::IsWindowReady() && raylib::IsWindowFocused();
}

AH_DEF bool RaylibPlatformAPI::is_window_state(unsigned int flags) {
  return raylib::IsWindowState(flags);
}

AH_DEF bool RaylibPlatformAPI::is_window_hidden() { return raylib::IsWindowHidden(); }

AH_DEF bool RaylibPlatformAPI::is_window_maximized() { return raylib::IsWindowMaximized(); }

AH_DEF int RaylibPlatformAPI::get_monitor_count() { return raylib::GetMonitorCount(); }

AH_DEF int RaylibPlatformAPI::get_monitor_width(int monitor) {
  return raylib::GetMonitorWidth(monitor);
}

AH_DEF int RaylibPlatformAPI::get_monitor_height(int monitor) {
  return raylib::GetMonitorHeight(monitor);
}

AH_DEF Vector2Type RaylibPlatformAPI::get_monitor_position(int monitor) {
  return raylib::GetMonitorPosition(monitor);
}

AH_DEF const char * RaylibPlatformAPI::get_monitor_name(int monitor) {
  return raylib::GetMonitorName(monitor);
}

AH_DEF int RaylibPlatformAPI::get_current_monitor() { return raylib::GetCurrentMonitor(); }

AH_DEF Vector2Type RaylibPlatformAPI::get_window_scale_dpi() {
  const Vector2Type dpi = raylib::GetWindowScaleDPI();
  return dpi.x > 0.f ? dpi : Vector2Type{1.f, 1.f};
}

AH_DEF Vector2Type RaylibPlatformAPI::get_window_position() {
  return raylib::GetWindowPosition();
}

AH_DEF void RaylibPlatformAPI::set_window_position(int x, int y) {
  raylib::SetWindowPosition(x, y);
}

AH_DEF int RaylibPlatformAPI::get_render_width() {
  // Headless has no window framebuffer; the render target is the canvas.
  return raylib_backend::raylib_is_headless()
             ? raylib_backend::raylib_get_render_texture().texture.width
             : raylib::GetRenderWidth();
}

AH_DEF int RaylibPlatformAPI::get_render_height() {
  return raylib_backend::raylib_is_headless()
             ? raylib_backend::raylib_get_render_texture().texture.height
             : raylib::GetRenderHeight();
}

AH_DEF void RaylibPlatformAPI::hide_cursor() { raylib::HideCursor(); }

AH_DEF void RaylibPlatformAPI::show_cursor() { raylib::ShowCursor(); }

AH_DEF void RaylibPlatformAPI::enable_cursor() { raylib::EnableCursor(); }

AH_DEF void RaylibPlatformAPI::disable_cursor() { raylib::DisableCursor(); }

AH_DEF bool RaylibPlatformAPI::is_cursor_hidden() { return raylib::IsCursorHidden(); }

AH_DEF void RaylibPlatformAPI::set_mouse_cursor(int cursor) { raylib::SetMouseCursor(cursor); }

AH_DEF void RaylibPlatformAPI::set_random_seed(unsigned int seed) {
  raylib::SetRandomSeed(seed);
}

AH_DEF void RaylibPlatformAPI::set_shapes_texture(TextureType texture, RectangleType source) {
  raylib::SetShapesTexture(texture, source);
}

AH_DEF bool RaylibPlatformAPI::open_url(const char *url) {
  raylib::OpenURL(url);
  return true;
}

AH_DEF void RaylibPlatformAPI::toggle_fullscreen() { raylib::ToggleFullscreen(); }

AH_DEF void RaylibPlatformAPI::toggle_borderless_windowed() {
  raylib::ToggleBorderlessWindowed();
  window_state_flags_ ^= FLAG_BORDERLESS_WINDOWED_MODE;
}

AH_DEF bool RaylibPlatformAPI::is_window_borderless_windowed() {
  return raylib::IsWindowState(raylib::FLAG_BORDERLESS_WINDOWED_MODE);
}

AH_DEF void RaylibPlatformAPI::minimize_window() { raylib::MinimizeWindow(); }

AH_DEF void RaylibPlatformAPI::set_window_size(int w, int h) { raylib::SetWindowSize(w, h); }

AH_DEF void RaylibPlatformAPI::set_window_min_size(int w, int h) {
  raylib::SetWindowMinSize(w, h);
}

AH_DEF bool RaylibPlatformAPI::window_resize_pending() { return false; }

AH_DEF void RaylibPlatformAPI::set_window_state(unsigned int flags) {
  raylib::SetWindowState(flags);
  window_state_flags_ |= flags;
}

AH_DEF void RaylibPlatformAPI::clear_window_state(unsigned int flags) {
  raylib::ClearWindowState(flags);
  window_state_flags_ &= ~flags;
}

AH_DEF unsigned int RaylibPlatformAPI::window_state() { return window_state_flags_; }

AH_DEF void RaylibPlatformAPI::set_cursor_mode(CursorMode mode) {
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

AH_DEF void RaylibPlatformAPI::set_config_flags(unsigned int flags) {
  raylib::SetConfigFlags(flags);
}

AH_DEF void RaylibPlatformAPI::set_target_fps(int fps) { raylib::SetTargetFPS(fps); }

AH_DEF void RaylibPlatformAPI::set_exit_key(int key) { raylib::SetExitKey(key); }

AH_DEF void RaylibPlatformAPI::set_trace_log_level(int level) {
  backend_log_detail::note_raylib_level(level);
  raylib::SetTraceLogLevel(level);
}

AH_DEF void RaylibPlatformAPI::set_trace_log_level(TraceLogLevel level) {
  set_trace_log_level(static_cast<int>(level));
}

AH_DEF void RaylibPlatformAPI::begin_drawing() { raylib::BeginDrawing(); }

AH_DEF void RaylibPlatformAPI::end_drawing() { raylib::EndDrawing(); }

AH_DEF void RaylibPlatformAPI::clear_background(color_type c) {
  raylib::ClearBackground(raylib::Color{c.r, c.g, c.b, c.a});
}

AH_DEF int RaylibPlatformAPI::get_screen_width() {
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

AH_DEF int RaylibPlatformAPI::get_screen_height() {
  if (raylib_backend::raylib_is_headless()) {
    int w = 0, h = 0;
    raylib_backend::raylib_headless_logical_size(w, h);
    return h;
  }
  return raylib::GetScreenHeight();
}

AH_DEF float RaylibPlatformAPI::get_frame_time() { return raylib::GetFrameTime(); }

AH_DEF float RaylibPlatformAPI::get_fps() { return static_cast<float>(raylib::GetFPS()); }

AH_DEF double RaylibPlatformAPI::get_time() {
  if (raylib_backend::raylib_is_headless())
    return raylib_backend::raylib_simulated_time();
  return raylib::GetTime();
}

AH_DEF int RaylibPlatformAPI::measure_text(const char *text, int fontSize) {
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

AH_DEF void RaylibPlatformAPI::take_screenshot(const char *fileName) {
  raylib::TakeScreenshot(fileName);
}

AH_DEF void RaylibPlatformAPI::set_render_texture_filter(RenderTextureType &rt, int filter) {
  raylib::SetTextureFilter(rt.texture, filter);
}

AH_DEF ShaderType RaylibPlatformAPI::load_shader(const char *vsFileName, const char *fsFileName) {
  return raylib::LoadShader(vsFileName, fsFileName);
}

AH_DEF bool RaylibPlatformAPI::is_shader_valid(const ShaderType &shader) {
  return raylib::IsShaderValid(shader) &&
         shader.id != raylib::rlGetShaderIdDefault();
}

AH_DEF void RaylibPlatformAPI::unload_shader(ShaderType &shader) {
  raylib::UnloadShader(shader);
  // UnloadShader takes the shader by value and frees its location table,
  // so the caller's copy would keep a live-looking id and a dangling
  // pointer. Sokol already cleared its handle here.
  shader = ShaderType{};
}

AH_DEF int RaylibPlatformAPI::get_shader_location(ShaderType &shader, const char *uniformName) {
  return raylib::GetShaderLocation(shader, uniformName);
}

AH_DEF void RaylibPlatformAPI::set_shader_value(ShaderType &shader, int locIndex,
                             const void *value, int uniformType) {
  raylib::SetShaderValue(shader, locIndex, value, uniformType);
}

AH_DEF ShaderType RaylibPlatformAPI::load_shader_from_memory(const char *vsCode,
                                          const char *fsCode) {
  return raylib::LoadShaderFromMemory(vsCode, fsCode);
}

AH_DEF int RaylibPlatformAPI::get_shader_location_attrib(ShaderType &shader,
                                      const char *attribName) {
  return raylib::GetShaderLocationAttrib(shader, attribName);
}

AH_DEF void RaylibPlatformAPI::set_shader_value_v(ShaderType &shader, int locIndex,
                               const void *value, int uniformType,
                               int count) {
  raylib::SetShaderValueV(shader, locIndex, value, uniformType, count);
}

AH_DEF void RaylibPlatformAPI::set_shader_value_matrix(ShaderType &shader, int locIndex,
                                    MatrixType mat) {
  raylib::SetShaderValueMatrix(shader, locIndex, mat);
}

AH_DEF void RaylibPlatformAPI::set_shader_value_texture(ShaderType &shader, int locIndex,
                                     TextureType texture) {
  raylib::SetShaderValueTexture(shader, locIndex, texture);
}

AH_DEF void RaylibPlatformAPI::begin_shader_mode(ShaderType &shader) {
  raylib::BeginShaderMode(shader);
}

AH_DEF void RaylibPlatformAPI::end_shader_mode() { raylib::EndShaderMode(); }

AH_DEF bool RaylibPlatformAPI::is_key_pressed(int key) { return raylib::IsKeyPressed(key); }

AH_DEF bool RaylibPlatformAPI::is_key_down(int key) { return raylib::IsKeyDown(key); }

AH_DEF bool RaylibPlatformAPI::is_key_released(int key) { return raylib::IsKeyReleased(key); }

AH_DEF bool RaylibPlatformAPI::is_key_pressed_repeat(int key) {
  return raylib::IsKeyPressedRepeat(key);
}

AH_DEF int RaylibPlatformAPI::get_char_pressed() { return raylib::GetCharPressed(); }

AH_DEF int RaylibPlatformAPI::get_key_pressed() { return raylib::GetKeyPressed(); }

AH_DEF bool RaylibPlatformAPI::is_mouse_button_pressed(int btn) {
  return raylib::IsMouseButtonPressed(btn);
}

AH_DEF bool RaylibPlatformAPI::is_mouse_button_down(int btn) {
  return raylib::IsMouseButtonDown(btn);
}

AH_DEF bool RaylibPlatformAPI::is_mouse_button_released(int btn) {
  return raylib::IsMouseButtonReleased(btn);
}

AH_DEF bool RaylibPlatformAPI::is_mouse_button_up(int btn) {
  return raylib::IsMouseButtonUp(btn);
}

AH_DEF float RaylibPlatformAPI::get_mouse_wheel_move() { return raylib::GetMouseWheelMove(); }

AH_DEF RaylibPlatformAPI::Vec2 RaylibPlatformAPI::get_mouse_position() {
  auto p = raylib::GetMousePosition();
  return {p.x, p.y};
}

AH_DEF RaylibPlatformAPI::Vec2 RaylibPlatformAPI::get_screen_to_world_2d(const Vec2 &position,
                                   const Camera2D &camera) {
  const auto world = raylib::GetScreenToWorld2D({position.x, position.y}, camera);
  return {world.x, world.y};
}

AH_DEF RaylibPlatformAPI::Vec2 RaylibPlatformAPI::get_world_to_screen_2d(const Vec2 &position,
                                   const Camera2D &camera) {
  const auto screen =
      raylib::GetWorldToScreen2D({position.x, position.y}, camera);
  return {screen.x, screen.y};
}

AH_DEF void RaylibPlatformAPI::begin_mode_2d(const Camera2D &camera) {
  raylib::BeginMode2D(camera);
}

AH_DEF void RaylibPlatformAPI::end_mode_2d() { raylib::EndMode2D(); }

AH_DEF bool & RaylibPlatformAPI::quit_flag() {
  static bool flag = false;
  return flag;
}

AH_DEF void RaylibPlatformAPI::request_quit() { quit_flag() = true; }

AH_DEF void RaylibPlatformAPI::run(const RunConfig &cfg) {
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

AH_DEF void route_backend_logs(
    LogSeverity min_level,
    std::function<bool(LogSeverity, std::string_view)> filter) {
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

AH_DEF void clear_backend_log_route() {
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

} // namespace afterhours::graphics

#endif // AFTER_HOURS_USE_RAYLIB
