#pragma once

#include "config.h"
#include "graphics_common.h"
#include "shader_failures.h"
#include "window_helpers.h"

#include <fstream>

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/backend.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/backend.h"
#endif

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "plugins/e2e_testing/test_input.h"
#endif

namespace afterhours::graphics {

#ifdef AFTER_HOURS_USE_RAYLIB
using PlatformAPI = RaylibPlatformAPI;
#elif defined(AFTER_HOURS_SOKOL)
using PlatformAPI = MetalPlatformAPI;
#else
#error                                                                         \
    "No graphics backend defined. Define AFTER_HOURS_USE_RAYLIB, AFTER_HOURS_USE_SOKOL, AFTER_HOURS_USE_METAL, or AFTER_HOURS_USE_VULKAN (AFTER_HOURS_USE_NONE and AFTER_HOURS_USE_PSX have no graphics API)."
#endif

using Camera2D = PlatformAPI::Camera2D;

inline constexpr unsigned int FLAG_WINDOW_RESIZABLE =
    PlatformAPI::FLAG_WINDOW_RESIZABLE;
inline constexpr unsigned int FLAG_VSYNC_HINT = PlatformAPI::FLAG_VSYNC_HINT;
inline constexpr unsigned int FLAG_BORDERLESS_WINDOWED_MODE =
    PlatformAPI::FLAG_BORDERLESS_WINDOWED_MODE;
inline constexpr int LOG_ERROR = PlatformAPI::LOG_ERROR;
inline constexpr int TEXTURE_FILTER_BILINEAR =
    PlatformAPI::TEXTURE_FILTER_BILINEAR;
inline constexpr int TEXTURE_FILTER_POINT = PlatformAPI::TEXTURE_FILTER_POINT;
inline constexpr int TEXTURE_FILTER_TRILINEAR =
    PlatformAPI::TEXTURE_FILTER_TRILINEAR;
inline constexpr int SHADER_UNIFORM_VEC2 = PlatformAPI::SHADER_UNIFORM_VEC2;
inline constexpr int SHADER_UNIFORM_FLOAT = PlatformAPI::SHADER_UNIFORM_FLOAT;
inline constexpr int SHADER_UNIFORM_VEC4 = PlatformAPI::SHADER_UNIFORM_VEC4;
inline constexpr int SHADER_UNIFORM_VEC3 = PlatformAPI::SHADER_UNIFORM_VEC3;
inline constexpr int SHADER_UNIFORM_INT = PlatformAPI::SHADER_UNIFORM_INT;
inline constexpr int SHADER_UNIFORM_IVEC2 = PlatformAPI::SHADER_UNIFORM_IVEC2;
inline constexpr int SHADER_UNIFORM_IVEC3 = PlatformAPI::SHADER_UNIFORM_IVEC3;
inline constexpr int SHADER_UNIFORM_IVEC4 = PlatformAPI::SHADER_UNIFORM_IVEC4;
inline constexpr int SHADER_UNIFORM_SAMPLER2D =
    PlatformAPI::SHADER_UNIFORM_SAMPLER2D;
// Mouse cursor shapes (raylib MOUSE_CURSOR_* numbering).
inline constexpr int MOUSE_CURSOR_DEFAULT = PlatformAPI::MOUSE_CURSOR_DEFAULT;
inline constexpr int MOUSE_CURSOR_ARROW = PlatformAPI::MOUSE_CURSOR_ARROW;
inline constexpr int MOUSE_CURSOR_IBEAM = PlatformAPI::MOUSE_CURSOR_IBEAM;
inline constexpr int MOUSE_CURSOR_CROSSHAIR =
    PlatformAPI::MOUSE_CURSOR_CROSSHAIR;
inline constexpr int MOUSE_CURSOR_POINTING_HAND =
    PlatformAPI::MOUSE_CURSOR_POINTING_HAND;
inline constexpr int MOUSE_CURSOR_RESIZE_EW = PlatformAPI::MOUSE_CURSOR_RESIZE_EW;
inline constexpr int MOUSE_CURSOR_RESIZE_NS = PlatformAPI::MOUSE_CURSOR_RESIZE_NS;
inline constexpr int MOUSE_CURSOR_RESIZE_NWSE =
    PlatformAPI::MOUSE_CURSOR_RESIZE_NWSE;
inline constexpr int MOUSE_CURSOR_RESIZE_NESW =
    PlatformAPI::MOUSE_CURSOR_RESIZE_NESW;
inline constexpr int MOUSE_CURSOR_RESIZE_ALL =
    PlatformAPI::MOUSE_CURSOR_RESIZE_ALL;
inline constexpr int MOUSE_CURSOR_NOT_ALLOWED =
    PlatformAPI::MOUSE_CURSOR_NOT_ALLOWED;

inline void init_window(int w, int h, const char *title) {
  PlatformAPI::init_window(w, h, title);
}
inline void close_window() { PlatformAPI::close_window(); }
inline bool window_should_close() { return PlatformAPI::window_should_close(); }
inline bool is_window_ready() { return PlatformAPI::is_window_ready(); }
inline bool is_window_fullscreen() {
  return PlatformAPI::is_window_fullscreen();
}
inline bool is_window_borderless_windowed() {
  return PlatformAPI::is_window_borderless_windowed();
}
inline bool is_window_focused() { return PlatformAPI::is_window_focused(); }
inline bool is_window_state(unsigned int flags) {
  return PlatformAPI::is_window_state(flags);
}
inline bool is_window_hidden() { return PlatformAPI::is_window_hidden(); }
inline bool is_window_maximized() {
  return PlatformAPI::is_window_maximized();
}
inline int get_monitor_count() { return PlatformAPI::get_monitor_count(); }
inline int get_monitor_width(int monitor) {
  return PlatformAPI::get_monitor_width(monitor);
}
inline int get_monitor_height(int monitor) {
  return PlatformAPI::get_monitor_height(monitor);
}
inline Vector2Type get_monitor_position(int monitor) {
  return PlatformAPI::get_monitor_position(monitor);
}
inline std::string get_monitor_name(int monitor) {
  const char *name = PlatformAPI::get_monitor_name(monitor);
  return name ? name : "";
}
inline int get_current_monitor() {
  return PlatformAPI::get_current_monitor();
}
inline Vector2Type get_window_scale_dpi() {
  return PlatformAPI::get_window_scale_dpi();
}
inline Vector2Type get_window_position() {
  return PlatformAPI::get_window_position();
}
inline void set_window_position(int x, int y) {
  PlatformAPI::set_window_position(x, y);
}
inline int get_render_width() { return PlatformAPI::get_render_width(); }
inline int get_render_height() { return PlatformAPI::get_render_height(); }
inline void hide_cursor() { PlatformAPI::hide_cursor(); }
inline void show_cursor() { PlatformAPI::show_cursor(); }
inline void enable_cursor() { PlatformAPI::enable_cursor(); }
inline void disable_cursor() { PlatformAPI::disable_cursor(); }
inline bool is_cursor_hidden() { return PlatformAPI::is_cursor_hidden(); }
inline void set_mouse_cursor(int cursor) {
  PlatformAPI::set_mouse_cursor(cursor);
}
inline void set_random_seed(unsigned int seed) {
  PlatformAPI::set_random_seed(seed);
}
inline void set_shapes_texture(TextureType texture, RectangleType source) {
  PlatformAPI::set_shapes_texture(texture, source);
}
// Opens an http/https/mailto URL in the platform browser. Other schemes
// are rejected (returns false) rather than handed to a shell.
inline bool open_url(const char *url) {
  if (!url)
    return false;
  const std::string u(url);
  const bool scheme_ok = u.starts_with("https://") ||
                         u.starts_with("http://") ||
                         u.starts_with("mailto:");
  const bool has_bad_char =
      u.find_first_of("'\"`$\\") != std::string::npos ||
      u.find('\n') != std::string::npos ||
      u.find('\r') != std::string::npos;
  if (!scheme_ok || has_bad_char)
    return false;
  return PlatformAPI::open_url(url);
}
inline void toggle_fullscreen() { PlatformAPI::toggle_fullscreen(); }
inline void toggle_borderless_windowed() {
  PlatformAPI::toggle_borderless_windowed();
}
inline void minimize_window() { PlatformAPI::minimize_window(); }
inline void set_window_size(int w, int h) { PlatformAPI::set_window_size(w, h); }
inline void set_window_min_size(int w, int h) {
  PlatformAPI::set_window_min_size(w, h);
}
inline bool window_resize_pending() {
  return PlatformAPI::window_resize_pending();
}
inline void set_window_state(unsigned int flags) {
  PlatformAPI::set_window_state(flags);
}
inline void clear_window_state(unsigned int flags) {
  PlatformAPI::clear_window_state(flags);
}
inline unsigned int window_state() { return PlatformAPI::window_state(); }

inline CursorMode get_cursor_mode() { return cursor_mode_state(); }

inline void set_cursor_mode(CursorMode mode) {
  if (cursor_mode_state() == mode) return;
  cursor_mode_state() = mode;
  PlatformAPI::set_cursor_mode(mode);
}

inline void set_config_flags(unsigned int flags) {
  PlatformAPI::set_config_flags(flags);
}
inline void set_target_fps(int fps) { PlatformAPI::set_target_fps(fps); }
inline void set_exit_key(int key) { PlatformAPI::set_exit_key(key); }
inline void set_trace_log_level(int level) {
  PlatformAPI::set_trace_log_level(level);
}
inline void set_trace_log_level(TraceLogLevel level) {
  PlatformAPI::set_trace_log_level(level);
}

#if !defined(AFTER_HOURS_USE_RAYLIB)
inline void route_backend_logs(
    LogSeverity min_level = LogSeverity::LOG_INFO,
    std::function<bool(LogSeverity, std::string_view)> filter = {}) {
  (void)min_level;
  (void)filter;
}

inline void clear_backend_log_route() {}
#endif

inline void begin_drawing() { PlatformAPI::begin_drawing(); }
inline void end_drawing() {
  PlatformAPI::end_drawing();
  mouse_edges::close_frame();
}
inline void clear_background(::afterhours::ColorLike auto c) {
  PlatformAPI::clear_background(c);
}

inline int get_screen_width() { return PlatformAPI::get_screen_width(); }
inline int get_screen_height() { return PlatformAPI::get_screen_height(); }
inline float get_frame_time() { return PlatformAPI::get_frame_time(); }
inline float get_fps() { return PlatformAPI::get_fps(); }
inline double get_time() { return PlatformAPI::get_time(); }

inline int measure_text(const char *text, int fontSize) {
  return PlatformAPI::measure_text(text, fontSize);
}

inline void take_screenshot(const char *fileName) {
  PlatformAPI::take_screenshot(fileName);
}
inline void set_render_texture_filter(RenderTextureType &rt, int filter) {
  PlatformAPI::set_render_texture_filter(rt, filter);
}
// Whether the handle holds a live custom program. Raylib's default program
// doesn't count, however it arrived: a link failure and a missing file both
// come back wearing it, and so does a load that asked for no stages at all.
// Sokol has no default, so there it means the backend still holds the shader.
//
// This answers for the handle, not for the request. A missing vertex file
// beside a good fragment shader links against raylib's default vertex stage
// and leaves a genuinely live program, so shader_failures() is the one that
// knows the shader you asked for isn't the shader you got.
inline bool is_shader_valid(const ShaderType &shader) {
  return PlatformAPI::is_shader_valid(shader);
}

namespace shader_detail {
inline bool readable_file(const char *path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec))
    return false;
  std::ifstream in(path);
  return in.good();
}

