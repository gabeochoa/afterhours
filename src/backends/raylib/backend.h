// vendor/afterhours/src/graphics/raylib/raylib_backend.h
// Raylib backend implementation - header-only
//
// Include this header in exactly one translation unit to register the raylib
// backend. Alternatively, call
// afterhours::graphics::raylib::ensure_registered() before init().

#pragma once

#ifdef AFTER_HOURS_USE_RAYLIB

#include "../../file_drop.h"
#include "../../graphics_common.h"
#include "../../input_activity.h"
#include "../../window_events.h"
#include "font_helper.h"
#include "headless.h"
#include "windowed.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <mutex>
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
  } else {
    storage() = RaylibWindowed{};
    ok = std::get<RaylibWindowed>(storage()).init(cfg);
  }
  if (ok && cfg.audio)
    open_audio();
  return ok;
}

inline void raylib_shutdown() {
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

// Input raylib has reported and no frame has taken yet.
//
// Raylib has no event callback and no wait: PollInputEvents() is how a host
// learns anything happened, and it clears the key and character queues, the
// wheel delta and the pressed edges on its way in. A loop that polls to decide
// whether a frame is due therefore destroys the evidence for any frame it
// decides to defer -- a wheel notch seen 4ms before the cap was gone by the
// cap. So the backend owns what a poll produces: queues are drained into ours,
// the wheel accumulates, edges latch, and a frame boundary is what clears
// them, exactly as the next poll used to.
struct HostInputState {
  std::deque<int> chars;
  std::deque<int> keys;
  float wheel_x = 0.f;
  float wheel_y = 0.f;
  bool wheel_counted = false; // this poll's delta is already in the total
  bool scanned = false;       // this poll's edges are already latched
  bool key_edge = false;
  bool button_edge = false;
  bool window_resized = false;
  bool window_changed = false;
  bool files_dropped = false;
  bool pointer_moved = false;
  bool have_mouse = false;
  raylib::Vector2 last_mouse{};
  bool button_down[7]{};
  // The edges themselves, not only that there were some. A host that samples
  // the activity, decides the cap has not come due and polls again would
  // otherwise be told a key was pressed and then be unable to find out which.
  bool key_pressed[512]{};
  bool key_released[512]{};
  bool key_repeat[512]{};
  bool button_pressed[7]{};
  bool button_released[7]{};
  uint64_t drawing_boundaries = 0;
};

inline HostInputState &host_input_state() {
  static HostInputState s;
  return s;
}

// Draining is idempotent, so a reader can call this without knowing whether
// the loop got there first. Order is the point: what an earlier poll produced
// stays in front of what this one did.
inline void capture_input_queues() {
  if (!raylib::IsWindowReady())
    return;
  auto &s = host_input_state();
  bool text = false, key = false;
  for (int c = raylib::GetCharPressed(); c > 0; c = raylib::GetCharPressed()) {
    s.chars.push_back(c);
    text = true;
  }
  for (int k = raylib::GetKeyPressed(); k > 0; k = raylib::GetKeyPressed()) {
    s.keys.push_back(k);
    key = true;
  }
  if (text)
    input_activity::note(input_activity::Bits::Text);
  if (key)
    input_activity::note(input_activity::Bits::Key);
}

inline raylib::Vector2 pending_wheel() {
  auto &s = host_input_state();
  if (raylib::IsWindowReady() && !s.wheel_counted) {
    const raylib::Vector2 wheel = raylib::GetMouseWheelMoveV();
    s.wheel_x += wheel.x;
    s.wheel_y += wheel.y;
    s.wheel_counted = true;
    if (wheel.x != 0.f || wheel.y != 0.f)
      input_activity::note(input_activity::Bits::Wheel);
  }
  return {s.wheel_x, s.wheel_y};
}

// A poll, and the bookkeeping that says its results have not been taken yet.
// EndDrawing polls too, and says the same thing in end_drawing below.
inline void poll_input_events() {
  raylib::PollInputEvents();
  auto &s = host_input_state();
  s.wheel_counted = false;
  s.scanned = false;
}

// Everything a frame was given, withdrawn. Unread characters and keys go too:
// raylib's next poll would have cleared them, and a field that was disabled
// for a frame must not type that frame's text when it comes back.
inline void clear_frame_input() {
  auto &s = host_input_state();
  s.chars.clear();
  s.keys.clear();
  s.wheel_x = s.wheel_y = 0.f;
  s.key_edge = s.button_edge = s.window_resized = s.window_changed =
        s.files_dropped = s.pointer_moved = false;
  std::fill(std::begin(s.key_pressed), std::end(s.key_pressed), false);
  std::fill(std::begin(s.key_released), std::end(s.key_released), false);
  std::fill(std::begin(s.key_repeat), std::end(s.key_repeat), false);
  std::fill(std::begin(s.button_pressed), std::end(s.button_pressed), false);
  std::fill(std::begin(s.button_released), std::end(s.button_released),
            false);
}

struct HostInputActivity {
  bool immediate = false;
  bool continuous = false;
};

inline void poll_window_events();

// Take what the last poll produced, once. Raylib's state does not move
// between polls, so a second look would only latch the same edges again --
// and after a frame boundary cleared them, it would resurrect them.
inline void capture_host_input() {
  auto &s = host_input_state();
  if (!raylib::IsWindowReady())
    return;
  capture_input_queues();
  (void)pending_wheel();
  if (s.scanned)
    return;
  s.scanned = true;
  input_activity::Bits found = input_activity::Bits::None;
  const raylib::Vector2 mouse = raylib::GetMousePosition();
  if (s.have_mouse &&
      (mouse.x != s.last_mouse.x || mouse.y != s.last_mouse.y)) {
    s.pointer_moved = true;
    found |= input_activity::Bits::Pointer;
  }
  s.have_mouse = true;
  s.last_mouse = mouse;
  if (raylib::IsWindowResized())
    s.window_resized = true;
  // Focus and occlusion are only visible by asking, and begin_frame asking
  // was too late for a loop deciding whether there is a frame. The push
  // requests the frame and notes the generation; the latch is what stops a
  // queue nobody takes from admitting every callback after it.
  const std::size_t queued = window_events::pending_count();
  poll_window_events();
  if (window_events::pending_count() != queued)
    s.window_changed = true;
  if (file_drop::enabled() && raylib::IsFileDropped()) {
    s.files_dropped = true;
    found |= input_activity::Bits::Window;
  }
  // Button edges from levels, not IsMouseButtonPressed: that query loses
  // presses on macOS, which is why mouse_edges.h exists.
  for (int b = 0; b < 7; b++) {
    const bool down = raylib::IsMouseButtonDown(b);
    if (down != s.button_down[b]) {
      s.button_edge = true;
      (down ? s.button_pressed[b] : s.button_released[b]) = true;
      found |= input_activity::Bits::Pointer;
    }
    s.button_down[b] = down;
  }
  // The queues catch a tap that began and ended inside one poll, where the
  // pressed array sees no change at all; the arrays catch the keys that
  // queue nothing. Every key, because the latch is what a deferred frame
  // reads and stopping at the first edge would keep the rest for nobody.
  for (int k = 32; k < 512; k++) {
    const bool pressed = raylib::IsKeyPressed(k);
    const bool released = raylib::IsKeyReleased(k);
    const bool repeat = raylib::IsKeyPressedRepeat(k);
    s.key_pressed[k] = s.key_pressed[k] || pressed;
    s.key_released[k] = s.key_released[k] || released;
    s.key_repeat[k] = s.key_repeat[k] || repeat;
    if (pressed || released || repeat) {
      s.key_edge = true;
      found |= input_activity::Bits::Key;
    }
  }
  input_activity::note(found);
}

inline bool host_input_held() {
  const auto &s = host_input_state();
  if (!raylib::IsWindowReady() || !raylib::IsWindowFocused())
    return false;
  for (int b = 0; b < 7; b++)
    if (s.button_down[b])
      return true;
  for (int k = 32; k < 512; k++)
    if (raylib::IsKeyDown(k))
      return true;
  return false;
}

// The pending input, reduced without consuming any of it.
inline input_activity::Snapshot pending_input_activity() {
  capture_host_input();
  const auto &s = host_input_state();
  input_activity::Snapshot out;
  out.generation = input_activity::generation();
  out.held = host_input_held();
  if (s.pointer_moved || s.button_edge)
    out.bits |= input_activity::Bits::Pointer;
  if (s.key_edge || !s.keys.empty())
    out.bits |= input_activity::Bits::Key;
  if (!s.chars.empty())
    out.bits |= input_activity::Bits::Text;
  if (s.wheel_x != 0.f || s.wheel_y != 0.f)
    out.bits |= input_activity::Bits::Wheel;
  if (s.window_resized || s.window_changed || s.files_dropped ||
      window_events::pending_count() > 0)
    out.bits |= input_activity::Bits::Window;
  return out;
}

// What is pending, in the scheduler's two classes. Edges are immediate; a
// pointer still moving, a wheel still turning and a key still held are
// continuous, so a gesture runs at the cap rather than past it and an edge
// drag keeps autoscrolling while nothing is arriving. Sokol says the same
// thing from its own state, which is what makes the two backends agree.
inline HostInputActivity host_input_activity() {
  capture_host_input();
  const auto &s = host_input_state();
  if (!raylib::IsWindowReady())
    return {};
  return {s.key_edge || s.button_edge || s.window_resized ||
                  s.window_changed || s.files_dropped ||
              !s.chars.empty() || !s.keys.empty(),
          s.pointer_moved || s.wheel_x != 0.f || s.wheel_y != 0.f ||
              host_input_held()};
}

// The run loop's own timing, live so set_target_fps can change it mid-run.
inline frame_loop::CadenceDriver &cadence() {
  static frame_loop::CadenceDriver driver;
  return driver;
}
inline int &target_fps() {
  static int fps = 0;
  return fps;
}
inline bool &run_loop_active() {
  static bool active = false;
  return active;
}

// Raylib has no lifecycle callback, so this is transitions between polls:
// focus, occlusion, size and scale. There is no activation or exposure
// separate from those to report, and inventing them from focus would tell an
// app two things about one event. Idempotent within a poll -- size is compared
// rather than IsWindowResized() trusted, because that flag stays up until the
// next poll and both the input capture and begin_frame ask here.
inline void poll_window_events() {
  using namespace window_events;
  static float last_dpi = 0.f;
  static bool was_occluded = false;
  static bool was_focused = false;
  static int last_width = 0;
  static int last_height = 0;
  if (!raylib::IsWindowReady())
    return;
  const float scale = raylib::GetWindowScaleDPI().x;
  const int width = raylib::GetScreenWidth();
  const int height = raylib::GetScreenHeight();
  const bool focused = raylib::IsWindowFocused();
  if (focused != was_focused) {
    push({focused ? Type::Focused : Type::Unfocused, width, height, scale});
    was_focused = focused;
  }
  const bool occ = raylib::IsWindowHidden() || raylib::IsWindowMinimized();
  if (occ != was_occluded) {
    push({occ ? Type::Occluded : Type::Revealed, width, height, scale});
    was_occluded = occ;
  }
  if (last_width > 0 && (width != last_width || height != last_height))
    push({Type::Resized, width, height, scale});
  last_width = width;
  last_height = height;
  if (last_dpi > 0.f && scale > 0.f && scale != last_dpi)
    push({Type::ScaleChanged, width, height, scale});
  if (scale > 0.f)
    last_dpi = scale;
}

inline void raylib_begin_frame() {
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

inline void raylib_end_frame() {
  std::visit(
      [](auto &backend) {
        using T = std::decay_t<decltype(backend)>;
        if constexpr (!std::is_same_v<T, std::monostate>) {
          backend.end_frame();
        }
      },
      storage());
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
  static void set_window_size(int w, int h) { raylib::SetWindowSize(w, h); }
  static void set_window_min_size(int w, int h) {
    raylib::SetWindowMinSize(w, h);
  }
  static bool window_resize_pending() { return false; }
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
  static void set_target_fps(int fps) {
    raylib_backend::target_fps() = fps;
    // Inside run() the scheduler owns the wait, because a sleep inside
    // EndDrawing cannot be woken by a worker finishing. A host with its own
    // loop keeps raylib's cap exactly as before.
    if (!raylib_backend::run_loop_active())
      raylib::SetTargetFPS(fps);
  }
  static void set_exit_key(int key) { raylib::SetExitKey(key); }
  static void set_trace_log_level(int level) {
    backend_log_detail::note_raylib_level(level);
    raylib::SetTraceLogLevel(level);
  }

  static void set_trace_log_level(TraceLogLevel level) {
    set_trace_log_level(static_cast<int>(level));
  }

  // ── Frame ──
  static void begin_drawing() { raylib::BeginDrawing(); }
  static void end_drawing() {
    // Before, not after: EndDrawing polls, and what it polls belongs to the
    // next frame rather than to the one that just drew.
    raylib_backend::clear_frame_input();
    raylib::EndDrawing();
    auto &input = raylib_backend::host_input_state();
    input.wheel_counted = false;
    input.scanned = false;
    input.drawing_boundaries++;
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
  static float get_frame_time() {
    // Time since the last frame the app ran. Raylib's timer holds the
    // duration of the frame before an idle stretch, so a toast that should
    // have expired during the stretch would start again from it.
    if (raylib_backend::run_loop_active())
      return static_cast<float>(frame_loop::last_frame_decision().dt);
    return raylib::GetFrameTime();
  }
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
  static void begin_shader_mode(ShaderType &shader) {
    raylib::BeginShaderMode(shader);
  }
  static void end_shader_mode() { raylib::EndShaderMode(); }

  // ── Input: keyboard ──
  // Latched or live: the latch holds an edge a later poll cleared, and the
  // live query covers a host that never asked the backend to look.
  static bool is_key_pressed(int key) {
    return (key >= 0 && key < 512 &&
            raylib_backend::host_input_state().key_pressed[key]) ||
           raylib::IsKeyPressed(key);
  }
  static bool is_key_down(int key) { return raylib::IsKeyDown(key); }
  static bool is_key_released(int key) {
    return (key >= 0 && key < 512 &&
            raylib_backend::host_input_state().key_released[key]) ||
           raylib::IsKeyReleased(key);
  }
  static bool is_key_pressed_repeat(int key) {
    return (key >= 0 && key < 512 &&
            raylib_backend::host_input_state().key_repeat[key]) ||
           raylib::IsKeyPressedRepeat(key);
  }
  static int get_char_pressed() {
    raylib_backend::capture_input_queues();
    auto &chars = raylib_backend::host_input_state().chars;
    if (chars.empty())
      return 0;
    const int c = chars.front();
    chars.pop_front();
    return c;
  }
  static int get_key_pressed() {
    raylib_backend::capture_input_queues();
    auto &keys = raylib_backend::host_input_state().keys;
    if (keys.empty())
      return 0;
    const int k = keys.front();
    keys.pop_front();
    return k;
  }

  // ── Input: mouse ──
  static bool is_mouse_button_pressed(int btn) {
    return (btn >= 0 && btn < 7 &&
            raylib_backend::host_input_state().button_pressed[btn]) ||
           raylib::IsMouseButtonPressed(btn);
  }
  static bool is_mouse_button_down(int btn) {
    return raylib::IsMouseButtonDown(btn);
  }
  static bool is_mouse_button_released(int btn) {
    return (btn >= 0 && btn < 7 &&
            raylib_backend::host_input_state().button_released[btn]) ||
           raylib::IsMouseButtonReleased(btn);
  }
  static bool is_mouse_button_up(int btn) {
    return raylib::IsMouseButtonUp(btn);
  }
  static float get_mouse_wheel_move() {
    return raylib_backend::pending_wheel().y;
  }
  static raylib::Vector2 get_mouse_wheel_move_v() {
    return raylib_backend::pending_wheel();
  }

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
  static void begin_mode_2d(const Camera2D &camera) {
    raylib::BeginMode2D(camera);
  }
  static void end_mode_2d() { raylib::EndMode2D(); }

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
    raylib_backend::target_fps() = cfg.target_fps;
    raylib_backend::cadence().configure(cfg.frame_mode, cfg.target_fps);
    raylib_backend::cadence().prime();
    frame_loop::request_frame();
    if (cfg.init)
      cfg.init();
    auto run_frame = [&cfg] {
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
    if (!headless) {
      // The scheduler owns the wait from here. Raylib's own cap sleeps inside
      // EndDrawing, where nothing can wake it, so a worker finishing or a
      // click arriving during the sleep waited out the whole cap; and its
      // on-demand loop polled every 100ms, which was the input latency of an
      // idle app. Now the loop sleeps until the next frame is due or the
      // schedule changes, polling in short slices because raylib exposes no
      // event wait -- and a poll that finds something the cap defers keeps it,
      // in HostInputState, rather than clearing it.
      raylib_backend::run_loop_active() = true;
      raylib::SetTargetFPS(0);
      auto &driver = raylib_backend::cadence();
      while (!window_should_close() && !quit_flag()) {
        frame_loop::AdmissionInput input = frame_loop::take_admission_input();
        const auto local = raylib_backend::host_input_activity();
        if (local.immediate)
          input.add_immediate(frame_loop::FrameReason::Input);
        if (local.continuous)
          input.add_continuous(frame_loop::FrameReason::Input);
        const auto decision = driver.on_callback_at(
            frame_loop::now_seconds(), input, frame_loop::mode(),
            raylib_backend::target_fps());
        frame_loop::note_decision(decision);
        if (decision.admitted) {
          const uint64_t boundaries =
              raylib_backend::host_input_state().drawing_boundaries;
          frame_loop::begin_admitted_frame();
          run_frame();
          frame_loop::end_admitted_frame();
          // A frame that never drew still took the input it was admitted for.
          if (raylib_backend::host_input_state().drawing_boundaries ==
              boundaries)
            raylib_backend::clear_frame_input();
          continue;
        }
        driver.retarget(frame_loop::mode(), raylib_backend::target_fps());
        const auto next = driver.seconds_until_next_frame(input);
        constexpr double kPollSlice = 0.005;
        const double sleep =
            next ? std::min(kPollSlice, std::max(*next, 0.001)) : kPollSlice;
        frame_loop::wait_for_change(
            static_cast<int>(std::ceil(sleep * 1000.0)),
            frame_loop::generation());
        raylib_backend::poll_input_events();
      }
      raylib_backend::run_loop_active() = false;
    } else {
      // No window to ask whether it should close, so run until the app quits.
      while (!quit_flag()) {
        frame_loop::consume_frame_request();
        frame_loop::note_frame(true);
        frame_loop::begin_admitted_frame();
        run_frame();
        frame_loop::end_admitted_frame();
      }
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
