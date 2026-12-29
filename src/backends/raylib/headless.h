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
#include "../../graphics_common.h"
#include "../../logging.h"
#include "logical_projection.h"
#include "texture_mode.h"

namespace afterhours::graphics {

/// Headless graphics backend using HeadlessGL for GPU context without a window.
/// Used for CI/testing and automated screenshot generation.
struct RaylibHeadless {
  HeadlessGL gl{};
  RenderTextureType render_texture{};
  Config config{};
  bool initialized = false;
  int logical_w_ = 0;
  int logical_h_ = 0;
  int render_scale_ = 1;
  double simulated_time = 0.0;
  // Whether the dlsym probe found raylib's internal default font. False is
  // the normal dynamic-link case, not a failure: the backend then installs
  // the bundled face as the afterhours default (ensure_default_font).
  bool raylib_default_font_loaded = false;

  /// Initialize the headless backend with the given configuration.
  /// Creates a headless GL context, initializes rlgl, and sets up a render
  /// texture.
  /// @return true if initialization succeeded, false on any failure.
  inline bool init(const Config &cfg) {
    // Validate config parameters
    if (cfg.width <= 0 || cfg.height <= 0 || cfg.target_fps <= 0) {
      return false;
    }

    config = cfg;
    simulated_time = 0.0;
    logical_w_ = cfg.width;
    logical_h_ = cfg.height;
    render_scale_ =
        cfg.hidpi ? (cfg.hidpi_scale > 1 ? cfg.hidpi_scale : 2) : 1;
    graphics::render_scale() = render_scale_;

    // Initialize headless GL context
    if (!gl.init(cfg.width * render_scale_, cfg.height * render_scale_)) {
      return false;
    }

    // Load GL extensions via rlgl
    raylib::rlLoadExtensions(gl.get_proc_address());

    // Initialize rlgl with the specified dimensions
    raylib::rlglInit(cfg.width * render_scale_, cfg.height * render_scale_);
    raylib::rlSetBlendMode(raylib::RL_BLEND_ALPHA);

    // Try to enable font/texture loading that normally requires InitWindow.
    // isGpuReady and LoadFontDefault are internal raylib symbols — available
    // when statically linked but absent when dynamically linked. We use
    // dlsym to probe at runtime so there's no hard link-time dependency.
    try_load_default_font();

    // Create render texture for offscreen rendering
    render_texture = raylib::LoadRenderTexture(cfg.width * render_scale_,
                                               cfg.height * render_scale_);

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
    if (load_font) {
      load_font();
      raylib_default_font_loaded = true;
    }
    dlclose(handle);
#elif defined(__linux__)
    // Linux: use dlsym with RTLD_DEFAULT
    auto *gpu_ready =
        static_cast<bool *>(dlsym(RTLD_DEFAULT, "isGpuReady"));
    auto load_font =
        reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "LoadFontDefault"));
    if (gpu_ready)
      *gpu_ready = true;
    if (load_font) {
      load_font();
      raylib_default_font_loaded = true;
    }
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
    raylib_default_font_loaded = true;
#endif
  }

  /// Returns true - this is a headless backend.
  inline bool is_headless() const { return true; }

  /// Returns a simulated delta time based on target FPS and time scale.
  /// In headless mode, we don't have real frame timing, so we compute:
  /// (1.0f / target_fps) * time_scale
  inline float get_delta_time() const {
    return (1.0f / static_cast<float>(config.target_fps)) * config.time_scale;
  }

  /// Begin rendering to the render texture.
  inline void begin_frame() {
    // Through the texture-mode stack, so a texture mode nested inside the
    // frame resumes this target on end instead of dropping to the screen.
    // Frame begin is idempotent (paired begin_frame calls push once);
    // texture begins nest and count.
    if (detail_lowlevel::active_framebuffer_id() == render_texture.id &&
        render_texture.id != 0)
      return;
    ::afterhours::begin_texture_mode(render_texture);
    if (render_scale_ != 1)
      ::afterhours::note_active_texture_logical_size(
          logical_w_, logical_h_, apply_logical_projection);
  }

  /// End rendering to the render texture.
  inline void end_frame() {
    // Close every texture frame the frame opened, then the frame itself.
    while (!::afterhours::texture_mode_stack().empty())
      ::afterhours::end_texture_mode();
    if (detail_lowlevel::active_framebuffer_id() != 0)
      ::afterhours::end_texture_mode();
    simulated_time += static_cast<double>(get_delta_time());
  }

  /// Clear the background with the specified color.
  inline void clear(raylib::Color color) { raylib::ClearBackground(color); }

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

    // Get image from texture
    raylib::Image img = raylib::LoadImageFromTexture(render_texture.texture);
    if (img.data == nullptr) { // readback failed (invalid/unloaded texture)
      log_error("capture_frame: texture readback returned a null image "
                "(invalid/unloaded render texture)");
      return false;
    }
    raylib::ImageFlipVertical(&img);

    bool success = raylib::ExportImage(img, path.string().c_str());

    raylib::UnloadImage(img);
    return success;
  }

  /// Get a reference to the underlying render texture.
  inline RenderTextureType &get_render_texture() { return render_texture; }

  inline bool resize_render_target(int logical_w, int logical_h, int scale) {
    if (!initialized || logical_w <= 0 || logical_h <= 0)
      return false;
    const int new_scale = scale <= 0 ? render_scale_ : scale;
    if (logical_w == logical_w_ && logical_h == logical_h_ &&
        new_scale == render_scale_)
      return true;
    RenderTextureType replacement =
        raylib::LoadRenderTexture(logical_w * new_scale, logical_h * new_scale);
    if (replacement.id == 0)
      return false;
    raylib::UnloadRenderTexture(render_texture);
    render_texture = replacement;
    logical_w_ = logical_w;
    logical_h_ = logical_h;
    render_scale_ = new_scale;
    graphics::render_scale() = new_scale;
    return true;
  }
};

// Verify RaylibHeadless satisfies the GraphicsBackend concept
static_assert(GraphicsBackend<RaylibHeadless>,
              "RaylibHeadless must satisfy GraphicsBackend concept");

} // namespace afterhours::graphics

#endif // AFTER_HOURS_USE_RAYLIB