// Raylib reads a missing file as no source at all and quietly substitutes
// its own stage, so the only honest place to catch it is before the call.
inline std::string missing_stages(const char *vsFileName,
                                  const char *fsFileName) {
  std::string problem;
  const auto note = [&problem](const char *stage, const char *path) {
    if (!path || readable_file(path))
      return;
    if (!problem.empty())
      problem += "; ";
    problem += stage;
    problem += " shader file not found or unreadable: ";
    problem += path;
  };
  note("vertex", vsFileName);
  note("fragment", fsFileName);
  return problem;
}

inline void note_load(const std::string &name, const std::string &vertex,
                      const std::string &fragment, bool requested,
                      const ShaderType &shader, std::string known_problem) {
  record_shader_load_attempt(name);
  if (!known_problem.empty()) {
    record_shader_failure(name, vertex, fragment, std::move(known_problem));
    return;
  }
  // Asking for no stages is a fair request where the backend has a default
  // program to give you. Where it hasn't, nothing came back and that counts.
  const bool failed = requested ? !is_shader_valid(shader) : shader.id == 0;
  if (!failed)
    return;
  record_shader_failure(
      name, vertex, fragment,
      shader.id == 0
          ? "backend returned no shader (a stage failed to compile, or the "
            "backend doesn't support this source; see backend log)"
          : "backend returned a fallback shader instead of the requested one "
            "(link failed or a source was missing; see backend log)");
}
} // namespace shader_detail

