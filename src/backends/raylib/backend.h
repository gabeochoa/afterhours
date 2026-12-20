#pragma once

// The raylib backend, declared. RaylibPlatformAPI is reachable by games
// and by the input plugin, so the whole struct is here, constants and
// all; its bodies, the windowed and headless backends, the log route and
// rlgl are in backend_impl.h. See docs/compiled_mode.md.

#include "../../config.h"

#ifdef AFTER_HOURS_USE_RAYLIB

#include <concepts>
#include <functional>
#include <string_view>
#include <type_traits>

#include "../../graphics_common.h"
#include "../../logging.h"

namespace afterhours::graphics {

namespace raylib_backend {

// Ensure the raylib backend is registered. Safe to call multiple times.
void ensure_registered();

// Registration stays in the header, and that is load-bearing in compiled
// mode: an inline variable here references ensure_registered() from every
// unit that includes this file, which is what pulls the backend object out
// of the archive. A static initializer inside that object would only run
// if something else had already pulled it in, and a game that calls
// nothing but graphics::init() would find no backend registered.
namespace detail {
struct AutoRegister {
  AutoRegister() { ensure_registered(); }
};
inline AutoRegister auto_register{};
} // namespace detail

} // namespace raylib_backend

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
  static void init_window(int w, int h, const char *title);

  static void close_window();
  static bool window_should_close();
  static bool is_window_ready();
  static bool is_window_fullscreen();
  static bool is_window_focused();
  static bool is_window_state(unsigned int flags);
  static bool is_window_hidden();
  static bool is_window_maximized();
  static int get_monitor_count();
  static int get_monitor_width(int monitor);
  static int get_monitor_height(int monitor);
  static Vector2Type get_monitor_position(int monitor);
  static const char *get_monitor_name(int monitor);
  static int get_current_monitor();
  static Vector2Type get_window_scale_dpi();
  static Vector2Type get_window_position();
  static void set_window_position(int x, int y);
  static int get_render_width();
  static int get_render_height();
  static void hide_cursor();
  static void show_cursor();
  static void enable_cursor();
  static void disable_cursor();
  static bool is_cursor_hidden();
  static void set_mouse_cursor(int cursor);
  static void set_random_seed(unsigned int seed);
  static void set_shapes_texture(TextureType texture, RectangleType source);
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

  // ── Config ──
  static void set_config_flags(unsigned int flags);
  static void set_target_fps(int fps);
  static void set_exit_key(int key);
  static void set_trace_log_level(int level);

  static void set_trace_log_level(TraceLogLevel level);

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
  static int get_screen_width();
  static int get_screen_height();
  static float get_frame_time();
  static float get_fps();
  static double get_time();

  // ── Text measurement ──
  static int measure_text(const char *text, int fontSize);

  // ── Screenshots ──
  static void take_screenshot(const char *fileName);
  static void set_render_texture_filter(RenderTextureType &rt, int filter);

  // ── Shaders ──
  static ShaderType load_shader(const char *vsFileName, const char *fsFileName);
  // A live custom program, which raylib's own IsShaderValid can't tell you.
  // A link failure or a missing file comes back as the default program with
  // its own location table, so it passes IsShaderValid and `id != 0` alike.
  // A compile failure is the other shape: id 0 and a null table.
  static bool is_shader_valid(const ShaderType &shader);
  static void unload_shader(ShaderType &shader);
  static int get_shader_location(ShaderType &shader, const char *uniformName);
  static void set_shader_value(ShaderType &shader, int locIndex,
                               const void *value, int uniformType);
  static ShaderType load_shader_from_memory(const char *vsCode,
                                            const char *fsCode);
  static int get_shader_location_attrib(ShaderType &shader,
                                        const char *attribName);
  static void set_shader_value_v(ShaderType &shader, int locIndex,
                                 const void *value, int uniformType,
                                 int count);
  static void set_shader_value_matrix(ShaderType &shader, int locIndex,
                                      MatrixType mat);
  static void set_shader_value_texture(ShaderType &shader, int locIndex,
                                       TextureType texture);
  static void begin_shader_mode(ShaderType &shader);
  static void end_shader_mode();

  // ── Input: keyboard ──
  static bool is_key_pressed(int key);
  static bool is_key_down(int key);
  static bool is_key_released(int key);
  static bool is_key_pressed_repeat(int key);
  static int get_char_pressed();
  static int get_key_pressed();

  // ── Input: mouse ──
  static bool is_mouse_button_pressed(int btn);
  static bool is_mouse_button_down(int btn);
  static bool is_mouse_button_released(int btn);
  static bool is_mouse_button_up(int btn);
  static float get_mouse_wheel_move();

  using Vec2 = raylib::Vector2;
  using Camera2D = raylib::Camera2D;
  static Vec2 get_mouse_position();
  static Vec2 get_screen_to_world_2d(const Vec2 &position,
                                     const Camera2D &camera);
  static Vec2 get_world_to_screen_2d(const Vec2 &position,
                                     const Camera2D &camera);
  static void begin_mode_2d(const Camera2D &camera);
  static void end_mode_2d();

  // ── Application control ──
  static bool &quit_flag();

  static void request_quit();

  // ── Unified run loop ──
  static void run(const RunConfig &cfg);};

// Route raylib's own trace log through afterhours logging, or give it back.
void route_backend_logs(
    LogSeverity min_level = LogSeverity::LOG_INFO,
    std::function<bool(LogSeverity, std::string_view)> filter = {});

void clear_backend_log_route();

static_assert(PlatformBackend<RaylibPlatformAPI>,
              "RaylibPlatformAPI must satisfy PlatformBackend concept");

} // namespace afterhours::graphics

#ifndef AH_COMPILED
#include "backend_impl.h"
#endif

#endif // AFTER_HOURS_USE_RAYLIB
