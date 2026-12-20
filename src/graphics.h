#pragma once

// Graphics, declared. The backend struct and its constants, the common
// dispatch in graphics_common.h, and every forwarder a game calls; the
// bodies are in graphics_impl.h and each backend's backend_impl.h. Under
// AH_COMPILED they are backend library objects, Objective-C++ where sokol
// is, and a game unit parses no headless GL context, no sokol callbacks,
// no rlgl and no <fstream> to ask how wide the screen is. Header-only
// includes the same impl at the bottom. See docs/compiled_mode.md.
//
// None and PSX have no graphics API and still say so here. Their drawing
// and the common dispatch compile without this file.

#include "config.h"
#include "graphics_common.h"
#include "shader_failures.h"
#include "window_helpers.h"

#include <string>

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/backend.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/backend.h"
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


// --- Window and monitors ---

void init_window(int w, int h, const char *title);

void close_window();

bool window_should_close();

bool is_window_ready();

bool is_window_fullscreen();

bool is_window_borderless_windowed();

bool is_window_focused();

bool is_window_state(unsigned int flags);

bool is_window_hidden();

bool is_window_maximized();

int get_monitor_count();

int get_monitor_width(int monitor);

int get_monitor_height(int monitor);

Vector2Type get_monitor_position(int monitor);

std::string get_monitor_name(int monitor);

int get_current_monitor();

Vector2Type get_window_scale_dpi();

Vector2Type get_window_position();

void set_window_position(int x, int y);

int get_render_width();

int get_render_height();

void hide_cursor();

void show_cursor();

void enable_cursor();

void disable_cursor();

bool is_cursor_hidden();

void set_mouse_cursor(int cursor);

void set_random_seed(unsigned int seed);

void set_shapes_texture(TextureType texture, RectangleType source);

// Opens an http/https/mailto URL in the platform browser. Other schemes
// are rejected (returns false) rather than handed to a shell.
bool open_url(const char *url);

void toggle_fullscreen();

void toggle_borderless_windowed();

void minimize_window();

void set_window_size(int w, int h);

void set_window_min_size(int w, int h);

bool window_resize_pending();

void set_window_state(unsigned int flags);

void clear_window_state(unsigned int flags);

unsigned int window_state();

// --- Cursor and config ---

CursorMode get_cursor_mode();

void set_cursor_mode(CursorMode mode);

void set_config_flags(unsigned int flags);

void set_target_fps(int fps);

void set_exit_key(int key);

void set_trace_log_level(int level);

void set_trace_log_level(TraceLogLevel level);

// --- Frame ---

void begin_drawing();

void end_drawing();

// Anything colour-shaped. The template is the call; the body behind it
// takes the backend's own colour type.
inline void clear_background(::afterhours::ColorLike auto c) {
  PlatformAPI::clear_background(c);
}

int get_screen_width();

int get_screen_height();

float get_frame_time();

float get_fps();

double get_time();

// --- Text, screenshots and shaders ---

int measure_text(const char *text, int fontSize);

void take_screenshot(const char *fileName);

void set_render_texture_filter(RenderTextureType &rt, int filter);

// Whether the handle holds a live custom program. Raylib's default program
// doesn't count, however it arrived: a link failure and a missing file both
// come back wearing it, and so does a load that asked for no stages at all.
// Sokol has no default, so there it means the backend still holds the shader.
//
// This answers for the handle, not for the request. A missing vertex file
// beside a good fragment shader links against raylib's default vertex stage
// and leaves a genuinely live program, so shader_failures() is the one that
// knows the shader you asked for isn't the shader you got.
bool is_shader_valid(const ShaderType &shader);

// The loaders below return exactly what the backend returned, fallback and
// all, so a shipping game keeps drawing the way it draws today. What changes
// is that a load which didn't produce the requested shader lands in
// shader_failures() under its name, where a test can find it. Give a shader a
// name when its path won't identify it, which is every shader built from
// memory.
ShaderType load_shader_named(const std::string &name, const char *vsFileName,
    const char *fsFileName);

ShaderType load_shader(const char *vsFileName, const char *fsFileName);

void unload_shader(ShaderType &shader);

int get_shader_location(ShaderType &shader, const char *uniformName);

void set_shader_value(ShaderType &shader, int locIndex, const void *value,
    int uniformType);

ShaderType load_shader_from_memory_named(const std::string &name,
    const char *vsCode, const char *fsCode);

ShaderType load_shader_from_memory(const char *vsCode, const char *fsCode);

int get_shader_location_attrib(ShaderType &shader, const char *attribName);

void set_shader_value_matrix(ShaderType &shader, int locIndex, MatrixType mat);

void set_shader_value_texture(ShaderType &shader, int locIndex,
    TextureType texture);

void set_shader_value_v(ShaderType &shader, int locIndex, const void *value,
    int uniformType, int count);

void begin_shader_mode(ShaderType &shader);

void end_shader_mode();

// --- Input ---

// One spelling in both modes and with or without e2e testing: the
// injected-input branches are in the impl, and the config fingerprint
// is what keeps a library and a game agreeing about them.

bool is_key_pressed(int key);

bool is_key_down(int key);

bool is_key_released(int key);

bool is_key_pressed_repeat(int key);

int get_key_pressed();

int get_char_pressed();

bool is_mouse_button_pressed(int btn);

bool is_mouse_button_down(int btn);

bool is_mouse_button_released(int btn);

bool is_mouse_button_up(int btn);

float get_mouse_wheel_move();

PlatformAPI::Vec2 get_mouse_position();

// --- Camera and the run loop ---

PlatformAPI::Vec2 get_screen_to_world_2d(const PlatformAPI::Vec2 &position,
    const PlatformAPI::Camera2D &camera);

PlatformAPI::Vec2 get_world_to_screen_2d(const PlatformAPI::Vec2 &position,
    const PlatformAPI::Camera2D &camera);

void begin_mode_2d(const PlatformAPI::Camera2D &camera);

void end_mode_2d();

void request_quit();

void run(const RunConfig &cfg);

} // namespace afterhours::graphics

#ifndef AH_COMPILED
#include "graphics_impl.h"
#endif

#ifdef __EMSCRIPTEN__
#include "graphics/web.h"
#endif