// The loaders below return exactly what the backend returned, fallback and
// all, so a shipping game keeps drawing the way it draws today. What changes
// is that a load which didn't produce the requested shader lands in
// shader_failures() under its name, where a test can find it. Give a shader a
// name when its path won't identify it, which is every shader built from
// memory.
inline ShaderType load_shader_named(const std::string &name,
                                    const char *vsFileName,
                                    const char *fsFileName) {
  const std::string problem =
      shader_detail::missing_stages(vsFileName, fsFileName);
  ShaderType shader = PlatformAPI::load_shader(vsFileName, fsFileName);
  shader_detail::note_load(
      name.empty() ? (fsFileName ? fsFileName
                                 : (vsFileName ? vsFileName : "<default shader>"))
                   : name,
      vsFileName ? vsFileName : "", fsFileName ? fsFileName : "",
      vsFileName || fsFileName, shader, problem);
  return shader;
}
inline ShaderType load_shader(const char *vsFileName, const char *fsFileName) {
  return load_shader_named("", vsFileName, fsFileName);
}
inline void unload_shader(ShaderType &shader) {
  PlatformAPI::unload_shader(shader);
}
inline int get_shader_location(ShaderType &shader, const char *uniformName) {
  return PlatformAPI::get_shader_location(shader, uniformName);
}
inline void set_shader_value(ShaderType &shader, int locIndex, const void *value,
                             int uniformType) {
  PlatformAPI::set_shader_value(shader, locIndex, value, uniformType);
}
inline ShaderType load_shader_from_memory_named(const std::string &name,
                                                const char *vsCode,
                                                const char *fsCode) {
  ShaderType shader = PlatformAPI::load_shader_from_memory(vsCode, fsCode);
  shader_detail::note_load(
      name.empty() ? ((vsCode || fsCode) ? "<memory shader>"
                                         : "<default shader>")
                   : name,
      vsCode ? "<memory>" : "", fsCode ? "<memory>" : "", vsCode || fsCode,
      shader, "");
  return shader;
}
inline ShaderType load_shader_from_memory(const char *vsCode,
                                          const char *fsCode) {
  return load_shader_from_memory_named("", vsCode, fsCode);
}
// A shader the app wrote, as text, with the dialect said out loud
// (shader_source.h). Returns {0} on a refusal or a failed compile, never a
// fallback program wearing the requested shader's name, and
// last_shader_compile_error() carries the compiler's own words where the
// backend can reach them: Metal's always, raylib's when its log is routed
// through route_backend_logs().
inline ShaderType load_shader_source(const ShaderSourceDesc &desc) {
  ShaderType shader = PlatformAPI::load_shader_source(desc);
  shader_detail::note_load(desc.label ? desc.label : "<user shader>",
                           desc.vertex ? "<memory>" : "",
                           desc.fragment ? "<memory>" : "", true, shader, "");
  return shader;
}
inline ShaderType load_shader_source(const char *vs_text, const char *fs_text,
                                     ShaderDialect dialect) {
  ShaderSourceDesc desc;
  desc.vertex = vs_text;
  desc.fragment = fs_text;
  desc.dialect = dialect;
  return load_shader_source(desc);
}
// The whole declared block as bytes (shader_source.h), and the layout it
// was given, offsets included.
inline bool set_shader_uniforms(ShaderType &shader, const void *data,
                                std::size_t size) {
  return PlatformAPI::set_shader_uniforms(shader, data, size);
}
inline std::vector<ShaderUniformField> shader_uniforms(const ShaderType &shader) {
  return PlatformAPI::shader_uniforms(shader);
}
inline std::string last_shader_compile_error() {
  return PlatformAPI::last_shader_compile_error();
}
inline int get_shader_location_attrib(ShaderType &shader,
                                      const char *attribName) {
  return PlatformAPI::get_shader_location_attrib(shader, attribName);
}
inline void set_shader_value_matrix(ShaderType &shader, int locIndex,
                                    MatrixType mat) {
  PlatformAPI::set_shader_value_matrix(shader, locIndex, mat);
}
inline void set_shader_value_texture(ShaderType &shader, int locIndex,
                                     TextureType texture) {
  PlatformAPI::set_shader_value_texture(shader, locIndex, texture);
}
inline void set_shader_value_v(ShaderType &shader, int locIndex,
                               const void *value, int uniformType,
                               int count) {
  PlatformAPI::set_shader_value_v(shader, locIndex, value, uniformType, count);
}
// Shader mode is a stack. Glass runs a blur program in the middle of a
// widget's own shader, and a custom draw can push a projective transform
// under one; ending the inner program has to put the caller's back rather
// than leaving the rest of the widget unshaded.
inline std::vector<ShaderType> &shader_mode_stack() {
  static std::vector<ShaderType> stack;
  return stack;
}
inline void begin_shader_mode(ShaderType &shader) {
  shader_mode_stack().push_back(shader);
  PlatformAPI::begin_shader_mode(shader);
}
inline void end_shader_mode() {
  auto &stack = shader_mode_stack();
  if (!stack.empty())
    stack.pop_back();
  if (stack.empty()) {
    PlatformAPI::end_shader_mode();
    return;
  }
  PlatformAPI::begin_shader_mode(stack.back());
}

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
inline bool is_key_pressed(int key) {
  return testing::test_input::is_key_pressed(
      key, [](int k) { return PlatformAPI::is_key_pressed(k); });
}
inline bool is_key_down(int key) {
  return testing::test_input::is_key_down(
      key, [](int k) { return PlatformAPI::is_key_down(k); });
}
inline bool is_key_released(int key) {
  return testing::test_input::is_key_released(
      key, [](int k) { return PlatformAPI::is_key_released(k); });
}
inline bool is_key_pressed_repeat(int key) {
  return testing::test_input::is_key_pressed(
      key, [](int k) { return PlatformAPI::is_key_pressed_repeat(k); });
}
inline int get_key_pressed() {
  return testing::test_input::get_key_pressed(
      [] { return PlatformAPI::get_key_pressed(); });
}
#else
inline bool is_key_pressed(int key) { return PlatformAPI::is_key_pressed(key); }
inline bool is_key_down(int key) { return PlatformAPI::is_key_down(key); }
inline bool is_key_released(int key) {
  return PlatformAPI::is_key_released(key);
}
inline bool is_key_pressed_repeat(int key) {
  return PlatformAPI::is_key_pressed_repeat(key);
}
#endif
inline int get_char_pressed() { return PlatformAPI::get_char_pressed(); }
#ifndef AFTER_HOURS_ENABLE_E2E_TESTING
inline int get_key_pressed() { return PlatformAPI::get_key_pressed(); }
#endif


