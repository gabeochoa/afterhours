#pragma once

// The backend bodies and the graphics forwarders over them, in that
// order. One impl per public header still holds: each backend's
// backend_impl.h is its own file, and this one only says which backend
// this config selected, which header-only is a no-op because the backend
// header already included it.
//
// Shader file probing and the e2e input branches live here too, so
// <fstream> and the test-input header are body includes. E2E is a config
// fingerprint axis, which is what keeps the library and the game agreeing
// about which branch was compiled.

#include "graphics.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/backend_impl.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/backend_impl.h"
#endif

#include <fstream>
#include <string>
#include <utility>

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "plugins/e2e_testing/test_input.h"
#endif

namespace afterhours::graphics {

AH_DEF void init_window(int w, int h, const char *title) {
  PlatformAPI::init_window(w, h, title);
}
AH_DEF void close_window() { PlatformAPI::close_window(); }
AH_DEF bool window_should_close() { return PlatformAPI::window_should_close(); }
AH_DEF bool is_window_ready() { return PlatformAPI::is_window_ready(); }
AH_DEF bool is_window_fullscreen() {
  return PlatformAPI::is_window_fullscreen();
}
AH_DEF bool is_window_borderless_windowed() {
  return PlatformAPI::is_window_borderless_windowed();
}
AH_DEF bool is_window_focused() { return PlatformAPI::is_window_focused(); }
AH_DEF bool is_window_state(unsigned int flags) {
  return PlatformAPI::is_window_state(flags);
}
AH_DEF bool is_window_hidden() { return PlatformAPI::is_window_hidden(); }
AH_DEF bool is_window_maximized() {
  return PlatformAPI::is_window_maximized();
}
AH_DEF int get_monitor_count() { return PlatformAPI::get_monitor_count(); }
AH_DEF int get_monitor_width(int monitor) {
  return PlatformAPI::get_monitor_width(monitor);
}
AH_DEF int get_monitor_height(int monitor) {
  return PlatformAPI::get_monitor_height(monitor);
}
AH_DEF Vector2Type get_monitor_position(int monitor) {
  return PlatformAPI::get_monitor_position(monitor);
}
AH_DEF std::string get_monitor_name(int monitor) {
  const char *name = PlatformAPI::get_monitor_name(monitor);
  return name ? name : "";
}
AH_DEF int get_current_monitor() {
  return PlatformAPI::get_current_monitor();
}
AH_DEF Vector2Type get_window_scale_dpi() {
  return PlatformAPI::get_window_scale_dpi();
}
AH_DEF Vector2Type get_window_position() {
  return PlatformAPI::get_window_position();
}
AH_DEF void set_window_position(int x, int y) {
  PlatformAPI::set_window_position(x, y);
}
AH_DEF int get_render_width() { return PlatformAPI::get_render_width(); }
AH_DEF int get_render_height() { return PlatformAPI::get_render_height(); }
AH_DEF void hide_cursor() { PlatformAPI::hide_cursor(); }
AH_DEF void show_cursor() { PlatformAPI::show_cursor(); }
AH_DEF void enable_cursor() { PlatformAPI::enable_cursor(); }
AH_DEF void disable_cursor() { PlatformAPI::disable_cursor(); }
AH_DEF bool is_cursor_hidden() { return PlatformAPI::is_cursor_hidden(); }
AH_DEF void set_mouse_cursor(int cursor) {
  PlatformAPI::set_mouse_cursor(cursor);
}
AH_DEF void set_random_seed(unsigned int seed) {
  PlatformAPI::set_random_seed(seed);
}
AH_DEF void set_shapes_texture(TextureType texture, RectangleType source) {
  PlatformAPI::set_shapes_texture(texture, source);
}
// Opens an http/https/mailto URL in the platform browser. Other schemes
// are rejected (returns false) rather than handed to a shell.
AH_DEF bool open_url(const char *url) {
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
AH_DEF void toggle_fullscreen() { PlatformAPI::toggle_fullscreen(); }
AH_DEF void toggle_borderless_windowed() {
  PlatformAPI::toggle_borderless_windowed();
}
AH_DEF void minimize_window() { PlatformAPI::minimize_window(); }
AH_DEF void set_window_size(int w, int h) { PlatformAPI::set_window_size(w, h); }
AH_DEF void set_window_min_size(int w, int h) {
  PlatformAPI::set_window_min_size(w, h);
}
AH_DEF bool window_resize_pending() {
  return PlatformAPI::window_resize_pending();
}
AH_DEF void set_window_state(unsigned int flags) {
  PlatformAPI::set_window_state(flags);
}
AH_DEF void clear_window_state(unsigned int flags) {
  PlatformAPI::clear_window_state(flags);
}
AH_DEF unsigned int window_state() { return PlatformAPI::window_state(); }

AH_DEF CursorMode get_cursor_mode() { return cursor_mode_state(); }

AH_DEF void set_cursor_mode(CursorMode mode) {
  if (cursor_mode_state() == mode) return;
  cursor_mode_state() = mode;
  PlatformAPI::set_cursor_mode(mode);
}

AH_DEF void set_config_flags(unsigned int flags) {
  PlatformAPI::set_config_flags(flags);
}
AH_DEF void set_target_fps(int fps) { PlatformAPI::set_target_fps(fps); }
AH_DEF void set_exit_key(int key) { PlatformAPI::set_exit_key(key); }
AH_DEF void set_trace_log_level(int level) {
  PlatformAPI::set_trace_log_level(level);
}
AH_DEF void set_trace_log_level(TraceLogLevel level) {
  PlatformAPI::set_trace_log_level(level);
}


AH_DEF void begin_drawing() { PlatformAPI::begin_drawing(); }
AH_DEF void end_drawing() {
  PlatformAPI::end_drawing();
  mouse_edges::close_frame();
}

AH_DEF int get_screen_width() { return PlatformAPI::get_screen_width(); }
AH_DEF int get_screen_height() { return PlatformAPI::get_screen_height(); }
AH_DEF float get_frame_time() { return PlatformAPI::get_frame_time(); }
AH_DEF float get_fps() { return PlatformAPI::get_fps(); }
AH_DEF double get_time() { return PlatformAPI::get_time(); }

AH_DEF int measure_text(const char *text, int fontSize) {
  return PlatformAPI::measure_text(text, fontSize);
}

AH_DEF void take_screenshot(const char *fileName) {
  PlatformAPI::take_screenshot(fileName);
}
AH_DEF void set_render_texture_filter(RenderTextureType &rt, int filter) {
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
AH_DEF bool is_shader_valid(const ShaderType &shader) {
  return PlatformAPI::is_shader_valid(shader);
}

namespace shader_detail {
AH_DEF bool readable_file(const char *path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec))
    return false;
  std::ifstream in(path);
  return in.good();
}

// Raylib reads a missing file as no source at all and quietly substitutes
// its own stage, so the only honest place to catch it is before the call.
AH_DEF std::string missing_stages(const char *vsFileName,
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

AH_DEF void note_load(const std::string &name, const std::string &vertex,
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
AH_DEF ShaderType load_shader_named(const std::string &name,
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
AH_DEF ShaderType load_shader(const char *vsFileName, const char *fsFileName) {
  return load_shader_named("", vsFileName, fsFileName);
}
AH_DEF void unload_shader(ShaderType &shader) {
  PlatformAPI::unload_shader(shader);
}
AH_DEF int get_shader_location(ShaderType &shader, const char *uniformName) {
  return PlatformAPI::get_shader_location(shader, uniformName);
}
AH_DEF void set_shader_value(ShaderType &shader, int locIndex, const void *value,
                             int uniformType) {
  PlatformAPI::set_shader_value(shader, locIndex, value, uniformType);
}
AH_DEF ShaderType load_shader_from_memory_named(const std::string &name,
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
AH_DEF ShaderType load_shader_from_memory(const char *vsCode,
                                          const char *fsCode) {
  return load_shader_from_memory_named("", vsCode, fsCode);
}
AH_DEF int get_shader_location_attrib(ShaderType &shader,
                                      const char *attribName) {
  return PlatformAPI::get_shader_location_attrib(shader, attribName);
}
AH_DEF void set_shader_value_matrix(ShaderType &shader, int locIndex,
                                    MatrixType mat) {
  PlatformAPI::set_shader_value_matrix(shader, locIndex, mat);
}
AH_DEF void set_shader_value_texture(ShaderType &shader, int locIndex,
                                     TextureType texture) {
  PlatformAPI::set_shader_value_texture(shader, locIndex, texture);
}
AH_DEF void set_shader_value_v(ShaderType &shader, int locIndex,
                               const void *value, int uniformType,
                               int count) {
  PlatformAPI::set_shader_value_v(shader, locIndex, value, uniformType, count);
}
AH_DEF void begin_shader_mode(ShaderType &shader) {
  PlatformAPI::begin_shader_mode(shader);
}
AH_DEF void end_shader_mode() { PlatformAPI::end_shader_mode(); }

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
AH_DEF bool is_key_pressed(int key) {
  return testing::test_input::is_key_pressed(
      key, [](int k) { return PlatformAPI::is_key_pressed(k); });
}
AH_DEF bool is_key_down(int key) {
  return testing::test_input::is_key_down(
      key, [](int k) { return PlatformAPI::is_key_down(k); });
}
AH_DEF bool is_key_released(int key) {
  return testing::test_input::is_key_released(
      key, [](int k) { return PlatformAPI::is_key_released(k); });
}
AH_DEF bool is_key_pressed_repeat(int key) {
  return testing::test_input::is_key_pressed(
      key, [](int k) { return PlatformAPI::is_key_pressed_repeat(k); });
}
AH_DEF int get_key_pressed() {
  return testing::test_input::get_key_pressed(
      [] { return PlatformAPI::get_key_pressed(); });
}
#else
AH_DEF bool is_key_pressed(int key) { return PlatformAPI::is_key_pressed(key); }
AH_DEF bool is_key_down(int key) { return PlatformAPI::is_key_down(key); }
AH_DEF bool is_key_released(int key) {
  return PlatformAPI::is_key_released(key);
}
AH_DEF bool is_key_pressed_repeat(int key) {
  return PlatformAPI::is_key_pressed_repeat(key);
}
#endif
AH_DEF int get_char_pressed() { return PlatformAPI::get_char_pressed(); }
#ifndef AFTER_HOURS_ENABLE_E2E_TESTING
AH_DEF int get_key_pressed() { return PlatformAPI::get_key_pressed(); }
#endif


namespace detail {
// Raylib's own pressed query loses presses on macOS, so both this API
// and the input plugin read the shared frame-sampled edges. Sokol
// queues real events and doesn't need them.
AH_DEF bool mouse_button_pressed(int btn) {
#if defined(AFTER_HOURS_USE_RAYLIB)
  return mouse_edges::pressed(
      btn, [](int b) { return PlatformAPI::is_mouse_button_down(b); });
#else
  return PlatformAPI::is_mouse_button_pressed(btn);
#endif
}
} // namespace detail

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
AH_DEF bool is_mouse_button_pressed(int btn) {
  return testing::test_input::is_mouse_button_pressed(
      btn, [](int b) { return detail::mouse_button_pressed(b); });
}

AH_DEF bool is_mouse_button_down(int btn) {
  return testing::test_input::is_mouse_button_down(
      btn, [](int b) { return PlatformAPI::is_mouse_button_down(b); });
}

AH_DEF bool is_mouse_button_released(int btn) {
  return testing::test_input::is_mouse_button_released(
      btn, [](int b) { return PlatformAPI::is_mouse_button_released(b); });
}

AH_DEF bool is_mouse_button_up(int btn) {
  return testing::test_input::is_mouse_button_up(
      btn, [](int b) { return PlatformAPI::is_mouse_button_up(b); });
}

AH_DEF float get_mouse_wheel_move() {
  return testing::test_input::get_mouse_wheel_move(
      [] { return PlatformAPI::get_mouse_wheel_move(); });
}

AH_DEF PlatformAPI::Vec2 get_mouse_position() {
  return testing::test_input::get_mouse_position<
      decltype(PlatformAPI::get_mouse_position())>(
      [] { return PlatformAPI::get_mouse_position(); });
}
#else
AH_DEF bool is_mouse_button_pressed(int btn) {
  return detail::mouse_button_pressed(btn);
}

AH_DEF bool is_mouse_button_down(int btn) {
  return PlatformAPI::is_mouse_button_down(btn);
}

AH_DEF bool is_mouse_button_released(int btn) {
  return PlatformAPI::is_mouse_button_released(btn);
}

AH_DEF bool is_mouse_button_up(int btn) {
  return PlatformAPI::is_mouse_button_up(btn);
}

AH_DEF float get_mouse_wheel_move() {
  return PlatformAPI::get_mouse_wheel_move();
}

AH_DEF PlatformAPI::Vec2 get_mouse_position() { return PlatformAPI::get_mouse_position(); }
#endif
AH_DEF PlatformAPI::Vec2 get_screen_to_world_2d(const PlatformAPI::Vec2 &position,
                                   const PlatformAPI::Camera2D &camera) {
  return PlatformAPI::get_screen_to_world_2d(position, camera);
}
AH_DEF PlatformAPI::Vec2 get_world_to_screen_2d(const PlatformAPI::Vec2 &position,
                                   const PlatformAPI::Camera2D &camera) {
  return PlatformAPI::get_world_to_screen_2d(position, camera);
}
AH_DEF void begin_mode_2d(const PlatformAPI::Camera2D &camera) {
  PlatformAPI::begin_mode_2d(camera);
}
AH_DEF void end_mode_2d() { PlatformAPI::end_mode_2d(); }

AH_DEF void request_quit() { PlatformAPI::request_quit(); }

AH_DEF void run(const RunConfig &cfg) { PlatformAPI::run(cfg); }

} // namespace afterhours::graphics
