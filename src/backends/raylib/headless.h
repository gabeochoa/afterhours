#pragma once

#ifdef AFTER_HOURS_USE_RAYLIB

#include <filesystem>
#include <string>

#if defined(__APPLE__) || defined(__linux__)
#include <dlfcn.h>
#endif
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
extern "C" void glFlush(void);
extern "C" void glFinish(void);
#endif

// capture_frame() calls glFlush()/glFinish() directly. On macOS these come in
// transitively via headless_gl_macos.h's <OpenGL/gl3.h>; on Linux nothing in
// the include chain declares them, so pull the system GL header explicitly.
#if defined(__linux__)
#include <GL/gl.h>
#endif

#include "../../graphics/platform/headless_gl.h"
#include "render_target.h"

namespace afterhours::graphics {

/// Headless graphics backend using HeadlessGL for GPU context without a window.
/// Used for CI/testing and automated screenshot generation.
struct RaylibHeadless : RaylibRenderTarget {
  HeadlessGL gl{};
  double simulated_time = 0.0;

  /// Initialize the headless backend with the given configuration.
  /// Creates a headless GL context, initializes rlgl, and sets up a render
  /// texture.
  /// @return true if initialization succeeded, false on any failure.
  inline bool init(const Config &cfg) {
    // Validate config parameters
    if (cfg.width <= 0 || cfg.height <= 0) {
      return false;
    }

    config = cfg;
    simulated_time = 0.0;
    logical_w_ = cfg.canvas_width();
    logical_h_ = cfg.canvas_height();
    render_scale_ =
        cfg.hidpi ? (cfg.hidpi_scale > 1 ? cfg.hidpi_scale : 2) : 1;
    graphics::render_scale() = render_scale_;

    // Initialize headless GL context
    if (!gl.init(logical_w_ * render_scale_, logical_h_ * render_scale_)) {
      return false;
    }

    // Load GL extensions via rlgl
    raylib::rlLoadExtensions(gl.get_proc_address());

    // Initialize rlgl with the specified dimensions
    raylib::rlglInit(logical_w_ * render_scale_, logical_h_ * render_scale_);
    raylib::rlSetBlendMode(raylib::RL_BLEND_ALPHA);

    // Try to enable font/texture loading that normally requires InitWindow.
    // isGpuReady and LoadFontDefault are internal raylib symbols — available
    // when statically linked but absent when dynamically linked. We use
    // dlsym to probe at runtime so there's no hard link-time dependency.
    try_load_default_font();

    // Create render texture for offscreen rendering
    render_texture = raylib::LoadRenderTexture(logical_w_ * render_scale_,
                                               logical_h_ * render_scale_);

    // Check if render texture was created successfully
    if (render_texture.id == 0) {
      raylib::rlglClose();
      gl.shutdown();
      return false;
    }

    initialized = true;
    return true;
  }

  /// Shutdown the backend, releasing the render texture, rlgl, and GL context.
  inline void shutdown() {
    if (initialized) {
      raylib::UnloadRenderTexture(render_texture);
      raylib::rlglClose();
      gl.shutdown();
      initialized = false;
    }
  }

  inline void try_load_default_font() {
#ifdef __APPLE__
    void *handle = dlopen(NULL, RTLD_LAZY);
    if (!handle)
      return;
    auto *gpu_ready = static_cast<bool *>(dlsym(handle, "isGpuReady"));
    auto load_font =
        reinterpret_cast<void (*)()>(dlsym(handle, "LoadFontDefault"));
    if (gpu_ready)
      *gpu_ready = true;
    if (load_font)
      load_font();
    dlclose(handle);
#elif defined(__linux__)
    // Linux: use dlsym with RTLD_DEFAULT
    auto *gpu_ready =
        static_cast<bool *>(dlsym(RTLD_DEFAULT, "isGpuReady"));
    auto load_font =
        reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "LoadFontDefault"));
    if (gpu_ready)
      *gpu_ready = true;
    if (load_font)
      load_font();
#elif defined(_WIN32)
    // Windows: a statically linked PE exports nothing, so GetProcAddress
    // cannot find raylib's symbols the way dlsym does. Also this header
    // cannot pull in <windows.h> (it collides with raylib.h in the same TU),
    // so the flag write lives in headless_gl_windows.cpp and the public
    // LoadFontDefault call happens here. Fills the default font's glyph
    // data; the empty zero font crashes text measuring/drawing.
    mark_gpu_ready_windows();
    // Internal raylib symbol (rtext.c), not in the public header, declared by
    // its ABI shape in headless_gl_windows.h (a by-value Font return through
    // a hidden sret pointer, verified against the static library). The call
    // fills the default font's glyph records; the empty zero font crashes
    // text measuring/drawing.
    alignas(64) unsigned char font_sret[64]{};
    LoadFontDefault(font_sret);
#endif
  }

  /// Returns true - this is a headless backend.
  inline bool is_headless() const { return true; }

  /// Returns a simulated delta time based on target FPS and time scale.
  /// In headless mode, we don't have real frame timing, so we compute:
  /// (1.0f / target_fps) * time_scale
  inline float get_delta_time() const {
    const int fps = config.target_fps > 0 ? config.target_fps : 60;
    return (1.0f / static_cast<float>(fps)) * config.time_scale;
  }

  inline void end_frame() {
    RaylibRenderTarget::end_frame();
    simulated_time += static_cast<double>(get_delta_time());
  }

  /// Capture the current frame and export it to a PNG file.
  /// Uses glFlush/glFinish to ensure GPU operations complete before capture.
  /// @param path The filesystem path to save the PNG to.
  /// @return true if the export succeeded, false otherwise.
  inline bool capture_frame(const std::filesystem::path &path) {
    // Validate render texture is initialized
    if (render_texture.id == 0) {
      return false;
    }

    // Ensure GPU operations complete before reading pixels back to CPU.
    // glFlush() ensures all commands are queued to the GPU.
    // glFinish() blocks until all commands complete execution.
    // Both are needed to guarantee the render texture contains final pixel
    // data.
    glFlush();
    glFinish();

    return RaylibRenderTarget::capture_frame(path);
  }
};

// Verify RaylibHeadless satisfies the GraphicsBackend concept
static_assert(GraphicsBackend<RaylibHeadless>,
              "RaylibHeadless must satisfy GraphicsBackend concept");

} // namespace afterhours::graphics

#endif // AFTER_HOURS_USE_RAYLIB