namespace detail {
// Raylib's own pressed query loses presses on macOS, so both this API
// and the input plugin read the shared frame-sampled edges. Sokol
// queues real events and doesn't need them.
inline bool mouse_button_pressed(int btn) {
#if defined(AFTER_HOURS_USE_RAYLIB)
  return mouse_edges::pressed(
      btn, [](int b) { return PlatformAPI::is_mouse_button_down(b); });
#else
  return PlatformAPI::is_mouse_button_pressed(btn);
#endif
}
} // namespace detail

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
inline bool is_mouse_button_pressed(int btn) {
  return testing::test_input::is_mouse_button_pressed(
      btn, [](int b) { return detail::mouse_button_pressed(b); });
}

inline bool is_mouse_button_down(int btn) {
  return testing::test_input::is_mouse_button_down(
      btn, [](int b) { return PlatformAPI::is_mouse_button_down(b); });
}

inline bool is_mouse_button_released(int btn) {
  return testing::test_input::is_mouse_button_released(
      btn, [](int b) { return PlatformAPI::is_mouse_button_released(b); });
}

inline bool is_mouse_button_up(int btn) {
  return testing::test_input::is_mouse_button_up(
      btn, [](int b) { return PlatformAPI::is_mouse_button_up(b); });
}

inline float get_mouse_wheel_move() {
  return testing::test_input::get_mouse_wheel_move(
      [] { return PlatformAPI::get_mouse_wheel_move(); });
}

