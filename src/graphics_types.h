#pragma once


#include "config.h"

#include <concepts>
#include <cstdarg>
#include <cstdint>
#include <string>

namespace afterhours::graphics {
enum class DisplayMode { Windowed, Headless };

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
}

#ifdef AFTER_HOURS_USE_RAYLIB

#if __has_include(<raylib.h>)
namespace raylib {
#include <raylib.h>
}
#elif __has_include("raylib/raylib.h")
namespace raylib {
#include "raylib/raylib.h"
}
#else
#error "raylib headers not found"
#endif

namespace afterhours::graphics {
using RenderTextureType = raylib::RenderTexture2D;
using ShaderType = raylib::Shader;
using Camera2D = raylib::Camera2D;
}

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
  int width = 0; // physical = logical * scale
  int height = 0;
  // Logical coords; uniform both axes.
  int scale = 1;
};
struct ShaderType {
  uint32_t id = 0;
};
}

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

#else

namespace afterhours::graphics {
struct RenderTextureType {};
struct ShaderType {
  uint32_t id = 0;
};
}

#endif

#ifndef AFTER_HOURS_USE_RAYLIB
namespace afterhours::graphics {
struct CameraVec2 {
  float x, y;
};

struct Camera2D {
  CameraVec2 offset;
  CameraVec2 target;
  float rotation;
  float zoom;
};
}
#endif

namespace afterhours::graphics {
// 1 = none; set by backend at init.
inline int &render_scale() {
  static int s = 1;
  return s;
}
}

namespace afterhours {

template <typename C>
concept ColorLike = requires(C c) {
  { c.r } -> std::convertible_to<unsigned char>;
  { c.g } -> std::convertible_to<unsigned char>;
  { c.b } -> std::convertible_to<unsigned char>;
  { c.a } -> std::convertible_to<unsigned char>;
};

}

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
  // Logical coords; raylib windowed, sokol capture.
  bool hidpi = false;
  // Headless: no display to query.
  int hidpi_scale = 2;
};

}