inline auto get_mouse_position() {
  return testing::test_input::get_mouse_position<
      decltype(PlatformAPI::get_mouse_position())>(
      [] { return PlatformAPI::get_mouse_position(); });
}
#else
inline bool is_mouse_button_pressed(int btn) {
  return detail::mouse_button_pressed(btn);
}

inline bool is_mouse_button_down(int btn) {
  return PlatformAPI::is_mouse_button_down(btn);
}

inline bool is_mouse_button_released(int btn) {
  return PlatformAPI::is_mouse_button_released(btn);
}

inline bool is_mouse_button_up(int btn) {
  return PlatformAPI::is_mouse_button_up(btn);
}

inline float get_mouse_wheel_move() {
  return PlatformAPI::get_mouse_wheel_move();
}

inline auto get_mouse_position() { return PlatformAPI::get_mouse_position(); }
#endif
inline auto get_screen_to_world_2d(const PlatformAPI::Vec2 &position,
                                   const PlatformAPI::Camera2D &camera) {
  return PlatformAPI::get_screen_to_world_2d(position, camera);
}
inline auto get_world_to_screen_2d(const PlatformAPI::Vec2 &position,
                                   const PlatformAPI::Camera2D &camera) {
  return PlatformAPI::get_world_to_screen_2d(position, camera);
}
// A camera's axis-aligned part joins the scissor transform world panels
// already use, composed with whatever camera surrounds it. Rotation has
// no scissor spelling, so a turned camera leaves the transform alone
// rather than clipping to a rectangle nobody asked for.
inline std::vector<detail::ScissorTransform> &camera_scissor_stack() {
  static std::vector<detail::ScissorTransform> stack;
  return stack;
}
inline void begin_mode_2d(const PlatformAPI::Camera2D &camera) {
  camera_scissor_stack().push_back(detail::scissor_transform());
  if (camera.rotation == 0.f) {
    const auto outer = detail::scissor_transform();
    const float zoom = camera.zoom == 0.f ? 1.f : camera.zoom;
    detail::scissor_transform() = {
        outer.scale * zoom,
        outer.scale * (camera.offset.x - camera.target.x * zoom) +
            outer.translate_x,
        outer.scale * (camera.offset.y - camera.target.y * zoom) +
            outer.translate_y};
  }
  PlatformAPI::begin_mode_2d(camera);
}
inline void end_mode_2d() {
  PlatformAPI::end_mode_2d();
  if (!camera_scissor_stack().empty()) {
    detail::scissor_transform() = camera_scissor_stack().back();
    camera_scissor_stack().pop_back();
  }
}

inline void request_quit() { PlatformAPI::request_quit(); }

inline void run(const RunConfig &cfg) {
  if (cfg.readable_frame)
    set_readable_frame(true);
  PlatformAPI::run(cfg);
}

} // namespace afterhours::graphics

#ifdef __EMSCRIPTEN__
#include "graphics/web.h"
#endif
